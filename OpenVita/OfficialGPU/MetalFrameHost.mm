// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
#import <QuartzCore/CAMetalLayer.h>
#import <CoreText/CoreText.h>
#include "MetalFrameHost.h"
#include "NativeFrameObserver.h"
#include <vulkan/vulkan_metal.h>
#include <stdexcept>

namespace nwvita {
struct MetalFrameHost::Platform {
    CAMetalLayer *__strong layer;
    explicit Platform(CAMetalLayer *value) : layer(value) {}
};

MetalFrameHost::MetalFrameHost(void *layer)
    : platform(std::make_unique<Platform>((__bridge CAMetalLayer *)layer)) {
    if (!layer || ![platform->layer isKindOfClass:CAMetalLayer.class])
        throw std::invalid_argument("Vita Vulkan frame host requires a CAMetalLayer");
}
MetalFrameHost::~MetalFrameHost() { clear_frame_observer(this); }

void MetalFrameHost::set_drawable_size(int width, int height) {
    NSCAssert(NSThread.isMainThread, @"Metal layer layout requires the main thread");
    if (width <= 0 || height <= 0) {
        pixels.store(0, std::memory_order_release);
        publish_drawable_changed(this, 0, 0);
        return;
    }
    platform->layer.drawableSize = CGSizeMake(width, height);
    pixels.store((uint64_t(uint32_t(width)) << 32) | uint32_t(height), std::memory_order_release);
    publish_drawable_changed(this, drawable_width(), drawable_height());
}
void MetalFrameHost::set_active(bool value) {
    active.store(value, std::memory_order_release);
    publish_drawable_changed(this, drawable_width(), drawable_height());
}
renderer::DisplayHandle MetalFrameHost::handle() const { return {}; }
void *MetalFrameHost::metal_layer() const { return (__bridge void *)platform->layer; }
int MetalFrameHost::drawable_width() const {
    return active.load(std::memory_order_acquire) ? int(pixels.load(std::memory_order_acquire) >> 32) : 0;
}
int MetalFrameHost::drawable_height() const {
    return active.load(std::memory_order_acquire) ? int(uint32_t(pixels.load(std::memory_order_acquire))) : 0;
}
std::vector<std::string> MetalFrameHost::font_dirs() const {
    std::vector<std::string> directories{ "/System/Library/Fonts/", "/System/Library/Fonts/Supplemental/" };
    CTFontRef font = CTFontCreateWithName(CFSTR("ArialMT"), 16, nullptr);
    if (font) {
        CFTypeRef attribute = CTFontCopyAttribute(font, kCTFontURLAttribute);
        if (attribute && CFGetTypeID(attribute) == CFURLGetTypeID()) {
            NSURL *url = (__bridge NSURL *)attribute;
            if (url.isFileURL) {
                NSString *directory = url.URLByDeletingLastPathComponent.path;
                if (directory.length) directories.emplace_back(directory.fileSystemRepresentation);
            }
        }
        if (attribute) CFRelease(attribute);
        CFRelease(font);
    }
    return directories;
}
const renderer::VulkanSurfaceProvider *MetalFrameHost::vulkan_surface_provider() const { return this; }
std::vector<const char *> MetalFrameHost::instance_extensions() const {
    return { VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_METAL_SURFACE_EXTENSION_NAME };
}
VkSurfaceKHR MetalFrameHost::create_surface(VkInstance instance) const {
    if (!instance || !active.load(std::memory_order_acquire) || !pixels.load(std::memory_order_acquire)) {
        last_result.store(VK_NOT_READY, std::memory_order_relaxed);
        return VK_NULL_HANDLE;
    }
    const auto create = reinterpret_cast<PFN_vkCreateMetalSurfaceEXT>(vkGetInstanceProcAddr(instance, "vkCreateMetalSurfaceEXT"));
    if (!create) {
        last_result.store(VK_ERROR_EXTENSION_NOT_PRESENT, std::memory_order_relaxed);
        return VK_NULL_HANDLE;
    }
    VkMetalSurfaceCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT;
    info.pLayer = platform->layer;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const VkResult result = create(instance, &info, nullptr, &surface);
    last_result.store(result, std::memory_order_relaxed);
    return result == VK_SUCCESS ? surface : VK_NULL_HANDLE;
}
void MetalFrameHost::destroy_surface(VkInstance instance, VkSurfaceKHR surface) const {
    if (!instance || !surface) return;
    const auto destroy = reinterpret_cast<PFN_vkDestroySurfaceKHR>(vkGetInstanceProcAddr(instance, "vkDestroySurfaceKHR"));
    if (destroy) destroy(instance, surface, nullptr);
}
VkResult MetalFrameHost::last_surface_result() const {
    return VkResult(last_result.load(std::memory_order_relaxed));
}
}

extern "C" void *get_metal_layer_from_view(void *view) {
    if (!view) return nullptr;
    id object = (__bridge id)view;
    if (![object respondsToSelector:@selector(layer)]) return nullptr;
    CALayer *layer = [object layer];
    return [layer isKindOfClass:CAMetalLayer.class] ? (__bridge void *)layer : nullptr;
}
