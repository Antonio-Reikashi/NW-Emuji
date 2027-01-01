// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "entries.h"
#include "command.h"
#include "loss.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <utility>

namespace nwvk {
namespace {

constexpr uint64_t Forever = UINT64_MAX;
constexpr uint64_t LostCheck = 250'000'000;

uint64_t Milliseconds(uint64_t ns) {
    return ns == Forever ? UINT64_MAX : (ns + 999'999) / 1'000'000;
}

struct Point {
    Semaphore* semaphore;
    uint64_t value;
};

struct Submission {
    std::vector<Point> waits, signals;
    std::vector<CommandBuffer*> buffers;
};

bool SkipEmptyBuffers() {
    static const bool skip = [] {
        id value = [NSUserDefaults.standardUserDefaults objectForKey:@"nw.metal.skipEmptyCommits"];
        return ![value respondsToSelector:@selector(boolValue)] || [value boolValue];
    }();
    return skip;
}

bool NeedsWait(const Point& p) {
    return p.semaphore->scheduled.load(std::memory_order_acquire) < p.value && p.semaphore->event.signaledValue < p.value;
}

VkResult Submit(Queue& queue, std::span<Submission> submissions, Fence* fence) {
    WaitForForeground();
    if (Lost(*queue.device)) return VK_ERROR_DEVICE_LOST;
    @autoreleasepool {
        std::scoped_lock lock{queue.mutex};
        queue.device->FlushResidency();
        const auto plain = [&] {
            MTLCommandBufferDescriptor* d = [MTLCommandBufferDescriptor new];
            d.retainedReferences = YES;
            return [queue.mtl commandBufferWithDescriptor:d];
        };
        for (size_t s = 0; s < submissions.size(); ++s) {
            auto& work = submissions[s];
            const bool last = s + 1 == submissions.size();
            id<MTLCommandBuffer> waiting = nil;
            for (auto& p : work.waits) {
                if (!p.semaphore->timeline) p.value = p.semaphore->binaryValue;
                if (!NeedsWait(p)) continue;
                if (!waiting) waiting = plain();
                [waiting encodeWaitForEvent:p.semaphore->event value:p.value];
            }
            [waiting commit];

            const uint64_t number = ++queue.submitted;
            std::vector<id<MTLCommandBuffer>> metal;
            std::vector<id<MTLBuffer>> uploads;
            std::vector<id> keep;
            for (auto* cb : work.buffers) {
                if (id<MTLCommandBuffer> clears = cb->firstUses.Settle(*queue.device)) metal.push_back(clears);
                const bool empty = cb->encoders == 0;
                id<MTLCommandBuffer> recorded = cb->Take(number, uploads, keep);
                if (!recorded || (empty && SkipEmptyBuffers())) continue;
                recorded.label = cb == work.buffers.back() ? @"drawing" : @"uploads";
                metal.push_back(recorded);
            }
            if (metal.empty()) metal.push_back(plain());
            for (auto& p : work.signals) {
                if (!p.semaphore->timeline) p.value = ++p.semaphore->binaryValue;
                [metal.back() encodeSignalEvent:p.semaphore->event value:p.value];
                auto before = p.semaphore->scheduled.load();
                while (before < p.value && !p.semaphore->scheduled.compare_exchange_weak(before, p.value)) {}
            }

            __block std::vector<id<MTLBuffer>> blocks = std::move(uploads);
            __block std::vector<id> kept = std::move(keep);
            __block std::vector<id<MTLCommandBuffer>> group = metal;
            if (waiting) group.push_back(waiting);
            __block std::vector<std::pair<id<MTLSharedEvent>, uint64_t>> ends;
            for (auto& p : work.signals) ends.emplace_back(p.semaphore->event, p.value);
            Queue* q = &queue;
            Fence* signal = last ? fence : nullptr;
            [metal.back() addCompletedHandler:^(id<MTLCommandBuffer>) {
              bool failed = false;
              for (id<MTLCommandBuffer> buffer : group) {
                  if (!buffer.error) continue;
                  ReportFailedBuffer(*q->device, number, buffer);
                  failed = true;
              }
              group.clear();
              if (failed)
                  for (auto& [event, value] : ends)
                      if (event.signaledValue < value) event.signaledValue = value;
              ends.clear();
              q->device->ReleaseUploads(std::move(blocks));
              kept.clear();
              {
                  std::scoped_lock guard{q->completionMutex};
                  auto before = q->completed.load();
                  while (before < number && !q->completed.compare_exchange_weak(before, number)) {}
                  --q->pending;
              }
              if (signal) signal->Signal();
              q->completion.notify_all();
            }];
            {
                std::scoped_lock guard{queue.completionMutex};
                ++queue.pending;
            }
            for (id<MTLCommandBuffer> buffer : metal) [buffer commit];
        }
        if (submissions.empty() && fence) {
            id<MTLCommandBuffer> marker = plain();
            [marker addCompletedHandler:^(id<MTLCommandBuffer>) { fence->Signal(); }];
            [marker commit];
        }
    }
    return VK_SUCCESS;
}

template <class Ready>
bool WaitFor(std::condition_variable& cv, std::unique_lock<std::mutex>& lock, uint64_t timeout, Ready&& ready) {
    if (timeout == Forever || timeout > uint64_t(INT64_MAX) / 2) {
        cv.wait(lock, ready);
        return true;
    }
    return cv.wait_for(lock, std::chrono::nanoseconds{timeout}, ready);
}

}

void Queue::WaitUntil(uint64_t number) {
    std::unique_lock lock{completionMutex};
    completion.wait(lock, [&] { return completed.load() >= number; });
}

void Fence::Signal() {
    std::scoped_lock lock{mutex};
    signaled = true;
    changed.notify_all();
}

VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo* infos, VkFence fence) {
    std::vector<Submission> work(count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& in = infos[i];
        const VkTimelineSemaphoreSubmitInfo* timeline = nullptr;
        for (auto* next = static_cast<const VkBaseInStructure*>(in.pNext); next; next = next->pNext)
            if (next->sType == VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO)
                timeline = reinterpret_cast<const VkTimelineSemaphoreSubmitInfo*>(next);
        for (uint32_t w = 0; w < in.waitSemaphoreCount; ++w)
            work[i].waits.push_back({From<Semaphore>(in.pWaitSemaphores[w]),
                                     timeline && w < timeline->waitSemaphoreValueCount ? timeline->pWaitSemaphoreValues[w] : 0});
        for (uint32_t s = 0; s < in.signalSemaphoreCount; ++s)
            work[i].signals.push_back({From<Semaphore>(in.pSignalSemaphores[s]),
                                       timeline && s < timeline->signalSemaphoreValueCount ? timeline->pSignalSemaphoreValues[s] : 0});
        for (uint32_t c = 0; c < in.commandBufferCount; ++c) work[i].buffers.push_back(From<CommandBuffer>(in.pCommandBuffers[c]));
    }
    return Submit(*From<Queue>(queue), work, From<Fence>(fence));
}

VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit2(VkQueue queue, uint32_t count, const VkSubmitInfo2* infos, VkFence fence) {
    std::vector<Submission> work(count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& in = infos[i];
        for (uint32_t w = 0; w < in.waitSemaphoreInfoCount; ++w)
            work[i].waits.push_back({From<Semaphore>(in.pWaitSemaphoreInfos[w].semaphore), in.pWaitSemaphoreInfos[w].value});
        for (uint32_t s = 0; s < in.signalSemaphoreInfoCount; ++s)
            work[i].signals.push_back({From<Semaphore>(in.pSignalSemaphoreInfos[s].semaphore), in.pSignalSemaphoreInfos[s].value});
        for (uint32_t c = 0; c < in.commandBufferInfoCount; ++c)
            work[i].buffers.push_back(From<CommandBuffer>(in.pCommandBufferInfos[c].commandBuffer));
    }
    return Submit(*From<Queue>(queue), work, From<Fence>(fence));
}

VKAPI_ATTR VkResult VKAPI_CALL vkQueueWaitIdle(VkQueue handle) {
    auto* queue = From<Queue>(handle);
    std::unique_lock lock{queue->completionMutex};
    queue->completion.wait(lock, [&] { return queue->pending == 0; });
    return Status(*queue->device);
}

VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice device) {
    return vkQueueWaitIdle(To<VkQueue>(From<Device>(device)->queue.get()));
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateSemaphore(VkDevice device, const VkSemaphoreCreateInfo* info, const VkAllocationCallbacks*,
                                                 VkSemaphore* out) {
    @autoreleasepool {
        auto semaphore = std::make_unique<Semaphore>();
        semaphore->event = [From<Device>(device)->mtl newSharedEvent];
        if (!semaphore->event) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "shared event");
        for (auto* next = static_cast<const VkBaseInStructure*>(info->pNext); next; next = next->pNext) {
            if (next->sType != VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO) continue;
            const auto* type = reinterpret_cast<const VkSemaphoreTypeCreateInfo*>(next);
            semaphore->timeline = type->semaphoreType == VK_SEMAPHORE_TYPE_TIMELINE;
            semaphore->event.signaledValue = type->initialValue;
        }
        *out = To<VkSemaphore>(semaphore.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroySemaphore(VkDevice, VkSemaphore semaphore, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<Semaphore>(semaphore); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetSemaphoreCounterValue(VkDevice device, VkSemaphore semaphore, uint64_t* out) {
    *out = From<Semaphore>(semaphore)->event.signaledValue;
    return Status(*From<Device>(device));
}

VKAPI_ATTR VkResult VKAPI_CALL vkWaitSemaphores(VkDevice handle, const VkSemaphoreWaitInfo* info, uint64_t timeout) {
    const auto* device = From<Device>(handle);
    const bool any = info->flags & VK_SEMAPHORE_WAIT_ANY_BIT;
    const auto reached = [&](uint32_t i) { return From<Semaphore>(info->pSemaphores[i])->event.signaledValue >= info->pValues[i]; };
    if (any && info->semaphoreCount > 1) {
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            for (uint32_t i = 0; i < info->semaphoreCount; ++i)
                if (reached(i)) return Status(*device);
            if (Lost(*device)) return VK_ERROR_DEVICE_LOST;
            if (timeout != Forever && std::chrono::steady_clock::now() - start > std::chrono::nanoseconds{timeout}) return VK_TIMEOUT;
            [From<Semaphore>(info->pSemaphores[0])->event waitUntilSignaledValue:info->pValues[0] timeoutMS:1];
        }
    }
    const auto start = std::chrono::steady_clock::now();
    for (uint32_t i = 0; i < info->semaphoreCount; ++i) {
        while (!reached(i)) {
            if (Lost(*device)) return VK_ERROR_DEVICE_LOST;
            if (!timeout) return VK_TIMEOUT;
            uint64_t left = timeout;
            if (timeout != Forever) {
                const auto spent = uint64_t(std::chrono::nanoseconds{std::chrono::steady_clock::now() - start}.count());
                left = spent < timeout ? timeout - spent : 0;
            }
            const uint64_t slice = std::min(left, LostCheck);
            const bool done = [From<Semaphore>(info->pSemaphores[i])->event waitUntilSignaledValue:info->pValues[i]
                                                                                         timeoutMS:Milliseconds(slice)];
            if (!done && slice == left) return VK_TIMEOUT;
        }
    }
    return Status(*device);
}

VKAPI_ATTR VkResult VKAPI_CALL vkSignalSemaphore(VkDevice, const VkSemaphoreSignalInfo* info) {
    From<Semaphore>(info->semaphore)->event.signaledValue = info->value;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateFence(VkDevice, const VkFenceCreateInfo* info, const VkAllocationCallbacks*, VkFence* out) {
    auto fence = std::make_unique<Fence>();
    fence->signaled = info->flags & VK_FENCE_CREATE_SIGNALED_BIT;
    *out = To<VkFence>(fence.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    if (!fence) return;
    { std::scoped_lock lock{From<Fence>(fence)->mutex}; }
    delete From<Fence>(fence);
}

VKAPI_ATTR VkResult VKAPI_CALL vkResetFences(VkDevice, uint32_t count, const VkFence* fences) {
    for (uint32_t i = 0; i < count; ++i) {
        std::scoped_lock lock{From<Fence>(fences[i])->mutex};
        From<Fence>(fences[i])->signaled = false;
    }
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetFenceStatus(VkDevice device, VkFence fence) {
    if (Lost(*From<Device>(device))) return VK_ERROR_DEVICE_LOST;
    std::scoped_lock lock{From<Fence>(fence)->mutex};
    return From<Fence>(fence)->signaled ? VK_SUCCESS : VK_NOT_READY;
}

VKAPI_ATTR VkResult VKAPI_CALL vkWaitForFences(VkDevice device, uint32_t count, const VkFence* fences, VkBool32 all, uint64_t timeout) {
    if (!all && count > 1) {
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            for (uint32_t i = 0; i < count; ++i)
                if (const VkResult status = vkGetFenceStatus(device, fences[i]); status != VK_NOT_READY) return status;
            if (timeout != Forever && std::chrono::steady_clock::now() - start > std::chrono::nanoseconds{timeout}) return VK_TIMEOUT;
            auto* first = From<Fence>(fences[0]);
            std::unique_lock lock{first->mutex};
            first->changed.wait_for(lock, std::chrono::milliseconds{1});
        }
    }
    const auto start = std::chrono::steady_clock::now();
    for (uint32_t i = 0; i < count; ++i) {
        auto* fence = From<Fence>(fences[i]);
        uint64_t left = timeout;
        if (timeout != Forever) {
            const auto spent = uint64_t(std::chrono::nanoseconds{std::chrono::steady_clock::now() - start}.count());
            left = spent < timeout ? timeout - spent : 0;
        }
        std::unique_lock lock{fence->mutex};
        while (!WaitFor(fence->changed, lock, std::min(left, LostCheck), [&] { return fence->signaled; })) {
            if (Lost(*From<Device>(device))) return VK_ERROR_DEVICE_LOST;
            if (left <= LostCheck) return VK_TIMEOUT;
            if (timeout != Forever) left -= LostCheck;
        }
    }
    return Status(*From<Device>(device));
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateEvent(VkDevice, const VkEventCreateInfo*, const VkAllocationCallbacks*, VkEvent* out) {
    *out = To<VkEvent>(new Event);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyEvent(VkDevice, VkEvent event, const VkAllocationCallbacks*) { delete From<Event>(event); }

VKAPI_ATTR VkResult VKAPI_CALL vkGetEventStatus(VkDevice, VkEvent event) {
    return From<Event>(event)->set ? VK_EVENT_SET : VK_EVENT_RESET;
}

VKAPI_ATTR VkResult VKAPI_CALL vkSetEvent(VkDevice, VkEvent event) {
    From<Event>(event)->set = true;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkResetEvent(VkDevice, VkEvent event) {
    From<Event>(event)->set = false;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateQueryPool(VkDevice handle, const VkQueryPoolCreateInfo* info, const VkAllocationCallbacks*,
                                                 VkQueryPool* out) {
    @autoreleasepool {
        auto* device = From<Device>(handle);
        auto pool = std::make_unique<QueryPool>();
        pool->type = info->queryType;
        pool->count = info->queryCount;
        pool->results = [device->mtl newBufferWithLength:info->queryCount * sizeof(uint64_t)
                                                 options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked];
        if (!pool->results) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "query pool");
        device->MakeResident(pool->results);
        pool->host = static_cast<uint64_t*>(pool->results.contents);
        std::memset(pool->host, 0, pool->results.length);
        pool->ready = std::make_unique<std::atomic<uint64_t>[]>(info->queryCount);
        for (uint32_t i = 0; i < info->queryCount; ++i) pool->ready[i] = ~0ULL;
        *out = To<VkQueryPool>(pool.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyQueryPool(VkDevice device, VkQueryPool pool, const VkAllocationCallbacks*) {
    if (!pool) return;
    @autoreleasepool {
        From<Device>(device)->EndResidency(From<QueryPool>(pool)->results);
        delete From<QueryPool>(pool);
    }
}

VKAPI_ATTR void VKAPI_CALL vkResetQueryPool(VkDevice, VkQueryPool handle, uint32_t first, uint32_t count) {
    auto* pool = From<QueryPool>(handle);
    count = std::min(count, pool->count - first);
    std::memset(pool->host + first, 0, count * sizeof(uint64_t));
    for (uint32_t i = first; i < first + count; ++i) pool->ready[i] = ~0ULL;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetQueryPoolResults(VkDevice device, VkQueryPool handle, uint32_t first, uint32_t count, size_t,
                                                     void* data, VkDeviceSize stride, VkQueryResultFlags flags) {
    auto* pool = From<QueryPool>(handle);
    auto& queue = *From<Device>(device)->queue;
    VkResult result = Status(*From<Device>(device));
    auto* out = static_cast<uint8_t*>(data);
    for (uint32_t i = first; i < first + count; ++i, out += stride) {
        uint64_t ready = pool->ready[i].load(std::memory_order_acquire);
        if ((flags & VK_QUERY_RESULT_WAIT_BIT) && ready != ~0ULL) queue.WaitUntil(ready);
        const bool available = ready != ~0ULL && queue.completed.load(std::memory_order_acquire) >= ready;
        if (!available && result == VK_SUCCESS) result = VK_NOT_READY;
        const uint64_t values[2] = {pool->host[i], available};
        const bool write = available || (flags & VK_QUERY_RESULT_PARTIAL_BIT);
        const bool status = flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT;
        if (flags & VK_QUERY_RESULT_64_BIT) {
            if (write) std::memcpy(out, &values[0], 8);
            if (status) std::memcpy(out + 8, &values[1], 8);
        } else {
            const uint32_t narrow[2] = {uint32_t(std::min<uint64_t>(values[0], UINT32_MAX)), uint32_t(values[1])};
            if (write) std::memcpy(out, &narrow[0], 4);
            if (status) std::memcpy(out + 4, &narrow[1], 4);
        }
    }
    return result;
}

}
