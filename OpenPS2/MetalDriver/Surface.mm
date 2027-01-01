// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "command.h"
#include "entries.h"
#include "loss.h"

#import <QuartzCore/CAMetalLayer.h>

#include <TargetConditionals.h>
#include <algorithm>
#include <chrono>

namespace nwvk {
namespace {

constexpr VkSurfaceFormatKHR Formats[] = {
    {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    {VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
};
constexpr VkPresentModeKHR Modes[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};

struct Surface {
    CAMetalLayer* layer = nil;
};

struct Swapchain {
    Device* device = nullptr;
    CAMetalLayer* layer = nil;
    struct Slot {
        std::unique_ptr<Image> image;
        bool busy = false;
    };
    std::vector<Slot> slots;
    uint32_t next = 0;
    uint32_t presenting = 0;
    std::mutex mutex;
    std::condition_variable freed;
};

VkExtent2D LayerExtent(CAMetalLayer* layer) {
    CGSize size = layer.drawableSize;
    if (size.width < 1 || size.height < 1)
        size = CGSizeMake(layer.bounds.size.width * layer.contentsScale, layer.bounds.size.height * layer.contentsScale);
    return {std::max(uint32_t(size.width), 1u), std::max(uint32_t(size.height), 1u)};
}

template <class T, size_t N>
VkResult List(const T (&all)[N], uint32_t* count, T* out) {
    if (!out) {
        *count = N;
        return VK_SUCCESS;
    }
    const uint32_t n = std::min<uint32_t>(*count, N);
    std::copy_n(all, n, out);
    *count = n;
    return n < N ? VK_INCOMPLETE : VK_SUCCESS;
}

}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateMetalSurfaceEXT(VkInstance, const VkMetalSurfaceCreateInfoEXT* info, const VkAllocationCallbacks*,
                                                       VkSurfaceKHR* out) {
    auto surface = std::make_unique<Surface>();
    surface->layer = const_cast<CAMetalLayer*>(info->pLayer);
    *out = To<VkSurfaceKHR>(surface.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroySurfaceKHR(VkInstance, VkSurfaceKHR surface, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<Surface>(surface); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32* out) {
    *out = VK_TRUE;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR* out) {
    *out = {};
    out->minImageCount = 2;
    out->maxImageCount = 8;
    out->currentExtent = LayerExtent(From<Surface>(surface)->layer);
    out->minImageExtent = {1, 1};
    out->maxImageExtent = {16384, 16384};
    out->maxImageArrayLayers = 1;
    out->supportedTransforms = out->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    out->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    out->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkSurfaceFormatKHR* out) {
    return List(Formats, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkPresentModeKHR* out) {
    return List(Modes, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateSwapchainKHR(VkDevice handle, const VkSwapchainCreateInfoKHR* info, const VkAllocationCallbacks*,
                                                    VkSwapchainKHR* out) {
    @autoreleasepool {
        auto* device = From<Device>(handle);
        auto chain = std::make_unique<Swapchain>();
        chain->device = device;
        chain->layer = From<Surface>(info->surface)->layer;
        const auto& format = Format(info->imageFormat);
        chain->layer.device = device->mtl;
        chain->layer.pixelFormat = format.pixel;
        chain->layer.framebufferOnly = NO;
        chain->layer.opaque = info->compositeAlpha == VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        chain->layer.drawableSize = CGSizeMake(info->imageExtent.width, info->imageExtent.height);
#if TARGET_OS_OSX
        chain->layer.displaySyncEnabled = info->presentMode != VK_PRESENT_MODE_IMMEDIATE_KHR;
#endif
        for (uint32_t i = 0; i < std::max(info->minImageCount, 2u); ++i) {
            auto image = std::make_unique<Image>();
            image->device = device;
            image->type = VK_IMAGE_TYPE_2D;
            image->format = info->imageFormat;
            image->info = &format;
            image->extent = {info->imageExtent.width, info->imageExtent.height, 1};
            image->usage = info->imageUsage;
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format.pixel width:info->imageExtent.width
                                                                                        height:info->imageExtent.height mipmapped:NO];
            d.storageMode = MTLStorageModePrivate;
            d.hazardTrackingMode = MTLHazardTrackingModeUntracked;
            d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
            if (info->imageUsage & VK_IMAGE_USAGE_STORAGE_BIT) d.usage |= MTLTextureUsageShaderWrite;
            image->descriptor = d;
            image->texture = [device->mtl newTextureWithDescriptor:d];
            if (!image->texture) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "swapchain image");
            device->MakeResident(image->texture);
            chain->slots.push_back({std::move(image), false});
        }
        *out = To<VkSwapchainKHR>(chain.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroySwapchainKHR(VkDevice, VkSwapchainKHR handle, const VkAllocationCallbacks*) {
    auto* chain = From<Swapchain>(handle);
    if (!chain) return;
    @autoreleasepool {
        {
            std::unique_lock lock{chain->mutex};
            chain->freed.wait(lock, [&] { return chain->presenting == 0; });
        }
        for (auto& slot : chain->slots) chain->device->EndResidency(slot.image->texture);
        delete chain;
    }
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetSwapchainImagesKHR(VkDevice, VkSwapchainKHR handle, uint32_t* count, VkImage* out) {
    auto* chain = From<Swapchain>(handle);
    if (!out) {
        *count = uint32_t(chain->slots.size());
        return VK_SUCCESS;
    }
    const uint32_t n = std::min<uint32_t>(*count, uint32_t(chain->slots.size()));
    for (uint32_t i = 0; i < n; ++i) out[i] = To<VkImage>(chain->slots[i].image.get());
    *count = n;
    return n < chain->slots.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkAcquireNextImageKHR(VkDevice device, VkSwapchainKHR handle, uint64_t timeout, VkSemaphore semaphore_, VkFence fence,
                                                     uint32_t* index) {
    auto* chain = From<Swapchain>(handle);
    if (Lost(*From<Device>(device))) return VK_ERROR_DEVICE_LOST;
    {
        std::unique_lock lock{chain->mutex};
        auto& slot = chain->slots[chain->next];
        const auto ready = [&] { return !slot.busy; };
        if (timeout > uint64_t(INT64_MAX) / 2) chain->freed.wait(lock, ready);
        else if (!chain->freed.wait_for(lock, std::chrono::nanoseconds{timeout}, ready)) return timeout ? VK_TIMEOUT : VK_NOT_READY;
        *index = chain->next;
        chain->next = (chain->next + 1) % uint32_t(chain->slots.size());
    }
    if (auto* semaphore = From<Semaphore>(semaphore_)) {
        const uint64_t value = ++semaphore->binaryValue;
        semaphore->scheduled = value;
        semaphore->event.signaledValue = value;
    }
    if (fence) From<Fence>(fence)->Signal();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkQueuePresentKHR(VkQueue handle, const VkPresentInfoKHR* info) {
    if (Lost(*From<Queue>(handle)->device)) return VK_ERROR_DEVICE_LOST;
    CountPresent();
    @autoreleasepool {
        auto* queue = From<Queue>(handle);
        for (uint32_t i = 0; i < info->swapchainCount; ++i) {
            auto* chain = From<Swapchain>(info->pSwapchains[i]);
            const uint32_t index = info->pImageIndices[i];
            if (info->pResults) info->pResults[i] = VK_SUCCESS;
            id<CAMetalDrawable> drawable = [chain->layer nextDrawable];
            if (!drawable) continue;
            id<MTLTexture> source = chain->slots[index].image->texture;
            id<MTLTexture> target = drawable.texture;
            if (target.width != source.width || target.height != source.height || target.pixelFormat != source.pixelFormat) {
                if (info->pResults) info->pResults[i] = VK_SUBOPTIMAL_KHR;
                continue;
            }
            {
                std::scoped_lock lock{chain->mutex};
                chain->slots[index].busy = true;
                ++chain->presenting;
            }
            std::scoped_lock lock{queue->mutex};
            queue->device->FlushResidency();
            id<MTLCommandBuffer> cb = [queue->mtl commandBuffer];
            id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
            [blit barrierAfterQueueStages:MTLStageVertex | MTLStageFragment | MTLStageDispatch | MTLStageBlit beforeStages:MTLStageBlit];
            [blit copyFromTexture:source toTexture:target];
            [blit endEncoding];
            [cb presentDrawable:drawable];
            cb.label = @"presentation";
            const uint64_t number = queue->submitted;
            [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
              if (done.error) ReportFailedBuffer(*queue->device, number, done);
              std::scoped_lock guard{chain->mutex};
              chain->slots[index].busy = false;
              --chain->presenting;
              chain->freed.notify_all();
            }];
            [cb commit];
        }
    }
    return VK_SUCCESS;
}

}
