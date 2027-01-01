// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vulkan/vulkan_core.h>

namespace nwvita {
struct InterpolationFrame {
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    const void *host = nullptr;
};
#if defined(NW_NATIVE_METAL_CHECK)
bool submit_native_screen(VkDevice device, VkQueue queue, VkImageView view, VkImage target,
                          VkCommandBuffer producer, VkSemaphore acquired, unsigned filter,
                          uint32_t width, uint32_t height, bool stretch);
bool enlarges_screen() noexcept;
#endif
bool interpolate_frame(const InterpolationFrame &) noexcept;
bool copy_in_between(VkDevice device, VkImage image) noexcept;
uint64_t plan_in_between(bool &engaged) noexcept;
}
