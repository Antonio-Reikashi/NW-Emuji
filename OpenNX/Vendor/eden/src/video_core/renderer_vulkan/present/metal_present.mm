// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <format>
#include <future>
#include <string>
#include <algorithm>
#include <array>
#include <vector>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <mach/mach.h>
#include <sys/resource.h>

#include "common/logging.h"
#include "video_core/frame_skip.h"
#include "video_core/renderer_vulkan/present/metal_present.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_present_manager.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

#include <vulkan/vulkan_metal.h>

#include "NWFrameInterpolator.h"
#include "NWPacedPresent.h"
#include "NWFrameUpscaler.h"

@interface NSObject (PresentationGpuMeter)
+ (void)startGPUMeter;
+ (double)gpuBusyShare;
@end

namespace Vulkan {

namespace {

namespace Options = VideoCommon::PresentOptions;

constexpr double stats_span = 4.0;

struct CpuTimes {
    double gpu_thread{};
    double worker{};
    double process{};
};

CpuTimes ReadCpuTimes() {
    CpuTimes times;
    thread_act_array_t threads{};
    mach_msg_type_number_t count{};
    if (task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS) {
        for (mach_msg_type_number_t i = 0; i < count; ++i) {
            thread_extended_info_data_t info{};
            mach_msg_type_number_t size = THREAD_EXTENDED_INFO_COUNT;
            if (thread_info(threads[i], THREAD_EXTENDED_INFO, reinterpret_cast<thread_info_t>(&info),
                            &size) == KERN_SUCCESS) {
                const double ms = double(info.pth_user_time + info.pth_system_time) / 1e6;
                if (std::strcmp(info.pth_name, "GPU") == 0) {
                    times.gpu_thread += ms;
                } else if (std::strcmp(info.pth_name, "VulkanWorker") == 0) {
                    times.worker += ms;
                }
            }
            mach_port_deallocate(mach_task_self(), threads[i]);
        }
        vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads),
                      count * sizeof(thread_act_t));
    }
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        times.process = double(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) * 1e3 +
                        double(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e3;
    }
    return times;
}

Class GpuMeter() {
    static Class meter = NSClassFromString(@"NWEmujiUpscale");
    return meter;
}

}

std::string MetalPendingWork() {
    return {};
}

bool MetalDirectBindingsRequested() {
    @autoreleasepool {
        return [NSUserDefaults.standardUserDefaults boolForKey:@"nw.graphics.switchDirect"];
    }
}

struct MetalPresent::Impl {
    Impl(const Device& device_, MemoryAllocator& allocator_, Scheduler& scheduler_)
        : device{device_}, allocator{allocator_}, scheduler{scheduler_} {}

    ~Impl() {
        paced.Stop();
        if (!scene) Options::SetInBetweenReady(false);
        if (queue) {
            id<MTLCommandBuffer> last = [queue commandBuffer];
            [last commit];
            [last waitUntilCompleted];
        }
        if (out) {
            void(device.GetLogical().WaitIdle());
        }
    }

    const Device& device;
    MemoryAllocator& allocator;
    Scheduler& scheduler;

    PFN_vkExportMetalObjectsEXT export_objects{};
    bool prepared{};
    bool failed{};
    bool scene{};
    NSNumber* scene_started = nil;
    bool interpolator_ready{};
    u64 direct_logged{};
    bool direct_failed{};
    std::atomic<bool> upscaler_ready{};
    id<MTLDevice> mtl_device = nil;
    id<MTLCommandQueue> queue = nil;

    vk::Semaphore to_metal;
    vk::Semaphore from_metal;
    id<MTLSharedEvent> to_metal_event = nil;
    id<MTLSharedEvent> from_metal_event = nil;
    u64 to_metal_value{};
    u64 from_metal_value{};

    vk::CommandPool command_pool;
    std::vector<vk::CommandBuffer> acquires;
    vk::Image out;
    id<MTLTexture> out_texture = nil;
    u32 out_width{};
    u32 out_height{};
    VkFormat out_format{};

    NWFrameInterpolator interpolator;
    NWFrameUpscaler upscaler;
    NWPacedPresent paced;

    bool active{};
    bool handed_over{};
    int mode{};
    double last_arrival{};
    double interval{};
    double paced_logged{};
    int paced_level{};

    static constexpr bool statistics = false;
    std::string upscale_note;
    bool meter_started{};
    double stats_start{};
    unsigned stats_drawn{};
    unsigned stats_undrawn{};
    unsigned stats_presented{};
    unsigned stats_upscaled{};
    u64 dropped_draws{};
    u64 stats_dropped_draws{};
    CpuTimes stats_cpu{};
    std::atomic<unsigned> gpu_count{};
    std::atomic<double> gpu_sum{};
    std::atomic<double> gpu_max{};

    bool Prepare();
    vk::Semaphore CreateTimeline();
    id<MTLSharedEvent> EventOf(VkSemaphore semaphore);
    id<MTLTexture> TextureOf(VkImage image);
    bool EnsureOut(u32 width, u32 height, VkFormat format);
    void SignalToMetal(VkSemaphore ready);
    void Release(VkFence done);
    void ResetCadence();
    bool Enlarge(id<MTLCommandBuffer> cb, id<MTLTexture> picture, MTLSize size, id<MTLTexture> target);
    double OutputPeriod(int chosen, double now);
    void Watch(id<MTLCommandBuffer> command_buffer);
    void Report(double now);
};

bool MetalPresent::Impl::Prepare() {
    if (prepared || failed) {
        return prepared;
    }
    failed = true;
    const VkDevice logical = *device.GetLogical();
    export_objects = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(
        device.GetDispatchLoader().vkGetDeviceProcAddr(logical, "vkExportMetalObjectsEXT"));
    if (!export_objects) {
        LOG_WARNING(Render_Vulkan, "Metal post-processing off: the driver cannot export Metal objects");
        return false;
    }
    VkExportMetalDeviceInfoEXT device_info{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT,
        .pNext = nullptr,
        .mtlDevice = nil,
    };
    VkExportMetalObjectsInfoEXT info{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT,
        .pNext = &device_info,
    };
    export_objects(logical, &info);
    mtl_device = device_info.mtlDevice;
    if (!mtl_device) {
        return false;
    }
    try {
        to_metal = CreateTimeline();
        from_metal = CreateTimeline();
        command_pool = device.GetLogical().CreateCommandPool({
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex = device.GetGraphicsFamily(),
        });
    } catch (const vk::Exception& exception) {
        LOG_WARNING(Render_Vulkan, "Metal post-processing off: {}", exception.what());
        return false;
    }
    to_metal_event = EventOf(*to_metal);
    from_metal_event = EventOf(*from_metal);
    if (!to_metal_event || !from_metal_event) {
        LOG_WARNING(Render_Vulkan, "Metal post-processing off: no shared events for the semaphores");
        return false;
    }
    queue = [mtl_device newCommandQueue];
    if (scene) {
        if (!queue) return false;
        queue.label = @"scene";
        failed = false;
        prepared = true;
        return true;
    }
    queue.label = @"presentation post-processing";
    interpolator_ready = interpolator.Prepare(mtl_device);
    if (!interpolator_ready) {
        LOG_WARNING(Render_Vulkan, "In-between frames off: the application has no kernels for them");
    }
    failed = false;
    prepared = true;
    return true;
}

vk::Semaphore MetalPresent::Impl::CreateTimeline() {
    VkExportMetalObjectCreateInfoEXT exportable{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT,
        .pNext = nullptr,
        .exportObjectType = VK_EXPORT_METAL_OBJECT_TYPE_METAL_SHARED_EVENT_BIT_EXT,
    };
    VkSemaphoreTypeCreateInfo type{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
        .pNext = &exportable,
        .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
        .initialValue = 0,
    };
    return device.GetLogical().CreateSemaphore({
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        .pNext = &type,
        .flags = 0,
    });
}

id<MTLSharedEvent> MetalPresent::Impl::EventOf(VkSemaphore semaphore) {
    VkExportMetalSharedEventInfoEXT event{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_SHARED_EVENT_INFO_EXT,
        .pNext = nullptr,
        .semaphore = semaphore,
        .event = VK_NULL_HANDLE,
        .mtlSharedEvent = nil,
    };
    VkExportMetalObjectsInfoEXT info{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT,
        .pNext = &event,
    };
    export_objects(*device.GetLogical(), &info);
    return event.mtlSharedEvent;
}

id<MTLTexture> MetalPresent::Impl::TextureOf(VkImage image) {
    VkExportMetalTextureInfoEXT texture{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT,
        .pNext = nullptr,
        .image = image,
        .imageView = VK_NULL_HANDLE,
        .bufferView = VK_NULL_HANDLE,
        .plane = VK_IMAGE_ASPECT_PLANE_0_BIT,
        .mtlTexture = nil,
    };
    VkExportMetalObjectsInfoEXT info{
        .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT,
        .pNext = &texture,
    };
    export_objects(*device.GetLogical(), &info);
    return texture.mtlTexture;
}

bool MetalPresent::Impl::EnsureOut(u32 width, u32 height, VkFormat format) {
    if (out && out_width == width && out_height == height && out_format == format) {
        return out_texture != nil;
    }
    const auto& logical = device.GetLogical();
    if (out) {
        void(logical.WaitIdle());
        out_texture = nil;
        out = vk::Image{};
    }
    try {
        const VkExportMetalObjectCreateInfoEXT export_texture{
            .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT,
            .exportObjectType = VK_EXPORT_METAL_OBJECT_TYPE_METAL_TEXTURE_BIT_EXT,
        };
        out = allocator.CreateImage({
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .pNext = &export_texture,
            .flags = 0,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = {.width = width, .height = height, .depth = 1},
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                     VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        });
        auto command_buffers = command_pool.Allocate(1);
        vk::CommandBuffer command_buffer{command_buffers[0], device.GetDispatchLoader()};
        command_buffer.Begin({
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            .pInheritanceInfo = nullptr,
        });
        const std::array barriers{VkImageMemoryBarrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = *out,
            .subresourceRange{
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        }};
        command_buffer.PipelineBarrier(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, {}, {}, barriers);
        command_buffer.End();
        const vk::Fence fence = logical.CreateFence({
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
        });
        const VkSubmitInfo submit{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .pNext = nullptr,
            .waitSemaphoreCount = 0,
            .pWaitSemaphores = nullptr,
            .pWaitDstStageMask = nullptr,
            .commandBufferCount = 1,
            .pCommandBuffers = command_buffer.address(),
            .signalSemaphoreCount = 0,
            .pSignalSemaphores = nullptr,
        };
        {
            std::scoped_lock lock{scheduler.submit_mutex};
            vk::Check(device.GetGraphicsQueue().Submit(submit, *fence));
        }
        fence.Wait();
    } catch (const vk::Exception& exception) {
        LOG_WARNING(Render_Vulkan, "Post-processing image of {}x{}: {}", width, height,
                    exception.what());
        out = vk::Image{};
        return false;
    }
    out_width = width;
    out_height = height;
    out_format = format;
    out_texture = TextureOf(*out);
    return out_texture != nil;
}

void MetalPresent::Impl::SignalToMetal(VkSemaphore ready) {
    ++to_metal_value;
    const u64 wait_value = 0;
    const VkTimelineSemaphoreSubmitInfo values{
        .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
        .pNext = nullptr,
        .waitSemaphoreValueCount = 1,
        .pWaitSemaphoreValues = &wait_value,
        .signalSemaphoreValueCount = 1,
        .pSignalSemaphoreValues = &to_metal_value,
    };
    static constexpr VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkSemaphore signal = *to_metal;
    const VkSubmitInfo submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .pNext = &values,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &ready,
        .pWaitDstStageMask = &wait_stage,
        .commandBufferCount = 0,
        .pCommandBuffers = nullptr,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &signal,
    };
    std::scoped_lock lock{scheduler.submit_mutex};
    vk::Check(device.GetGraphicsQueue().Submit(submit, VK_NULL_HANDLE));
}

void MetalPresent::Impl::ResetCadence() {
    if (active) {
        paced.Stop();
        interpolator.Reset();
    }
    active = false;
    interval = last_arrival = 0;
}

void MetalPresent::Impl::Watch(id<MTLCommandBuffer> command_buffer) {
    Impl* target = this;
    [command_buffer addCompletedHandler:^(id<MTLCommandBuffer> done) {
      const double ms = (done.GPUEndTime - done.GPUStartTime) * 1000.0;
      if (ms <= 0) {
          return;
      }
      target->gpu_count.fetch_add(1);
      double sum = target->gpu_sum.load();
      while (!target->gpu_sum.compare_exchange_weak(sum, sum + ms)) {
      }
      double most = target->gpu_max.load();
      while (ms > most && !target->gpu_max.compare_exchange_weak(most, ms)) {
      }
    }];
}

void MetalPresent::Impl::Report(double now) {
    if (!statistics) {
        return;
    }
    if (!meter_started) {
        meter_started = true;
        if (Class meter = GpuMeter()) {
            [meter startGPUMeter];
        }
        stats_cpu = ReadCpuTimes();
        stats_start = now;
        return;
    }
    const double span = now - stats_start;
    if (span < stats_span) {
        return;
    }
    const CpuTimes cpu = ReadCpuTimes();
    const double busy = GpuMeter() ? [GpuMeter() gpuBusyShare] : -1.0;
    const unsigned count = gpu_count.exchange(0);
    const double sum = gpu_sum.exchange(0);
    const double most = gpu_max.exchange(0);
    LOG_INFO(Render_Vulkan,
             "presentation {:.1f}s: guest frames {:.1f}/s (drawn {:.1f}, undrawn {:.1f}), presented "
             "{:.1f}/s (enlarged {:.1f}), mode {}, interval "
             "{:.1f} ms, gpu busy {:.0f} ms/s, post-processing gpu {:.3f} ms avg {:.3f} ms max, "
             "cpu ms/s: gpu thread {:.0f}, worker {:.0f}, process {:.0f}, dropped draws {:.0f}/s, "
             "upscaler {}",
             span, (stats_drawn + stats_undrawn) / span, stats_drawn / span, stats_undrawn / span,
             stats_presented / span, stats_upscaled / span, mode,
             interval * 1000.0,
             busy >= 0 ? busy * 1000.0 : -1.0, count ? sum / count : 0.0, most,
             (cpu.gpu_thread - stats_cpu.gpu_thread) / span, (cpu.worker - stats_cpu.worker) / span,
             (cpu.process - stats_cpu.process) / span,
             double(dropped_draws - stats_dropped_draws) / span, upscaler.Path());
    stats_cpu = cpu;
    stats_start = now;
    stats_drawn = stats_undrawn = stats_presented = stats_upscaled = 0;
    stats_dropped_draws = dropped_draws;
}

MetalPresent::MetalPresent(const Device& device, MemoryAllocator& allocator, Scheduler& scheduler, bool scene)
    : impl{std::make_unique<Impl>(device, allocator, scheduler)} {
    impl->scene = scene;
}

MetalPresent::~MetalPresent() = default;

bool MetalPresent::WantsNativeFrames(u32 native_width, u32 native_height, u32 drawable_width,
                                     u32 drawable_height) const {
    if (!NWFrameUpscaler::Requested() || !impl->upscaler_ready.load(std::memory_order_relaxed)) {
        return false;
    }
    if (native_width == 0 || native_height == 0 || native_width >= drawable_width ||
        native_height >= drawable_height) {
        return false;
    }
    const double native_aspect = double(native_width) / native_height;
    const double drawable_aspect = double(drawable_width) / drawable_height;
    return std::abs(native_aspect / drawable_aspect - 1.0) < 0.02;
}

#ifdef NW_METAL_PRESENT


bool MetalPresent::DrawScene(VkImageView input, VkImageView output, VkRect2D viewport, VkRect2D clip,
                             std::array<float, 4> uv, VkSamplerAddressMode address, bool linear) {
    return false;
}

bool MetalPresent::Compose(std::span<const ScreenLayer> layers, Frame& frame) {
    return false;
}
#endif

bool MetalPresent::CopyNative(VkImage src, VkImage dst, VkSemaphore acquired, VkSemaphore ready,
                              VkSemaphore rendered, VkFence fence, u32 index, vk::CommandBuffer finish) {
    return false;
}

bool MetalPresent::Wanted() const {
    return (Options::FrameGenMode() != Options::FrameGenOff && !NWFrameInterpolator::Suspended()) ||
           NWFrameUpscaler::Requested();
}

void MetalPresent::NoteUndrawnFrame(u64 dropped_draws) {
    ++impl->stats_undrawn;
    impl->dropped_draws = dropped_draws;
}

bool MetalPresent::Impl::Enlarge(id<MTLCommandBuffer> cb, id<MTLTexture> picture, MTLSize size,
                                 id<MTLTexture> target) {
    const MTLOrigin origin = MTLOriginMake(0, 0, 0);
    upscaler.SetLayerRegion(0, 0, 1, 1);
    if (Options::Direct() && upscaler.UpscaleInto(cb, picture, origin, size, target)) {
        return true;
    }
    id<MTLTexture> large = upscaler.Upscale(cb, picture, origin, size, u32(target.width), u32(target.height));
    if (!large || large.pixelFormat != target.pixelFormat) {
        return false;
    }
    NWFrameInterpolator::Copy(cb, large, target, origin);
    return true;
}

void MetalPresent::Impl::Release(VkFence done) {
    static constexpr VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkSemaphore finished = *from_metal;
    const VkTimelineSemaphoreSubmitInfo values{
        .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
        .pNext = nullptr,
        .waitSemaphoreValueCount = 1,
        .pWaitSemaphoreValues = &from_metal_value,
        .signalSemaphoreValueCount = 0,
        .pSignalSemaphoreValues = nullptr,
    };
    const VkSubmitInfo submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .pNext = &values,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &finished,
        .pWaitDstStageMask = &stage,
        .commandBufferCount = 0,
        .pCommandBuffers = nullptr,
        .signalSemaphoreCount = 0,
        .pSignalSemaphores = nullptr,
    };
    {
        std::scoped_lock lock{scheduler.submit_mutex};
        vk::Check(device.GetGraphicsQueue().Submit(submit, done));
    }
}

double MetalPresent::Impl::OutputPeriod(int chosen, double now) {
    const double gap = last_arrival > 0 ? now - last_arrival : 0;
    last_arrival = now;
    if (chosen != mode) {
        mode = chosen;
        interval = 0;
    }
    if (gap > 0 && gap <= 0.125) {
        interval = interval > 0 ? interval + (gap - interval) * 0.1 : gap;
    }
    if (chosen == Options::FrameGenTo30) {
        return 1.0 / 30.0;
    }
    if (chosen == Options::FrameGenSaver && interval > 1.0 / 22.0) {
        return 1.0 / 30.0;
    }
    return 1.0 / 60.0;
}

bool MetalPresent::PresentDirect(VkImage image, u32 width, u32 height, VkSemaphore ready, VkFence done,
                                 void* layer_, u32 drawable_width, u32 drawable_height) {
    Impl& s = *impl;
    if (!Options::Direct() || s.direct_failed || !layer_ || Options::FrameGenMode() != Options::FrameGenOff || !s.Prepare()) {
        return false;
    }
    @autoreleasepool {
        id<MTLTexture> frame = s.TextureOf(image);
        CAMetalLayer* layer = (__bridge CAMetalLayer*)layer_;
        const bool enlarge = drawable_width > width && drawable_height > height;
        if (!frame || frame.pixelFormat != layer.pixelFormat) {
            return false;
        }
        const bool kernels = NWFrameUpscaler::Requested() && s.upscaler.Ready(s.mtl_device);
        s.upscaler_ready.store(kernels, std::memory_order_relaxed);
        if (enlarge) {
            if (!kernels) {
                return false;
            }
        } else if (drawable_width != width || drawable_height != height) {
            return false;
        }
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        id<MTLTexture> target = drawable.texture;
        if (!target || target.width != drawable_width || target.height != drawable_height) {
            return false;
        }
        s.ResetCadence();
        Options::SetInBetweenReady(false);
        ++s.stats_drawn;
        ++s.stats_presented;
        s.Report(CACurrentMediaTime());

        s.SignalToMetal(ready);
        id<MTLCommandBuffer> cb = [s.queue commandBuffer];
        cb.label = @"presentation";
        [cb encodeWaitForEvent:s.to_metal_event value:s.to_metal_value];
        if (!enlarge) {
            NWFrameInterpolator::Copy(cb, frame, target, MTLOriginMake(0, 0, 0));
        } else if (s.Enlarge(cb, frame, MTLSizeMake(width, height, 1), target)) {
            ++s.stats_upscaled;
        } else {
            s.direct_failed = true;
        }
        [cb encodeSignalEvent:s.from_metal_event value:++s.from_metal_value];
        if (!s.direct_failed) {
            [cb presentDrawable:drawable];
        }
        s.Watch(cb);
        [cb commit];
        s.Release(done);
        const u64 sizes = u64{width} << 48 | u64{height} << 32 | u64{drawable_width} << 16 | drawable_height;
        if (s.direct_logged != sizes) {
            s.direct_logged = sizes;
            LOG_INFO(Render_Vulkan, "presentation: {}x{} straight to {}x{}, layer {}", width, height,
                     drawable_width, drawable_height, layer.opaque ? "opaque" : "not opaque");
        }
        NWFrameInterpolator::NoteShown(1, 0);
        return true;
    }
}

bool MetalPresent::PresentPaced(VkImage image, u32 width, u32 height, VkSemaphore ready, VkFence done,
                                void* layer, u32 drawable_width, u32 drawable_height) {
    Impl& s = *impl;
    const int mode = Options::FrameGenMode();
    s.handed_over = false;
    if (mode == Options::FrameGenOff || NWFrameInterpolator::Suspended()) {
        s.ResetCadence();
        return false;
    }
    if (!s.Prepare() || !s.interpolator_ready || !layer) {
        return false;
    }
    @autoreleasepool {
        id<MTLTexture> frame = s.TextureOf(image);
        if (!frame) {
            return false;
        }
        const double now = CACurrentMediaTime();
        s.active = s.handed_over = true;
        const bool taken = s.paced.Take(now, s.OutputPeriod(mode, now), (__bridge CAMetalLayer*)layer,
                                        s.interpolator, mode == Options::FrameGenSaver);
        if (s.paced.Level() != s.paced_level) {
            s.paced_level = s.paced.Level();
            LOG_INFO(Render_Vulkan, "NWPaced level changed to {}", s.paced_level);
        }
        if (!taken) {
            return false;
        }
        Options::SetInBetweenReady(true);
        ++s.stats_drawn;
        s.Report(now);

        s.SignalToMetal(ready);
        id<MTLCommandBuffer> cb = [s.queue commandBuffer];
        cb.label = @"paced images";
        [cb encodeWaitForEvent:s.to_metal_event value:s.to_metal_value];
        const MTLSize size = MTLSizeMake(width, height, 1);
        const bool upscaler_ready = NWFrameUpscaler::Requested() && s.upscaler.Ready(s.mtl_device);
        s.upscaler_ready.store(upscaler_ready, std::memory_order_relaxed);
        const bool upscale = upscaler_ready && drawable_width > width && drawable_height > height;
        s.interpolator.SetLayerRegion(0, 0, 1, 1);
        s.paced.Keep(cb, s.interpolator, frame, size);
        [cb encodeSignalEvent:s.from_metal_event value:++s.from_metal_value];
        s.Watch(cb);
        [cb commit];
        Impl* self = impl.get();
        s.paced.Produce(s.queue, s.interpolator, ^bool(id<MTLCommandBuffer> images, id<MTLTexture> picture,
                                                       id<MTLTexture> target) {
            if (upscale && self->Enlarge(images, picture, size, target)) {
                ++self->stats_upscaled;
                return true;
            }
            if (picture.width != target.width || picture.height != target.height ||
                picture.pixelFormat != target.pixelFormat) {
                return false;
            }
            NWFrameInterpolator::Copy(images, picture, target, MTLOriginMake(0, 0, 0));
            return true;
        });

        s.Release(done);
        NWFrameInterpolator::NoteShown(1, 0);
        if (now - s.paced_logged > 10.0) {
            const auto p = s.paced.TakeStatistics();
            if (s.paced_logged > 0) {
                LOG_INFO(Render_Vulkan,
                         "NWPaced mode={} frames={} images={} distinct={} made={} repeats={} late={} waited={} "
                         "delay_ms={:.1f} lead_ms={:.1f} transit_ms={:.1f} spacing_ms p50={:.1f} p95={:.1f} max={:.1f} gpu_ms_per_s={:.1f} "
                         "ready_ms_p95={:.1f} system={} steps={} level={}",
                         mode, p.frames, p.images, p.distinct, p.made, p.repeats, p.late, p.waited, p.delay,
                         p.lead, p.transit,
                         p.spacing_p50, p.spacing_p95, p.spacing_max, p.gpu_per_second, p.ready_p95,
                         int(p.system), p.steps, p.level);
            }
            s.paced_logged = now;
        }
        return true;
    }
}

std::optional<MetalPresent::Output> MetalPresent::Process(VkImage image, u32 width, u32 height,
                                                          VkFormat format, VkSemaphore ready,
                                                          void* layer, u32 drawable_width,
                                                          u32 drawable_height) {
    Impl& s = *impl;
    const double now = CACurrentMediaTime();
    ++s.stats_drawn;
    ++s.stats_presented;
    s.Report(now);

    const bool interpolation_wanted =
        Options::FrameGenMode() != Options::FrameGenOff && !NWFrameInterpolator::Suspended();
    const bool upscale_wanted = NWFrameUpscaler::Requested();
    if (!interpolation_wanted) {
        s.ResetCadence();
    }
    if ((!interpolation_wanted && !upscale_wanted) || !s.Prepare()) {
        Options::SetInBetweenReady(false);
        return std::nullopt;
    }

    @autoreleasepool {
        id<MTLTexture> frame = s.TextureOf(image);
        if (!frame) {
            Options::SetInBetweenReady(false);
            return std::nullopt;
        }
        const bool interpolating = interpolation_wanted && s.interpolator_ready && layer &&
                                   std::exchange(s.handed_over, false);
        Options::SetInBetweenReady(interpolating && s.paced.Affordable());

        const bool upscaler_ready = upscale_wanted && s.upscaler.Ready(s.mtl_device);
        s.upscaler_ready.store(upscaler_ready, std::memory_order_relaxed);
        bool upscale = upscaler_ready && drawable_width > width && drawable_height > height;
        const u32 out_width = upscale ? drawable_width : width;
        const u32 out_height = upscale ? drawable_height : height;
        std::string upscale_note;
        if (upscale_wanted) {
            upscale_note = !upscaler_ready ? std::string{"requested, its kernels are not ready"}
                           : !upscale ? std::format("frame {}x{} is not smaller than the screen {}x{}, "
                                                    "shown as it is",
                                                    width, height, drawable_width, drawable_height)
                                      : std::format("{} {}x{} -> {}x{}", s.upscaler.Path(), width,
                                                    height, out_width, out_height);
        }
        if (upscale_note != s.upscale_note) {
            s.upscale_note = upscale_note;
            LOG_INFO(Render_Vulkan, "upscale: {}", upscale_note.empty() ? "off" : upscale_note);
        }

        s.SignalToMetal(ready);
        id<MTLCommandBuffer> cb = [s.queue commandBuffer];
        cb.label = @"presentation post-processing";
        [cb encodeWaitForEvent:s.to_metal_event value:s.to_metal_value];

        const MTLSize size = MTLSizeMake(width, height, 1);
        if (interpolating) {
            s.interpolator.SetLayerRegion(0, 0, 1, 1);
            s.paced.Keep(cb, s.interpolator, frame, size);
        }
        if (upscale && !s.EnsureOut(out_width, out_height, format)) {
            upscale = false;
        }
        if (upscale) {
            upscale = s.Enlarge(cb, frame, size, s.out_texture);
            s.stats_upscaled += upscale;
        }
        [cb encodeSignalEvent:s.from_metal_event value:++s.from_metal_value];
        s.Watch(cb);
        [cb commit];
        if (interpolating) {
            NWFrameInterpolator::NoteShown(1, 0);
        }
        return Output{
            .image = upscale ? *s.out : image,
            .width = upscale ? out_width : width,
            .height = upscale ? out_height : height,
            .wait = *s.from_metal,
            .wait_value = s.from_metal_value,
        };
    }
}

}
