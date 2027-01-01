// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "unwritten.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>

namespace nwvk {
namespace {

enum : uint8_t {
    Known = 1,
    Needed = 2,
    Filled = 4,
    GivenUp = 8,
};

constexpr MTLStages Everything = MTLStageVertex | MTLStageFragment | MTLStageDispatch | MTLStageBlit;

template <class Func>
void Each(const Unwritten& image, const PartRange& range, Func&& func) {
    const uint32_t lastLevel = std::min(range.level + range.levels, image.levels);
    const uint32_t lastLayer = std::min(range.layer + range.layers, image.layers);
    for (uint32_t aspect = 0; aspect < image.aspectCount; ++aspect) {
        if (image.aspectCount == 2 && !(range.aspects & (aspect ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT))) continue;
        for (uint32_t level = range.level; level < lastLevel; ++level)
            for (uint32_t layer = range.layer; layer < lastLayer; ++layer) func((aspect * image.levels + level) * image.layers + layer);
    }
}

struct {
    std::atomic<bool> on{false};
    std::atomic<uint32_t> frame{0};
    std::atomic<uint32_t> created{0}, written{0}, images{0}, buffers{0}, inPlace{0}, emptyLoads{0}, heldBack{0};
    std::mutex mutex;
    uint32_t lines = 0;
    std::chrono::steady_clock::time_point minute, period;

    void Name(Unwritten& u, size_t parts, FirstUses::Reason reason) {
        if (!on || std::exchange(u.reported, true)) return;
        {
            constexpr uint32_t LinesPerMinute = 14;
            std::scoped_lock lock{mutex};
            const auto now = std::chrono::steady_clock::now();
            if (now - minute >= std::chrono::minutes{1}) minute = now, lines = 0;
            if (++lines > LinesPerMinute) {
                ++heldBack;
                return;
            }
        }
        static constexpr const char* Names[]{"read by a shader", "bound as a storage image", "source of a copy", "written only in part"};
        Log("first use: image %ux%ux%u format %d, %zu of %u parts unwritten when %s, frame %u", u.image->extent.width, u.image->extent.height,
            u.image->extent.depth, int(u.image->format), parts, u.Parts(), Names[size_t(reason)], frame.load());
    }
} report;

}

Unwritten::Unwritten(Image& i) : image{&i} {
    aspectCount = i.info->depth() && i.info->stencil() ? 2 : 1;
    levels = i.levels;
    layers = i.type == VK_IMAGE_TYPE_3D ? 1 : i.layers;
    marks.assign(Parts(), true);
    left = Parts();
    if (report.on) ++report.created;
}

void Placement::Add(Image& image) {
    std::scoped_lock lock{mutex};
    const uint64_t first = image.offset, end = first + image.footprint.size;
    for (Image* other : images) {
        if (other->offset >= end || first >= other->offset + other->footprint.size) continue;
        for (Image* i : {&image, other})
            if (i->unwritten) i->unwritten->shared = true;
    }
    images.push_back(&image);
}

void Placement::Remove(Image& image) {
    std::scoped_lock lock{mutex};
    std::erase(images, &image);
}

PartRange PartsOf(const ImageView& view, VkImageAspectFlags aspects) {
    const bool volume = view.image->type == VK_IMAGE_TYPE_3D;
    return {aspects, view.range.baseMipLevel, view.range.levelCount, volume ? 0 : view.range.baseArrayLayer, volume ? 1 : view.range.layerCount};
}

void StartFirstUseReport() {
    report.on = std::getenv("NWVK_REPORT_FIRST_USE") != nullptr;
    if (!report.on) return;
    std::scoped_lock lock{report.mutex};
    report.minute = report.period = std::chrono::steady_clock::now();
    report.lines = 0;
    for (auto* count : {&report.created, &report.written, &report.images, &report.buffers, &report.inPlace, &report.emptyLoads, &report.heldBack}) *count = 0;
    Log("first use: report on");
}

void CountPresent() {
    if (!report.on.load(std::memory_order_relaxed)) return;
    const uint32_t frame = ++report.frame;
    {
        std::scoped_lock lock{report.mutex};
        const auto now = std::chrono::steady_clock::now();
        if (now - report.period < std::chrono::seconds{10}) return;
        report.period = now;
    }
    const uint32_t created = report.created.exchange(0), written = report.written.exchange(0), images = report.images.exchange(0), buffers = report.buffers.exchange(0),
                   inPlace = report.inPlace.exchange(0), loads = report.emptyLoads.exchange(0), heldBack = report.heldBack.exchange(0);
    if (!(created | written | images | inPlace | loads | heldBack)) return;
    Log("first use, 10 s to frame %u: %u new images, %u now written in full, %u cleared in front of %u command buffers, %u clears in place, %u loads from zero, %u lines held back",
        frame, created, written, images, buffers, inPlace, loads, heldBack);
}

FirstUses::Entry& FirstUses::Find(const std::shared_ptr<Unwritten>& image) {
    const auto [it, isNew] = places_.try_emplace(image.get(), entries_.size());
    if (isNew) entries_.push_back({image, std::vector<uint8_t>(image->Parts())});
    return entries_[it->second];
}

void FirstUses::Discard(const std::shared_ptr<Unwritten>& image, const PartRange& range) {
    auto& e = Find(image);
    const bool shared = image->shared;
    Each(*image, range, [&](uint32_t part) {
        if (shared) e.parts[part] = (e.parts[part] & ~Known) | GivenUp;
        else if (!(e.parts[part] & Known)) e.parts[part] |= GivenUp;
    });
}

std::vector<uint32_t> FirstUses::Need(const std::shared_ptr<Unwritten>& image, const PartRange& range, Reason reason) {
    auto& e = Find(image);
    const bool shared = image->shared;
    std::vector<uint32_t> here;
    Each(*image, range, [&](uint32_t part) {
        auto& state = e.parts[part];
        if (state & Known) return;
        if (shared && state & GivenUp) {
            here.push_back(part);
            state = (state & ~GivenUp) | Known | Filled;
        } else {
            state = (state & ~GivenUp) | Known | Needed;
            e.reason = reason;
        }
    });
    const void* none = nullptr;
    if (reason == Reason::Partial || reason == Reason::Storage) image->writer.compare_exchange_strong(none, this);
    if (!here.empty()) {
        ++report.inPlace;
        std::scoped_lock lock{image->mutex};
        report.Name(*image, here.size(), reason);
    }
    return here;
}

void FirstUses::Fill(const std::shared_ptr<Unwritten>& image, const PartRange& range) {
    auto& e = Find(image);
    Each(*image, range, [&](uint32_t part) { e.parts[part] = (e.parts[part] & ~GivenUp) | Known | Filled; });
    const void* none = nullptr;
    image->writer.compare_exchange_strong(none, this);
}

bool FirstUses::MayStartEmpty(const std::shared_ptr<Unwritten>& image, const PartRange& range) {
    auto& e = Find(image);
    const bool shared = image->shared;
    const void* writer = image->writer;
    if (!shared && writer && writer != this) return false;
    std::scoped_lock lock{image->mutex};
    bool empty = true;
    Each(*image, range, [&](uint32_t part) {
        empty = empty && !(e.parts[part] & Known) && e.parts[part] & GivenUp && (shared || image->marks[part]);
    });
    if (empty) ++report.emptyLoads;
    return empty;
}

id<MTLCommandBuffer> FirstUses::Settle(Device& device) {
    id<MTLCommandBuffer> commands = nil;
    std::vector<uint32_t> clear;
    for (auto& e : entries_) {
        auto& u = *e.image;
        std::scoped_lock lock{u.mutex};
        if (!u.image) continue;
        clear.clear();
        uint32_t left = 0;
        for (uint32_t part = 0; part < e.parts.size(); ++part) {
            const uint8_t state = e.parts[part];
            if (state & Needed && u.marks[part]) clear.push_back(part);
            if (state & (Needed | Filled)) u.marks[part] = false;
            if (u.shared && state & GivenUp) u.marks[part] = true;
            left += u.marks[part];
        }
        if (u.left.exchange(left, std::memory_order_acq_rel) && !left) ++report.written;
        if (clear.empty()) continue;
        ++report.images;
        report.Name(u, clear.size(), e.reason);
        if (!commands) {
            MTLCommandBufferDescriptor* d = [MTLCommandBufferDescriptor new];
            d.retainedReferences = YES;
            commands = [device.queue->mtl commandBufferWithDescriptor:d];
            ++report.buffers;
        }
        EncodeZero(device, commands, *u.image, clear);
    }
    Reset();
    return commands;
}

void EncodeZero(Device& device, id<MTLCommandBuffer> commands, const Image& image, std::span<const uint32_t> parts) {
    const auto& info = *image.info;
    const bool volume = image.type == VK_IMAGE_TYPE_3D;
    const uint32_t layers = volume ? 1 : image.layers;
    const bool combined = info.depth() && info.stencil();
    const auto split = [&](uint32_t part, bool& stencil, uint32_t& level, uint32_t& layer) {
        layer = part % layers;
        level = part / layers % image.levels;
        stencil = part / layers / image.levels || !info.depth();
    };
    if (image.samples > 1) {
        for (const uint32_t part : parts) {
            bool stencil;
            uint32_t level, layer;
            split(part, stencil, level, layer);
            MTLRenderPassDescriptor* d = [MTLRenderPassDescriptor new];
            const auto fill = [&](MTLRenderPassAttachmentDescriptor* a, bool clears) {
                a.texture = image.texture;
                a.level = level;
                a.slice = layer;
                a.loadAction = clears ? MTLLoadActionClear : MTLLoadActionLoad;
                a.storeAction = MTLStoreActionStore;
            };
            if (info.aspects == VK_IMAGE_ASPECT_COLOR_BIT) {
                fill(d.colorAttachments[0], true);
                d.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
            }
            if (info.depth()) fill(d.depthAttachment, !stencil), d.depthAttachment.clearDepth = 0;
            if (info.stencil()) fill(d.stencilAttachment, stencil), d.stencilAttachment.clearStencil = 0;
            id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:d];
            [encoder barrierAfterQueueStages:Everything beforeStages:MTLStageVertex | MTLStageFragment];
            [encoder endEncoding];
        }
        return;
    }
    id<MTLBuffer> zeros = device.Zeros();
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit barrierAfterQueueStages:Everything beforeStages:MTLStageBlit];
    for (const uint32_t part : parts) {
        bool stencil;
        uint32_t level, layer;
        split(part, stencil, level, layer);
        const NSUInteger width = std::max(image.extent.width >> level, 1u), height = std::max(image.extent.height >> level, 1u);
        const NSUInteger depth = volume ? std::max(image.extent.depth >> level, 1u) : 1;
        const NSUInteger bytes = combined && stencil ? 1 : info.blockBytes;
        const MTLBlitOption option = !combined ? MTLBlitOptionNone : stencil ? MTLBlitOptionStencilFromDepthStencil : MTLBlitOptionDepthFromDepthStencil;
        const NSUInteger row = (width + info.blockWidth - 1) / info.blockWidth * bytes;
        const NSUInteger strip = std::max<NSUInteger>(zeros.length / row, 1) * info.blockHeight;
        for (NSUInteger z = 0; z < depth; ++z)
            for (NSUInteger y = 0; y < height; y += strip) {
                const NSUInteger rows = std::min(strip, height - y);
                [blit copyFromBuffer:zeros sourceOffset:0 sourceBytesPerRow:row
                    sourceBytesPerImage:row * ((rows + info.blockHeight - 1) / info.blockHeight) sourceSize:MTLSizeMake(width, rows, 1)
                              toTexture:image.texture destinationSlice:layer destinationLevel:level destinationOrigin:MTLOriginMake(0, y, z)
                                options:option];
            }
    }
    [blit endEncoding];
}

}
