// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <bit>

#include "common/alignment.h"
#include "video_core/renderer_vulkan/vk_geometry_scratch.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"

namespace Vulkan {
namespace {
constexpr VkDeviceSize BLOCK_SIZE = 16ULL << 20;
constexpr VkDeviceSize RANGE_ALIGNMENT = 256;
}

GeometryScratch::GeometryScratch(MemoryAllocator& memory_allocator_, Scheduler& scheduler_)
    : memory_allocator{memory_allocator_}, scheduler{scheduler_} {}

GeometryScratch::~GeometryScratch() = default;

GeometryScratch::Range GeometryScratch::Allocate(VkDeviceSize size) {
    size = Common::AlignUp((std::max)(size, VkDeviceSize{16}), RANGE_ALIGNMENT);
    const auto fits = [size](const Block& block) { return block.used + size <= block.size; };
    if (blocks.empty() || !fits(blocks[current])) {
        const auto reusable = std::ranges::find_if(blocks, [&](const Block& block) {
            return block.size >= size && scheduler.IsFree(block.tick);
        });
        if (reusable != blocks.end()) {
            current = static_cast<size_t>(std::distance(blocks.begin(), reusable));
            blocks[current].used = 0;
        } else {
            CreateBlock((std::max)(BLOCK_SIZE, std::bit_ceil(size)));
        }
    }
    Block& block = blocks[current];
    const VkDeviceSize offset = block.used;
    block.used += size;
    block.tick = scheduler.CurrentTick();
    return Range{*block.buffer, offset, size};
}

void GeometryScratch::CreateBlock(VkDeviceSize size) {
    const VkBufferCreateInfo buffer_ci{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = size,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    blocks.push_back(Block{
        .buffer = memory_allocator.CreateBuffer(buffer_ci, MemoryUsage::DeviceLocal),
        .size = size,
        .used = 0,
        .tick = scheduler.CurrentTick(),
    });
    current = blocks.size() - 1;
}

}
