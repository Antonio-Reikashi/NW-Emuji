// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#if defined(NW_NATIVE_METAL_CHECK)
#include "Compare.h"
#endif
#import <QuartzCore/QuartzCore.h>
#define VK_USE_PLATFORM_METAL_EXT
#include <vulkan/vulkan.h>
#include "NativeInterpolation.h"
#include "MetalFrameHost.h"
#include "NWFrameInterpolator.h"
#include "NWFrameTimeline.h"
#include "NWFrameUpscaler.h"
#include "../OfficialHost/NWOfficialGraphics.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>

namespace nwvita {
namespace {
struct Interpolation {
    PFN_vkExportMetalObjectsEXT export_objects = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue vk_queue = VK_NULL_HANDLE;
    id<MTLCommandQueue> queue = nil;
    NWFrameInterpolator core;
    NWDeferredPresent deferred;
    std::shared_ptr<NWPresentChain> chain = std::make_shared<NWPresentChain>();
    struct Planned {
        double at = 0, gap = 0, first = 0;
    } planned;
    CAMetalLayer *layer = nil;
    bool unavailable = false, active = false, engaged = false, even = true;
    double base = 1.0 / 60.0, period = 1.0 / 60.0, cadence = 0;
    int cadence_votes = 0;
    double last_arrival = 0, interval = 0, engaged_at = 0, slots = 0;
    unsigned switches = 0;
    double stats_start = 0;
    unsigned stats_frames = 0, stats_generated = 0, stats_shown = 0;
    std::atomic<unsigned> gpu_count{0};
    std::atomic<double> gpu_sum{0}, gpu_max{0};
};
Interpolation &interpolation() {
    static Interpolation *instance = new Interpolation;
    return *instance;
}

bool prepare(Interpolation &s, const InterpolationFrame &frame) {
    if (s.queue && s.device == frame.device && s.vk_queue == frame.queue) return true;
    if (s.unavailable && s.device == frame.device) return false;
    s.device = frame.device;
    s.vk_queue = frame.queue;
    s.queue = nil;
    s.unavailable = true;
    s.export_objects = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(vkGetDeviceProcAddr(frame.device, "vkExportMetalObjectsEXT"));
    if (!s.export_objects) return false;
    VkExportMetalCommandQueueInfoEXT queue{VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT};
    queue.queue = frame.queue;
    VkExportMetalObjectsInfoEXT info{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
    info.pNext = &queue;
    s.export_objects(frame.device, &info);
    if (!queue.mtlCommandQueue || !s.core.Prepare(queue.mtlCommandQueue.device)) return false;
    s.queue = queue.mtlCommandQueue;
    s.core.Reset();
    s.unavailable = false;
    return true;
}

id<MTLTexture> texture_of(Interpolation &s, VkImage image) {
    VkExportMetalTextureInfoEXT texture{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};
    texture.image = image;
    texture.plane = VK_IMAGE_ASPECT_PLANE_0_BIT;
    VkExportMetalObjectsInfoEXT info{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
    info.pNext = &texture;
    s.export_objects(s.device, &info);
    return texture.mtlTexture;
}

void watch(Interpolation &s, id<MTLCommandBuffer> cb) {
    Interpolation *target = &s;
    [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
        const double ms = (done.GPUEndTime - done.GPUStartTime) * 1000.0;
        if (ms <= 0) return;
        target->gpu_count.fetch_add(1);
        double sum = target->gpu_sum.load();
        while (!target->gpu_sum.compare_exchange_weak(sum, sum + ms)) {}
        double most = target->gpu_max.load();
        while (ms > most && !target->gpu_max.compare_exchange_weak(most, ms)) {}
    }];
}

void report(Interpolation &s, double now) {
    if (!s.stats_start) s.stats_start = now;
    const double span = now - s.stats_start;
    if (span < 2) return;
    const unsigned count = s.gpu_count.exchange(0);
    const double sum = s.gpu_sum.exchange(0), most = s.gpu_max.exchange(0);
    int real_frames = 0;
    double real_wait_max = 0;
    const double real_wait = s.deferred.TakeWaitMs(&real_frames, &real_wait_max);
    NSLog(@"NWVitaFrameInterp: %.1fs game %.1f fps, shown %.1f fps, generated %.1f/s, interval %.1f ms, %s, %u switches, gpu per game frame %.3f ms avg %.3f ms max (%u), %d real frames presented later (drawable wait %.2f ms avg %.2f ms max)",
          span, s.stats_frames / span, s.stats_shown / span, s.stats_generated / span, s.interval * 1000, s.engaged ? "on" : "idle",
          s.switches, count ? sum / count : 0.0, most, count, real_frames, real_frames ? real_wait / real_frames : 0.0, real_wait_max);
    s.switches = 0;
    s.stats_start = now;
    s.stats_frames = s.stats_generated = s.stats_shown = 0;
}
}

#if defined(NW_NATIVE_METAL_CHECK)

namespace {
NWFrameUpscaler &upscaler() {
    static NWFrameUpscaler *instance = new NWFrameUpscaler;
    return *instance;
}
}

bool enlarges_screen() noexcept { return NWFrameUpscaler::Requested(); }

bool submit_native_screen(VkDevice device, VkQueue queue, VkImageView view, VkImage target,
                          VkCommandBuffer producer, VkSemaphore acquired, unsigned filter,
                          uint32_t width, uint32_t height, bool stretch) {
    @autoreleasepool {
        auto session = [NSUserDefaults.standardUserDefaults volatileDomainForName:@"NWMetalSession"];
        const bool metal = [session[@"source"] isEqualToString:@"vita"] && [session[@"api"] intValue] != 0;
        const bool enlarge = NWFrameUpscaler::Requested();
        if (!metal && !enlarge) return false;
        auto getObjects = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(
            vkGetDeviceProcAddr(device, "vkExportMetalObjectsEXT"));
        if (!getObjects) return false;
        VkExportMetalTextureInfoEXT src{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};
        src.imageView=view;
        src.plane=VK_IMAGE_ASPECT_PLANE_0_BIT;
        VkExportMetalTextureInfoEXT dst{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};
        dst.image=target;
        dst.plane=VK_IMAGE_ASPECT_PLANE_0_BIT;
        dst.pNext=&src;
        VkExportMetalCommandQueueInfoEXT q{VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT};
        q.queue=queue;
        q.pNext=&dst;
        VkExportMetalObjectsInfoEXT objects{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
        objects.pNext=&q;
        getObjects(device,&objects);
        auto input=src.mtlTexture;
        auto output=dst.mtlTexture;
        if(!input || !output || !q.mtlCommandQueue || input.width!=width || input.height!=height)
            return false;
        if(!stretch && std::abs(double(output.width)/output.height-960.0/544.0)>0.002)
            return false;
        auto pass = filter == 2 ? NWMetal::Pass::VitaBicubic :
                    filter == 3 ? NWMetal::Pass::VitaFXAA : NWMetal::Pass::Vita;
        NWMetal::Submission draw;
        if (enlarge && upscaler().Ready(q.mtlCommandQueue.device)) {
            id<MTLCommandBuffer> cb = [q.mtlCommandQueue commandBuffer];
            cb.label = @"Emuji-Upscale";
            upscaler().SetLayerRegion(0, 0, 1, 1);
            if (upscaler().UpscaleInto(cb, input, MTLOriginMake(0, 0, 0), MTLSizeMake(width, height, 1), output))
                draw = NWMetal::Submission(^{ [cb commit]; });
        }
        if (!draw && metal && filter < 4)
            draw = NWMetal::preparePresentation(q.mtlCommandQueue, input, output, pass, filter == 1);
        if (!draw) return false;
        VkImageMemoryBarrier open{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        open.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        open.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        open.srcQueueFamilyIndex=open.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        open.dstAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
        open.image=target;
        open.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(producer,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0,0,nullptr,0,nullptr,1,&open);
        auto status=vkEndCommandBuffer(producer);
        if(status!=VK_SUCCESS) throw std::runtime_error("Vita Metal producer could not finish");
        const VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount=1;
        submit.pWaitSemaphores=&acquired;
        submit.pWaitDstStageMask=&stage;
        submit.commandBufferCount=1;
        submit.pCommandBuffers=&producer;
        if(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE)!=VK_SUCCESS)
            throw std::runtime_error("Vita Metal producer submission failed");
        draw.commit();
        return true;
    }
}
#endif
bool wanted_now() noexcept {
    return graphics::frame_interpolation.load(std::memory_order_relaxed) != 0
        && !graphics::thermal_limit.load(std::memory_order_relaxed)
        && !graphics::progress.active.load(std::memory_order_relaxed)
        && !NWFrameInterpolator::Suspended();
}

bool fast_panel() noexcept {
    static const bool fast = [NSUserDefaults.standardUserDefaults integerForKey:@"nw.display.maximumRate"] >= 120;
    return fast;
}

double even_hold(double base, double interval) noexcept {
    if (base > 1.0 / 45.0) return base;
    const double slots = interval / base;
    if (slots > 3.5 && slots < 4.5) return 2.0 * base;
    if (slots > 2.6 && slots <= 3.5) return fast_panel() ? 1.5 * base : 0;
    return base;
}

double advance(Interpolation &s, double arrival) {
    const double base = graphics::frame_interpolation.load(std::memory_order_relaxed) == 2 ? 1.0 / 30.0 : 1.0 / 60.0;
    if (base != s.base) {
        s.base = s.period = base;
        s.interval = s.cadence = 0;
        s.cadence_votes = 0;
        s.engaged = false;
    }
    const double gap = s.last_arrival > 0 ? arrival - s.last_arrival : 0;
    if (gap > 0 && gap < 0.25) {
        s.cadence = s.cadence > 0 ? s.cadence + (gap - s.cadence) * 0.1 : gap;
        const double hold = even_hold(base, s.cadence);
        s.even = hold > 0;
        if (hold > 0 && std::abs(hold - s.period) > 1e-4) {
            if (++s.cadence_votes >= 12) {
                s.period = hold;
                s.cadence_votes = 0;
            }
        } else {
            s.cadence_votes = 0;
        }
    }
    s.last_arrival = arrival;
    if (gap > 0.25) {
        s.interval = 0;
        s.engaged = false;
    } else if (gap > 0) {
        s.interval = s.interval > 0 ? s.interval + (gap - s.interval) * 0.25 : gap;
    }
    const double ratio = s.interval / s.period;
    const bool was_engaged = s.engaged;
    if (!s.engaged && ratio > 1.6 && s.even) s.engaged = true;
    else if (s.engaged && (!s.even || ratio < 1.15 || (ratio < 1.3 && arrival - s.engaged_at > 1.0))) s.engaged = false;
    if (s.engaged != was_engaged) {
        s.engaged_at = arrival;
        ++s.switches;
    }
    s.slots = s.engaged ? std::min(s.slots + gap / s.period - 1.0, 1.5) : 0.0;
    return gap;
}

uint64_t plan_in_between(bool &engaged) noexcept {
    auto &s = interpolation();
    s.planned = {};
    engaged = false;
    if (!wanted_now() || !s.active || !s.queue) {
        s.chain->Reset();
        return 0;
    }
    const double arrival = CACurrentMediaTime();
    const double gap = advance(s, arrival);
    s.planned.at = arrival;
    s.planned.gap = gap;
    if (!s.engaged) {
        s.chain->Reset();
        return 0;
    }
    engaged = true;
    const bool generate = s.slots >= 0.95 && gap / s.period >= 1.3 && gap <= 0.25 && s.core.Latest();
    const long slots = std::lround(s.interval / s.period);
    const auto plan = s.chain->Next(arrival, int(std::clamp(slots, generate ? 2L : 1L, 4L)), s.period);
    if (!(plan.first > 0)) return 0;
    s.planned.first = plan.first;
    const double at = s.chain->Target(plan.first);
    return at > 0 ? uint64_t(at * 1e9) : 0;
}

bool interpolate_frame(const InterpolationFrame &frame) noexcept {
    auto &s = interpolation();
    const bool wanted = wanted_now();
    s.deferred.Flush();
    if (!wanted || !frame.device || !frame.queue || !frame.image) {
        if (s.active) {
            s.core.Reset();
            s.chain->Reset();
            s.active = s.engaged = false;
            s.interval = s.last_arrival = s.slots = 0;
        }
        s.planned = {};
        return false;
    }
    @autoreleasepool {
        if (!prepare(s, frame)) return false;
        s.core.SetLayerRegion(0, 0, 1, 1);
        id<MTLTexture> image = texture_of(s, frame.image);
        if (!image) return false;
        s.active = true;
        const double arrival = CACurrentMediaTime();
        const bool planned = s.planned.at > 0 && arrival - s.planned.at < 0.05;
        const double gap = planned ? s.planned.gap : advance(s, arrival);
        if (!planned) s.planned = {};
        s.layer = frame.host ? (__bridge CAMetalLayer *)static_cast<const MetalFrameHost *>(frame.host)->metal_layer() : nil;

        id<MTLCommandBuffer> cb = [s.queue commandBuffer];
        cb.label = @"in-between frames";
#if defined(NW_NATIVE_METAL_CHECK)
        NWMetal::inspect(cb, image, MTLRegionMake2D(0, 0, image.width, image.height), NWMetal::Pass::Vita);
#endif
        s.core.Push(cb, image, MTLOriginMake(0, 0, 0), MTLSizeMake(image.width, image.height, 1));
        id<MTLTexture> real = s.layer ? s.deferred.Target(s.queue.device, s.layer) : nil;
        const bool fits = real && real.width == image.width && real.height == image.height && real.pixelFormat == image.pixelFormat;
        bool generate = s.engaged && s.slots >= 0.95 && gap / s.period >= 1.3 && gap <= 0.25 && s.core.HasPair() && fits;
        if (generate) {
            s.slots -= 1.0;
            const float phase = std::clamp(float(1.0 - s.period / gap), 0.3f, 0.7f);
            bool modern = false;
#if defined(NW_NATIVE_METAL_CHECK)
            auto settings = [NSUserDefaults.standardUserDefaults volatileDomainForName:@"NWMetalSession"];
            if ([settings[@"api"] intValue] == 4 && [settings[@"source"] isEqualToString:@"vita"])
                modern = s.core.Interpolate4(cb, phase);
#endif
            if (!modern) {
                s.core.Estimate(cb);
                s.core.Synthesize(cb, phase);
            }
#if defined(NW_NATIVE_METAL_CHECK)
            if (!NWMetal::present(cb, image, real, NWMetal::Pass::Vita))
#endif
                NWFrameInterpolator::Copy(cb, image, real, MTLOriginMake(0, 0, 0));
        }
        watch(s, cb);
        [cb commit];
        ++s.stats_frames;
        ++s.stats_shown;
        NWFrameInterpolator::NoteShown(1, 0);
        report(s, arrival);
        return generate;
    }
}

bool copy_in_between(VkDevice device, VkImage image) noexcept {
    auto &s = interpolation();
    if (!s.queue || device != s.device || !image) return false;
    @autoreleasepool {
        id<MTLTexture> target = texture_of(s, image);
        id<MTLTexture> output = s.core.Output();
        const auto fits = [&](id<MTLTexture> t) {
            return t && target && t.width == target.width && t.height == target.height && t.pixelFormat == target.pixelFormat;
        };
        const bool made = fits(output);
        if (!made) output = s.core.Latest();
        if (!fits(output)) return false;
        id<MTLCommandBuffer> cb = [s.queue commandBuffer];
        cb.label = @"in-between frame";
#if defined(NW_NATIVE_METAL_CHECK)
        if (!NWMetal::present(cb, output, target, NWMetal::Pass::Vita))
#endif
            NWFrameInterpolator::Copy(cb, output, target, MTLOriginMake(0, 0, 0));
        [cb commit];
        s.deferred.SetCountDisplayed(false);
        if (s.planned.first > 0) {
            const double display = s.planned.first + s.period, at = s.chain->Target(display);
            s.deferred.ScheduleAt(s.queue, s.layer, std::max(0.0, at - CACurrentMediaTime() - 0.5 * s.period), at, s.chain, display);
        } else {
            s.deferred.Schedule(s.queue, s.layer, s.period * 0.6, s.period * 0.9);
        }
        s.planned = {};
        s.stats_generated += made;
        ++s.stats_shown;
        NWFrameInterpolator::NoteShown(0, made ? 1 : 0);
        return true;
    }
}
}
