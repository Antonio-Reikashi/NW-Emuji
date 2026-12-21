// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class MemoryAllocator;
class Scheduler;

class GeometryScratch {
public:
    struct Range {
        VkBuffer buffer;
        VkDeviceSize offset;
        VkDeviceSize size;
    };

    explicit GeometryScratch(MemoryAllocator& memory_allocator, Scheduler& scheduler);
    ~GeometryScratch();

    GeometryScratch(const GeometryScratch&) = delete;
    GeometryScratch& operator=(const GeometryScratch&) = delete;

    [[nodiscard]] Range Allocate(VkDeviceSize size);

private:
    struct Block {
        vk::Buffer buffer;
        VkDeviceSize size;
        VkDeviceSize used;
        u64 tick;
    };

    void CreateBlock(VkDeviceSize size);

    MemoryAllocator& memory_allocator;
    Scheduler& scheduler;
    std::vector<Block> blocks;
    size_t current{};
};

}
