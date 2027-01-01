// SPDX-License-Identifier: ISC
#include <vulkan/vulkan.h>

extern "C" PFN_vkGetInstanceProcAddr NWN64VulkanLoader() {
    return &vkGetInstanceProcAddr;
}
