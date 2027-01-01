// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <span>
#include <memory>
#include <optional>

#include "common/common_types.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
class MemoryAllocator;
class Scheduler;
struct Frame;

#ifdef NW_METAL_PRESENT
struct ScreenLayer {
    VkImageView view;
    std::array<float, 32> constants;
    enum class Blend { Opaque, Premultiplied, Coverage } blend;
    enum class Filter { Nearest, Linear, Bicubic } filter;
};
#endif

class MetalPresent {
public:
    struct Output {
        VkImage image;
        u32 width;
        u32 height;
        VkSemaphore wait;
        u64 wait_value;
    };

    explicit MetalPresent(const Device& device, MemoryAllocator& allocator, Scheduler& scheduler, bool scene = false);
    ~MetalPresent();

    MetalPresent(const MetalPresent&) = delete;
    MetalPresent& operator=(const MetalPresent&) = delete;

    bool PresentDirect(VkImage image, u32 width, u32 height, VkSemaphore ready, VkFence done,
                       void* layer, u32 drawable_width, u32 drawable_height);

    [[nodiscard]] bool WantsNativeFrames(u32 native_width, u32 native_height, u32 drawable_width,
                                         u32 drawable_height) const;

    [[nodiscard]] bool Wanted() const;

    [[nodiscard]] std::optional<Output> Process(VkImage image, u32 width, u32 height,
                                                VkFormat format, VkSemaphore ready, void* layer,
                                                u32 drawable_width, u32 drawable_height);

#ifdef NW_METAL_PRESENT
    bool DrawScene(VkImageView input, VkImageView output, VkRect2D viewport, VkRect2D clip,
                   std::array<float, 4> uv, VkSamplerAddressMode address, bool linear);
    bool Compose(std::span<const ScreenLayer> layers, Frame& frame);
#endif
    bool PresentPaced(VkImage image, u32 width, u32 height, VkSemaphore ready, VkFence done, void* layer,
                      u32 drawable_width, u32 drawable_height);
    bool CopyNative(VkImage src, VkImage dst, VkSemaphore acquired, VkSemaphore ready,
                    VkSemaphore rendered, VkFence fence, u32 index, vk::CommandBuffer finish);

    void NoteUndrawnFrame(u64 dropped_draws);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}
