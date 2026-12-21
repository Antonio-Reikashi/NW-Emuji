// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
#include "NativeCapture.h"
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace nwvita {
namespace {
struct Request {
    const renderer::FrameHost *host = nullptr;
    NWOfficialCaptureCallback callback = nullptr;
    void *context = nullptr;
    bool taken = false;
    std::atomic<bool> cancelled{false}, delivered{false};
};
std::mutex requests_mutex;
std::unordered_map<const renderer::FrameHost *, std::shared_ptr<Request>> requests;
std::atomic<unsigned> pending_count{0};

void deliver(const std::shared_ptr<Request> &request,
             std::shared_ptr<std::vector<uint8_t>> pixels = {},
             uint32_t width = 0, uint32_t height = 0) {
    if (!request || request->delivered.exchange(true, std::memory_order_acq_rel)) return;
    const auto retainedRequest = request;
    dispatch_async(dispatch_get_main_queue(), ^{
        const bool valid = pixels && !pixels->empty() && !retainedRequest->cancelled.load(std::memory_order_acquire);
        retainedRequest->callback(retainedRequest->context, valid ? pixels->data() : nullptr,
            valid ? width : 0, valid ? height : 0, valid ? size_t(width) * 4 : 0);
        std::lock_guard<std::mutex> lock(requests_mutex);
        const auto it = requests.find(retainedRequest->host);
        if (it != requests.end() && it->second == retainedRequest) requests.erase(it);
    });
}
std::shared_ptr<Request> take(const renderer::FrameHost *host) {
    if (!pending_count.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> lock(requests_mutex);
    const auto it = requests.find(host);
    if (it == requests.end() || it->second->taken) return {};
    it->second->taken = true;
    pending_count.fetch_sub(1, std::memory_order_release);
    return it->second;
}
}

bool request_capture(const renderer::FrameHost *host, NWOfficialCaptureCallback callback, void *context) {
    if (!host || !callback) return false;
    std::lock_guard<std::mutex> lock(requests_mutex);
    if (requests.contains(host)) return false;
    auto request = std::make_shared<Request>();
    request->host = host; request->callback = callback; request->context = context;
    requests.emplace(host, std::move(request));
    pending_count.fetch_add(1, std::memory_order_release);
    return true;
}
void cancel_capture(const renderer::FrameHost *host) {
    std::shared_ptr<Request> request;
    {
        std::lock_guard<std::mutex> lock(requests_mutex);
        const auto it = requests.find(host);
        if (it == requests.end()) return;
        request = it->second;
        request->cancelled.store(true, std::memory_order_release);
        if (!request->taken) {
            request->taken = true;
            pending_count.fetch_sub(1, std::memory_order_release);
        }
    }
    deliver(request);
}

struct CaptureTicket::Impl {
    std::shared_ptr<Request> request;
    VkDevice device = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
    ~Impl() {
        if (buffer) vkDestroyBuffer(device, buffer, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
        deliver(request);
    }
};
CaptureTicket::CaptureTicket() : impl(std::make_unique<Impl>()) {}
CaptureTicket::~CaptureTicket() = default;

std::unique_ptr<CaptureTicket> begin_capture(const NativeCaptureFrame &frame) {
    auto request = take(frame.host);
    if (!request) return {};
    try {
        const bool supportedFormat = frame.format == VK_FORMAT_R8G8B8A8_UNORM || frame.format == VK_FORMAT_B8G8R8A8_UNORM
            || frame.format == VK_FORMAT_R8G8B8A8_SRGB || frame.format == VK_FORMAT_B8G8R8A8_SRGB;
        if (!frame.transferable || !supportedFormat || !frame.width || !frame.height
            || uint64_t(frame.width) * frame.height > 64ULL * 1024 * 1024
            || !frame.gpu || !frame.device || !frame.command || !frame.image) {
            deliver(request); return {};
        }
        auto ticket = std::unique_ptr<CaptureTicket>(new CaptureTicket);
        auto &capture = *ticket->impl;
        capture.request = std::move(request); capture.device = frame.device;
        capture.width = frame.width; capture.height = frame.height; capture.format = frame.format;
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = VkDeviceSize(frame.width) * frame.height * 4;
        bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (vkCreateBuffer(frame.device, &bufferInfo, nullptr, &capture.buffer) != VK_SUCCESS) return {};
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(frame.device, capture.buffer, &requirements);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(frame.gpu, &properties);
        uint32_t type = UINT32_MAX;
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if ((requirements.memoryTypeBits & (1u << i)) && (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
                type = i;
                if (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) break;
            }
        }
        if (type == UINT32_MAX) return {};
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size; allocation.memoryTypeIndex = type;
        if (vkAllocateMemory(frame.device, &allocation, nullptr, &capture.memory) != VK_SUCCESS
            || vkBindBufferMemory(frame.device, capture.buffer, capture.memory, 0) != VK_SUCCESS) return {};

        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = frame.image; barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(frame.command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; copy.imageExtent = {frame.width, frame.height, 1};
        vkCmdCopyImageToBuffer(frame.command, frame.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, capture.buffer, 1, &copy);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT; barrier.dstAccessMask = 0;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(frame.command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        return ticket;
    } catch (...) {
        deliver(request);
        return {};
    }
}
void finish_capture(CaptureTicket *ticket, VkFence fence) {
    if (!ticket) return;
    auto &capture = *ticket->impl;
    if (!fence || vkWaitForFences(capture.device, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
        deliver(capture.request); return;
    }
    void *mapped = nullptr;
    if (vkMapMemory(capture.device, capture.memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) {
        deliver(capture.request); return;
    }
    VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
    range.memory = capture.memory; range.size = VK_WHOLE_SIZE;
    if (vkInvalidateMappedMemoryRanges(capture.device, 1, &range) != VK_SUCCESS) {
        vkUnmapMemory(capture.device, capture.memory); deliver(capture.request); return;
    }
    std::shared_ptr<std::vector<uint8_t>> rgba;
    try {
        rgba = std::make_shared<std::vector<uint8_t>>(size_t(capture.width) * capture.height * 4);
    } catch (...) {
        vkUnmapMemory(capture.device, capture.memory); deliver(capture.request); return;
    }
    std::memcpy(rgba->data(), mapped, rgba->size());
    vkUnmapMemory(capture.device, capture.memory);
    if (capture.format == VK_FORMAT_B8G8R8A8_UNORM || capture.format == VK_FORMAT_B8G8R8A8_SRGB)
        for (size_t offset = 0; offset < rgba->size(); offset += 4) std::swap((*rgba)[offset], (*rgba)[offset + 2]);
    deliver(capture.request, std::move(rgba), capture.width, capture.height);
}
}
