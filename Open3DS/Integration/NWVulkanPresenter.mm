// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>
#if defined(NW_NATIVE_METAL_CHECK)
#if !__has_feature(objc_arc)
#error "NWVulkanPresenter requires ARC for NWMetal::Submission"
#endif
#include "Compare.h"
#endif
#define VK_USE_PLATFORM_METAL_EXT
#define VK_ENABLE_BETA_EXTENSIONS
#include <vulkan/vulkan.h>
#include <libretro_vulkan.h>
#include "NWVulkanPresenter.h"
#include "NWFrameInterpolator.h"
#include "NWFrameUpscaler.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

std::vector<uint32_t> NWCompileComputeGLSL(const char *source);
namespace {
std::atomic<unsigned> outputFilter{0},outputFlags{0};
constexpr const char *outputShader=R"(#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(set=0,binding=0) uniform sampler2D src;
layout(set=0,binding=1,rgba8) uniform writeonly image2D dst;
layout(push_constant) uniform Params{vec2 srcSize;vec2 dstSize;int mode;int colour;int pad0;int pad1;} p;
vec3 fetch(ivec2 c){c=clamp(c,ivec2(0),ivec2(p.srcSize)-1);return texelFetch(src,c,0).rgb;}
vec3 bilinear(vec2 t){t-=0.5;vec2 f=fract(t);ivec2 i=ivec2(floor(t));
    return mix(mix(fetch(i),fetch(i+ivec2(1,0)),f.x),mix(fetch(i+ivec2(0,1)),fetch(i+ivec2(1,1)),f.x),f.y);}
void main(){
    ivec2 o=ivec2(gl_GlobalInvocationID.xy);
    if(o.x>=int(p.dstSize.x)||o.y>=int(p.dstSize.y))return;
    vec2 scale=p.dstSize/p.srcSize;vec2 t=(vec2(o)+0.5)/scale;vec3 c;
    if(p.mode==1)c=fetch(ivec2(floor(t)));
    else if(p.mode>=2){vec2 region=max(0.5-0.5/scale,vec2(0.0));vec2 d=fract(t)-0.5;c=bilinear(floor(t)+(d-clamp(d,-region,region))*scale+0.5);}
    else c=bilinear(t);
    if(p.mode==3){vec2 s=fract(t);vec2 e=min(s,1.0-s)*scale;c*=mix(0.70,1.0,smoothstep(0.0,1.25,min(e.x,e.y)));}
    if(p.colour==1){vec3 l=pow(c,vec3(2.2));
        l=mat3(0.86,0.06,0.03, 0.12,0.86,0.10, 0.02,0.08,0.87)*l;
        c=pow(clamp(l*0.96,0.0,1.0),vec3(1.0/2.2));}
    imageStore(dst,o,vec4(c,1.0));
})";
bool displayTimingEnabled=false;
bool metalObjectsEnabled=false;
struct FrameInfo {bool newFrame=false;NWVKScreen screens[2]{};bool unchanged=false;} frameInfo;
struct Shown {bool valid=false;unsigned width=0,height=0,mode=0,flags=0;double at=0;} shown;
double presentTargetSeconds=0;
struct Pacing {
    uint64_t lastPresentNs=0,lastGlassNs=0,presentID=0,presents=0;
    uint32_t presentBuckets[5]{},glassBuckets[5]{},glassSamples=0,glassMissed=0;
    double presentMax=0,glassMax=0,acquireMax=0,submitMax=0;
    PFN_vkGetPastPresentationTimingGOOGLE pastTiming=nullptr;
    static unsigned bucket(double ms){return ms<12 ? 0:ms<20 ? 1:ms<30 ? 2:ms<50 ? 3:4;}
    static uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
    void present(){
        const uint64_t t=now();++presents;
        if(lastPresentNs){const double ms=(t-lastPresentNs)/1e6;++presentBuckets[bucket(ms)];presentMax=std::max(presentMax,ms);}
        lastPresentNs=t;
    }
    void glass(VkDevice device,VkSwapchainKHR swapchain){
        if(!pastTiming)return;
        uint32_t count=0;if(pastTiming(device,swapchain,&count,nullptr)!=VK_SUCCESS || !count)return;
        VkPastPresentationTimingGOOGLE records[16];count=std::min<uint32_t>(count,16);
        if(pastTiming(device,swapchain,&count,records)!=VK_SUCCESS && count==0)return;
        for(uint32_t i=0;i<count;++i){
            const uint64_t at=records[i].actualPresentTime;
            if(!at){++glassMissed;continue;}
            if(lastGlassNs && at>lastGlassNs){const double ms=(at-lastGlassNs)/1e6;++glassBuckets[bucket(ms)];glassMax=std::max(glassMax,ms);++glassSamples;}
            lastGlassNs=at;
        }
    }
    void read(NW3DSPacingStats *s,bool reset){
        s->presents=presents;std::copy(presentBuckets,presentBuckets+5,s->presentBuckets);s->presentMaxMs=presentMax;
        s->glassSamples=glassSamples;s->glassMissed=glassMissed;std::copy(glassBuckets,glassBuckets+5,s->glassBuckets);s->glassMaxMs=glassMax;
        s->acquireMaxMs=acquireMax;s->submitMaxMs=submitMax;
        if(reset){presents=0;std::fill_n(presentBuckets,5,0u);std::fill_n(glassBuckets,5,0u);glassSamples=glassMissed=0;presentMax=glassMax=acquireMax=submitMax=0;}
    }
    void clear(){*this=Pacing{};}
} pacing;
struct PhaseTimer {
    double *target=nullptr;
    std::chrono::steady_clock::time_point begin{};
    PhaseTimer(bool enabled,double &value):target(enabled ? &value:nullptr){
        if(target)begin=std::chrono::steady_clock::now();
    }
    ~PhaseTimer(){if(target)*target+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();}
};
void checked(VkResult result,const char *operation){
    if(result!=VK_SUCCESS)throw std::runtime_error(std::string(operation)+" failed: "+std::to_string(result));
}
VkResult createDeviceWithFeatures(VkPhysicalDevice gpu,const VkDeviceCreateInfo *requested,const VkAllocationCallbacks *allocator,VkDevice *device){
    uint32_t count=0;vkEnumerateDeviceExtensionProperties(gpu,nullptr,&count,nullptr);
    std::vector<VkExtensionProperties> available(count);vkEnumerateDeviceExtensionProperties(gpu,nullptr,&count,available.data());
    std::vector<const char*> extensions(requested->ppEnabledExtensionNames,requested->ppEnabledExtensionNames+requested->enabledExtensionCount);
    auto add=[&](const char *name){
        if(!std::any_of(available.begin(),available.end(),[&](auto &e){return std::strcmp(e.extensionName,name)==0;}))return false;
        if(!std::any_of(extensions.begin(),extensions.end(),[&](auto *e){return std::strcmp(e,name)==0;}))extensions.push_back(name);
        return true;
    };
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDevicePortabilitySubsetFeaturesKHR portability{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR};
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT dynamic{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT};
    VkPhysicalDeviceCustomBorderColorFeaturesEXT border{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
    VkPhysicalDeviceRobustness2FeaturesEXT robustness{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT interlock{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    VkPhysicalDevicePipelineCreationCacheControlFeaturesEXT cache{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES_EXT};
    features.pNext=&v12;v12.pNext=&portability;portability.pNext=&dynamic;dynamic.pNext=&border;border.pNext=&robustness;robustness.pNext=&interlock;interlock.pNext=&cache;
    vkGetPhysicalDeviceFeatures2(gpu,&features);
    void **tail=&features.pNext;*tail=&v12;tail=&v12.pNext;
    auto chain=[&](auto &feature,const char *extension){if(add(extension)){*tail=&feature;tail=&feature.pNext;}};
    chain(portability,VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
    chain(dynamic,VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);
    chain(border,VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
    chain(robustness,VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
    chain(interlock,VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME);
    chain(cache,VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME);
    *tail=nullptr;
    for(const char *name:{VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME,VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME,VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME})add(name);
    displayTimingEnabled=add(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);
    metalObjectsEnabled=add(VK_EXT_METAL_OBJECTS_EXTENSION_NAME);
    auto info=*requested;info.pNext=&features;info.pEnabledFeatures=nullptr;info.enabledExtensionCount=uint32_t(extensions.size());info.ppEnabledExtensionNames=extensions.data();
    return vkCreateDevice(gpu,&info,allocator,device);
}
PFN_vkVoidFunction negotiationProc(VkInstance instance,const char *name){
    if(std::strcmp(name,"vkCreateDevice")==0)return reinterpret_cast<PFN_vkVoidFunction>(createDeviceWithFeatures);
    return vkGetInstanceProcAddr(instance,name);
}
struct Frame {
    VkCommandBuffer command{};
#if defined(NW_NATIVE_METAL_CHECK)
    VkCommandBuffer acquireNative{};
#endif
    VkFence fence{};
    VkSemaphore acquired{};
};
struct Presenter {
    CAMetalLayer *layer=nil;
    VkInstance instance{};VkSurfaceKHR surface{};retro_vulkan_context context{};
    retro_hw_render_callback callbacks{};
    const retro_hw_render_context_negotiation_interface_vulkan *negotiation=nullptr;
    retro_hw_render_interface_vulkan interface{};
    VkSwapchainKHR swapchain{};VkFormat format{};VkExtent2D extent{};
    std::vector<VkImage> swapImages;
    std::vector<VkSemaphore> presentFinished;
    VkCommandPool pool{};std::array<Frame,2> frames{};
    unsigned index=0;uint64_t presented=0;
    uint64_t swapchainGeneration=0;
    bool timingEnabled=false;
    uint64_t timingSerial=0;
    NW3DSGPUTimings timings{};
    unsigned desiredWidth=0,desiredHeight=0;
    bool resized=false,reset=false;
    retro_vulkan_image image{};
    bool hasImage=false,forgotten=false;
    std::vector<VkSemaphore> waits;
    VkSemaphore releaseSignal{};
    std::vector<VkCommandBuffer> pendingCommands;
    std::mutex queueMutex;
    std::string error;
    int lastFilterTarget=-1;
#ifdef NW_3DS_TEST_HOOKS
    bool testForceCompute=false;
    bool copyFilterOutput(std::vector<uint32_t> &pixels,unsigned &w,unsigned &h){
        if(lastFilterTarget<0)return false;auto &t=filter.targets[lastFilterTarget];if(!t.image)return false;
        wait();w=t.width;h=t.height;pixels.resize(size_t(w)*h);
        VkBuffer buffer{};VkDeviceMemory memory{};VkCommandBuffer command{};VkFence fence{};
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=VkDeviceSize(w)*h*4;info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;vkCreateBuffer(context.device,&info,nullptr,&buffer);
        VkMemoryRequirements req{};vkGetBufferMemoryRequirements(context.device,buffer,&req);
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};a.allocationSize=req.size;a.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        vkAllocateMemory(context.device,&a,nullptr,&memory);vkBindBufferMemory(context.device,buffer,memory,0);
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=pool;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ca.commandBufferCount=1;vkAllocateCommandBuffers(context.device,&ca,&command);
        VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};vkBeginCommandBuffer(command,&b);
        auto br=barrier(t.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,VK_ACCESS_TRANSFER_READ_BIT);
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&br);
        VkBufferImageCopy r{};r.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};r.imageExtent={w,h,1};
        vkCmdCopyImageToBuffer(command,t.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&r);vkEndCommandBuffer(command);
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};vkCreateFence(context.device,&fi,nullptr,&fence);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&command;
        {std::scoped_lock lock(queueMutex);vkQueueSubmit(context.queue,1,&si,fence);}vkWaitForFences(context.device,1,&fence,VK_TRUE,UINT64_MAX);
        void *mapped=nullptr;vkMapMemory(context.device,memory,0,info.size,0,&mapped);std::memcpy(pixels.data(),mapped,size_t(info.size));vkUnmapMemory(context.device,memory);
        vkDestroyFence(context.device,fence,nullptr);vkFreeCommandBuffers(context.device,pool,1,&command);vkDestroyBuffer(context.device,buffer,nullptr);vkFreeMemory(context.device,memory,nullptr);
        return true;
    }
#endif
    struct FilterTarget{VkImage image{};VkDeviceMemory memory{};VkImageView view{};uint32_t width=0,height=0;};
    struct Filter{
        VkDescriptorSetLayout setLayout{};VkPipelineLayout layout{};VkPipeline pipeline{};VkDescriptorPool pool{};
        std::array<VkDescriptorSet,2> sets{};VkSampler sampler{};std::array<FilterTarget,2> targets{};bool failed=false;
    } filter;
    bool ensureFilter(){
        if(filter.pipeline)return true;
        if(filter.failed)return false;
        try{
            const auto spirv=NWCompileComputeGLSL(outputShader);
            if(spirv.empty())throw std::runtime_error("output filter shader did not compile");
            VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};moduleInfo.codeSize=spirv.size()*4;moduleInfo.pCode=spirv.data();
            VkShaderModule module{};checked(vkCreateShaderModule(context.device,&moduleInfo,nullptr,&module),"output filter module");
            std::array<VkDescriptorSetLayoutBinding,2> bindings{};
            bindings[0]={0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
            bindings[1]={1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
            VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};setInfo.bindingCount=2;setInfo.pBindings=bindings.data();
            checked(vkCreateDescriptorSetLayout(context.device,&setInfo,nullptr,&filter.setLayout),"output filter set layout");
            VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,32};
            VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layoutInfo.setLayoutCount=1;layoutInfo.pSetLayouts=&filter.setLayout;layoutInfo.pushConstantRangeCount=1;layoutInfo.pPushConstantRanges=&push;
            checked(vkCreatePipelineLayout(context.device,&layoutInfo,nullptr,&filter.layout),"output filter layout");
            VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            pipelineInfo.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main",nullptr};pipelineInfo.layout=filter.layout;
            const VkResult created=vkCreateComputePipelines(context.device,VK_NULL_HANDLE,1,&pipelineInfo,nullptr,&filter.pipeline);
            vkDestroyShaderModule(context.device,module,nullptr);checked(created,"output filter pipeline");
            std::array<VkDescriptorPoolSize,2> sizes{{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,2}}};
            VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};poolInfo.maxSets=2;poolInfo.poolSizeCount=2;poolInfo.pPoolSizes=sizes.data();
            checked(vkCreateDescriptorPool(context.device,&poolInfo,nullptr,&filter.pool),"output filter pool");
            std::array<VkDescriptorSetLayout,2> layouts{filter.setLayout,filter.setLayout};
            VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};allocate.descriptorPool=filter.pool;allocate.descriptorSetCount=2;allocate.pSetLayouts=layouts.data();
            checked(vkAllocateDescriptorSets(context.device,&allocate,filter.sets.data()),"output filter sets");
            VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};samplerInfo.magFilter=samplerInfo.minFilter=VK_FILTER_NEAREST;
            samplerInfo.addressModeU=samplerInfo.addressModeV=samplerInfo.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            checked(vkCreateSampler(context.device,&samplerInfo,nullptr,&filter.sampler),"output filter sampler");
            return true;
        }catch(const std::exception &e){
            filter.failed=true;destroyFilter();std::fprintf(stderr,"[NW3DS output filter] %s; using the plain blit\n",e.what());return false;
        }
    }
    void destroyTarget(FilterTarget &t){
        if(t.view)vkDestroyImageView(context.device,t.view,nullptr);if(t.image)vkDestroyImage(context.device,t.image,nullptr);if(t.memory)vkFreeMemory(context.device,t.memory,nullptr);t={};
    }
    void destroyFilter(){
        if(!context.device)return;
        for(auto &t:filter.targets)destroyTarget(t);
        if(filter.sampler)vkDestroySampler(context.device,filter.sampler,nullptr);
        if(filter.pool)vkDestroyDescriptorPool(context.device,filter.pool,nullptr);
        if(filter.pipeline)vkDestroyPipeline(context.device,filter.pipeline,nullptr);
        if(filter.layout)vkDestroyPipelineLayout(context.device,filter.layout,nullptr);
        if(filter.setLayout)vkDestroyDescriptorSetLayout(context.device,filter.setLayout,nullptr);
        const bool failed=filter.failed;filter={};filter.failed=failed;
    }
    FilterTarget &filterTarget(unsigned i){
        auto &t=filter.targets[i];
        if(t.image && t.width==extent.width && t.height==extent.height)return t;
        destroyTarget(t);
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};info.imageType=VK_IMAGE_TYPE_2D;info.format=VK_FORMAT_R8G8B8A8_UNORM;info.extent={extent.width,extent.height,1};
        info.mipLevels=1;info.arrayLayers=1;info.samples=VK_SAMPLE_COUNT_1_BIT;info.tiling=VK_IMAGE_TILING_OPTIMAL;info.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        checked(vkCreateImage(context.device,&info,nullptr,&t.image),"output filter image");
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(context.device,t.image,&req);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;allocation.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        checked(vkAllocateMemory(context.device,&allocation,nullptr,&t.memory),"output filter memory");checked(vkBindImageMemory(context.device,t.image,t.memory,0),"output filter bind");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=t.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=VK_FORMAT_R8G8B8A8_UNORM;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        checked(vkCreateImageView(context.device,&view,nullptr,&t.view),"output filter view");
        t.width=extent.width;t.height=extent.height;return t;
    }
    struct Interpolation {
        PFN_vkExportMetalObjectsEXT exportObjects=nullptr;
        id<MTLCommandQueue> queue=nil;
        NWFrameInterpolator screens[2];
        bool ready=false,failed=false,active=false,kept=false,engaged=false;
        NWVKScreen keptScreens[2]{};
        uint32_t keptWidth=0,keptHeight=0;
        unsigned sinceNew=0,cadence=1,hold=1;
        double average=0;
        VkImage mid{};VkDeviceMemory memory{};VkImageView view{};id<MTLTexture> midTexture=nil,source=nil;
        VkFormat format{};uint32_t width=0,height=0;
        double statsStart=0;unsigned statsPresents=0,statsNew=0,statsGenerated=0;
        double inBetweenShownAt=0,engagedAt=0;
        std::atomic<unsigned> gpuCount{0};std::atomic<double> gpuSum{0},gpuMax{0};
    } interp;
    struct InterpolationStep {bool push=false,estimate=false,show=false,again=false;float phase=0;bool split()const{return push||show;}};
    struct Upscale {
        NWFrameUpscaler upscaler;
        VkImage image{};VkDeviceMemory memory{};VkImageView view{};id<MTLTexture> texture=nil,source=nil;
        VkFormat format{};uint32_t width=0,height=0,sourceWidth=0,sourceHeight=0;
    } up;
    bool exportQueue(){
        if(interp.queue)return true;
        if(!metalObjectsEnabled)return false;
        if(!interp.exportObjects)interp.exportObjects=reinterpret_cast<PFN_vkExportMetalObjectsEXT>(vkGetDeviceProcAddr(context.device,"vkExportMetalObjectsEXT"));
        if(!interp.exportObjects)return false;
        VkExportMetalCommandQueueInfoEXT queue{VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT};queue.queue=context.queue;
        VkExportMetalObjectsInfoEXT info{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};info.pNext=&queue;
        interp.exportObjects(context.device,&info);
        interp.queue=queue.mtlCommandQueue;
        return interp.queue!=nil;
    }
    void destroyUpscale(){
        if(!context.device)return;
        if(up.view)vkDestroyImageView(context.device,up.view,nullptr);if(up.image)vkDestroyImage(context.device,up.image,nullptr);if(up.memory)vkFreeMemory(context.device,up.memory,nullptr);
        up.view={};up.image={};up.memory={};up.texture=nil;up.width=up.height=0;
    }
    bool ensureUpscale(VkFormat format,uint32_t width,uint32_t height){
        if(up.image && up.format==format && up.width==width && up.height==height)return up.texture!=nil;
        wait();destroyUpscale();
        try{
            VkExportMetalObjectCreateInfoEXT exportable{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT};exportable.exportObjectType=VK_EXPORT_METAL_OBJECT_TYPE_METAL_TEXTURE_BIT_EXT;
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};info.pNext=&exportable;info.imageType=VK_IMAGE_TYPE_2D;info.format=format;info.extent={width,height,1};
            info.mipLevels=1;info.arrayLayers=1;info.samples=VK_SAMPLE_COUNT_1_BIT;info.tiling=VK_IMAGE_TILING_OPTIMAL;
            info.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            checked(vkCreateImage(context.device,&info,nullptr,&up.image),"upscale image");
            VkMemoryRequirements req{};vkGetImageMemoryRequirements(context.device,up.image,&req);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;allocation.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            checked(vkAllocateMemory(context.device,&allocation,nullptr,&up.memory),"upscale memory");checked(vkBindImageMemory(context.device,up.image,up.memory,0),"upscale bind");
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=up.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=format;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            checked(vkCreateImageView(context.device,&view,nullptr,&up.view),"upscale view");
            VkCommandBuffer command{};VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
            checked(vkAllocateCommandBuffers(context.device,&allocate,&command),"upscale layout command");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;vkBeginCommandBuffer(command,&begin);
            auto b=barrier(up.image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,0,VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_SHADER_READ_BIT);
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);vkEndCommandBuffer(command);
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
            {std::scoped_lock lock(queueMutex);checked(vkQueueSubmit(context.queue,1,&submit,VK_NULL_HANDLE),"upscale layout");vkQueueWaitIdle(context.queue);}
            vkFreeCommandBuffers(context.device,pool,1,&command);
            up.format=format;up.width=width;up.height=height;up.texture=textureOf(up.image);
            return up.texture!=nil;
        }catch(const std::exception &e){
            destroyUpscale();std::fprintf(stderr,"[NW3DS upscale] %s\n",e.what());return false;
        }
    }
    bool planUpscale(bool show,unsigned mode,unsigned flags,uint32_t width,uint32_t height){
        if(mode!=0 || (flags&1) || !NWFrameUpscaler::Requested() || !exportQueue() || !up.upscaler.Ready(interp.queue.device))return false;
        if(extent.width<=width || extent.height<=height)return false;
        up.source=show ? interp.midTexture:textureOf(image.create_info.image);
        if(!up.source || up.source.width<width || up.source.height<height)return false;
        up.sourceWidth=width;up.sourceHeight=height;
        return ensureUpscale(image.create_info.format,extent.width,extent.height);
    }
    void encodeUpscale(){
        id<MTLCommandBuffer> cb=[interp.queue commandBuffer];cb.label=@"Emuji-Upscale";
        up.upscaler.SetLayerRegion(0,0,1,1);
        id<MTLTexture> out=up.upscaler.Upscale(cb,up.source,MTLOriginMake(0,0,0),MTLSizeMake(up.sourceWidth,up.sourceHeight,1),up.width,up.height);
        if(out && out.pixelFormat==up.texture.pixelFormat){
            id<MTLBlitCommandEncoder> blit=[cb blitCommandEncoder];
            [blit copyFromTexture:out sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(up.width,up.height,1)
                toTexture:up.texture destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
            [blit endEncoding];
        }
        [cb commit];
    }
    id<MTLTexture> textureOf(VkImage vkImage){
        VkExportMetalTextureInfoEXT texture{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};texture.image=vkImage;texture.plane=VK_IMAGE_ASPECT_PLANE_0_BIT;
        VkExportMetalObjectsInfoEXT info{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};info.pNext=&texture;
        interp.exportObjects(context.device,&info);
        return texture.mtlTexture;
    }
    bool prepareInterpolation(){
        if(interp.ready || interp.failed)return interp.ready;
        interp.failed=true;
        if(!metalObjectsEnabled)return false;
        interp.exportObjects=reinterpret_cast<PFN_vkExportMetalObjectsEXT>(vkGetDeviceProcAddr(context.device,"vkExportMetalObjectsEXT"));
        if(!interp.exportObjects)return false;
        VkExportMetalCommandQueueInfoEXT queue{VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT};queue.queue=context.queue;
        VkExportMetalObjectsInfoEXT info{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};info.pNext=&queue;
        interp.exportObjects(context.device,&info);
        interp.queue=queue.mtlCommandQueue;
        if(!interp.queue || !interp.screens[0].Prepare(interp.queue.device) || !interp.screens[1].Prepare(interp.queue.device)){interp.queue=nil;return false;}
        interp.failed=false;interp.ready=true;return true;
    }
    void destroyMid(){
        if(!context.device)return;
        if(interp.view)vkDestroyImageView(context.device,interp.view,nullptr);if(interp.mid)vkDestroyImage(context.device,interp.mid,nullptr);if(interp.memory)vkFreeMemory(context.device,interp.memory,nullptr);
        interp.view={};interp.mid={};interp.memory={};interp.midTexture=nil;interp.width=interp.height=0;
    }
    bool ensureMid(VkFormat format,uint32_t width,uint32_t height){
        if(interp.mid && interp.format==format && interp.width==width && interp.height==height)return interp.midTexture!=nil;
        wait();destroyMid();
        try{
            VkExportMetalObjectCreateInfoEXT exportable{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT};exportable.exportObjectType=VK_EXPORT_METAL_OBJECT_TYPE_METAL_TEXTURE_BIT_EXT;
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};info.pNext=&exportable;info.imageType=VK_IMAGE_TYPE_2D;info.format=format;info.extent={width,height,1};
            info.mipLevels=1;info.arrayLayers=1;info.samples=VK_SAMPLE_COUNT_1_BIT;info.tiling=VK_IMAGE_TILING_OPTIMAL;
            info.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
#if defined(NW_NATIVE_METAL_CHECK)
            VkFormatProperties props{};
            vkGetPhysicalDeviceFormatProperties(context.gpu, format, &props);
            if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)
                info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
#endif
            checked(vkCreateImage(context.device,&info,nullptr,&interp.mid),"in-between image");
            VkMemoryRequirements req{};vkGetImageMemoryRequirements(context.device,interp.mid,&req);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;allocation.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            checked(vkAllocateMemory(context.device,&allocation,nullptr,&interp.memory),"in-between memory");checked(vkBindImageMemory(context.device,interp.mid,interp.memory,0),"in-between bind");
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=interp.mid;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=format;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            checked(vkCreateImageView(context.device,&view,nullptr,&interp.view),"in-between view");
            VkCommandBuffer command{};VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
            checked(vkAllocateCommandBuffers(context.device,&allocate,&command),"in-between layout command");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;vkBeginCommandBuffer(command,&begin);
            auto b=barrier(interp.mid,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,0,VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_SHADER_READ_BIT);
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);vkEndCommandBuffer(command);
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
            {std::scoped_lock lock(queueMutex);checked(vkQueueSubmit(context.queue,1,&submit,VK_NULL_HANDLE),"in-between layout");vkQueueWaitIdle(context.queue);}
            vkFreeCommandBuffers(context.device,pool,1,&command);
            interp.format=format;interp.width=width;interp.height=height;interp.midTexture=textureOf(interp.mid);
            return interp.midTexture!=nil;
        }catch(const std::exception &e){
            destroyMid();interp.failed=true;std::fprintf(stderr,"[NW3DS in-between frames] %s; turned off\n",e.what());return false;
        }
    }
    void resetInterpolation(){
        for(auto &screen:interp.screens)screen.Reset();
        interp.active=interp.kept=interp.engaged=false;interp.sinceNew=0;interp.cadence=1;interp.average=0;interp.inBetweenShownAt=0;
    }
    InterpolationStep planInterpolation(bool wanted,bool aim30){
        InterpolationStep step;
        if(!wanted || !prepareInterpolation() || !(interp.source=textureOf(image.create_info.image))){if(interp.active)resetInterpolation();return step;}
        auto &in=interp;in.active=true;
        const uint32_t width=uint32_t(in.source.width),height=uint32_t(in.source.height);
        const auto &screens=frameInfo.screens;
        const unsigned hold=aim30 ? 2u:1u;
        if(hold!=in.hold){in.hold=hold;in.average=0;in.engaged=false;}
        if(frameInfo.newFrame){
            const bool sameRegions=in.kept && in.keptWidth==width && in.keptHeight==height
                && std::memcmp(in.keptScreens,screens,sizeof(in.keptScreens))==0;
            if(in.sinceNew>15){in.average=0;in.engaged=false;}
            else if(in.sinceNew>0)in.average=in.average>0 ? in.average+(double(in.sinceNew)-in.average)*0.25:double(in.sinceNew);
            const double images=in.average/double(hold);
            const double now=CACurrentMediaTime();const bool was=in.engaged;
            if(!in.engaged && images>1.6)in.engaged=true;
            else if(in.engaged && (images<1.15 || (images<1.3 && now-in.engagedAt>1.0)))in.engaged=false;
            if(in.engaged!=was)in.engagedAt=now;
            in.cadence=in.engaged ? unsigned(std::clamp(std::lround(images),2L,3L)):1;
            in.sinceNew=0;
            step.push=true;
            if(in.cadence>=2 && sameRegions){step.estimate=step.show=true;step.phase=1.f/float(in.cadence);}
            in.kept=true;in.keptWidth=width;in.keptHeight=height;std::memcpy(in.keptScreens,screens,sizeof(in.keptScreens));
        }else if(in.engaged && in.cadence>=2 && in.sinceNew/hold<in.cadence-1){
            step.show=true;step.again=in.sinceNew%hold!=0;step.phase=float(in.sinceNew/hold+1)/float(in.cadence);
        }
        ++in.sinceNew;
        if(step.show && !ensureMid(image.create_info.format,width,height))step.show=false;
        return step;
    }
    void encodeInterpolation(const InterpolationStep &step){
        id<MTLTexture> source=interp.source;
        if(!source)return;
        id<MTLCommandBuffer> cb=[interp.queue commandBuffer];cb.label=@"in-between frames";
        for(unsigned i=0;i<2;++i){
            const NWVKScreen &r=frameInfo.screens[i];
            if(!r.width || !r.height || r.x+r.width>source.width || r.y+r.height>source.height)continue;
            auto &screen=interp.screens[i];
#if defined(NW_NATIVE_METAL_CHECK)
            if (step.push) NWMetal::inspect(cb, source, MTLRegionMake2D(r.x, r.y, r.width, r.height),
                                             NWMetal::Pass::ThreeDS, i == 0 ? 0 : 2);
#endif
            if(step.push)screen.Push(cb,source,MTLOriginMake(r.x,r.y,0),MTLSizeMake(r.width,r.height,1));
            if(step.estimate && !step.show && screen.HasPair())screen.Estimate(cb);
        }
        if(step.show && !step.again){
#if defined(NW_NATIVE_METAL_CHECK)
            if (!NWMetal::present(cb, source, interp.midTexture, NWMetal::Pass::ThreeDS))
#endif
                NWFrameInterpolator::Copy(cb,source,interp.midTexture,MTLOriginMake(0,0,0));
            for(unsigned i=0;i<2;++i){
                const NWVKScreen &r=frameInfo.screens[i];auto &screen=interp.screens[i];
                if(!r.width || !r.height || !screen.HasPair() || r.x+r.width>source.width || r.y+r.height>source.height)continue;
                screen.SetLayerRegion(float(r.x)/float(source.width),float(r.y)/float(source.height),float(r.width)/float(source.width),float(r.height)/float(source.height));
                bool modern = false;
#if defined(NW_NATIVE_METAL_CHECK)
                auto settings = [NSUserDefaults.standardUserDefaults volatileDomainForName:@"NWMetalSession"];
                if ([settings[@"api"] intValue] == 4 && [settings[@"source"] isEqualToString:@"3ds"])
                    modern = screen.Interpolate4(cb, step.phase, step.estimate);
#endif
                if (!modern) {
                    if (step.estimate) screen.Estimate(cb);
                    screen.Synthesize(cb,step.phase);
                }
                NWFrameInterpolator::Copy(cb,screen.Output(),interp.midTexture,MTLOriginMake(r.x,r.y,0));
            }
        }
        auto *in=&interp;
        [cb addCompletedHandler:^(id<MTLCommandBuffer> done){
            const double ms=(done.GPUEndTime-done.GPUStartTime)*1000.0;if(ms<=0)return;
            in->gpuCount.fetch_add(1);double sum=in->gpuSum.load();while(!in->gpuSum.compare_exchange_weak(sum,sum+ms)){}
            double most=in->gpuMax.load();while(ms>most && !in->gpuMax.compare_exchange_weak(most,ms)){}
        }];
        [cb commit];
    }
    void countInterpolation(const InterpolationStep &step){
        if(!interp.active)return;
        const double now=CACurrentMediaTime();if(!interp.statsStart)interp.statsStart=now;
        ++interp.statsPresents;interp.statsNew+=frameInfo.newFrame;interp.statsGenerated+=step.show;
        NWFrameInterpolator::NoteShown(frameInfo.newFrame ? 1:0,step.show && !step.again ? 1:0);
        const double span=now-interp.statsStart;if(span<2)return;
        const unsigned count=interp.gpuCount.exchange(0);const double sum=interp.gpuSum.exchange(0),most=interp.gpuMax.exchange(0);
        NSLog(@"NW3DS in-between frames: %.1fs presents %.1f/s, game %.1f fps, generated %.1f/s, cadence %u %s, gpu %.3f ms avg %.3f ms max (%u)",
              span,interp.statsPresents/span,interp.statsNew/span,interp.statsGenerated/span,interp.cadence,interp.engaged ? "on":"idle",count ? sum/count:0.0,most,count);
        interp.statsStart=now;interp.statsPresents=interp.statsNew=interp.statsGenerated=0;
    }
    ~Presenter(){close();}
    uint32_t memoryType(uint32_t bits,VkMemoryPropertyFlags required){
        VkPhysicalDeviceMemoryProperties props{};vkGetPhysicalDeviceMemoryProperties(context.gpu,&props);
        for(uint32_t i=0;i<props.memoryTypeCount;++i)
            if((bits&(1u<<i)) && (props.memoryTypes[i].propertyFlags&required)==required)return i;
        throw std::runtime_error("No compatible host-visible Vulkan memory");
    }
    void wait(){if(context.device)checked(vkDeviceWaitIdle(context.device),"vkDeviceWaitIdle");}
    void close(){
        if(context.device){
            vkDeviceWaitIdle(context.device);
            for(auto &frame:frames){
                if(frame.fence)vkDestroyFence(context.device,frame.fence,nullptr);
                if(frame.acquired)vkDestroySemaphore(context.device,frame.acquired,nullptr);
                frame={};
            }
            for(auto semaphore:presentFinished)if(semaphore)vkDestroySemaphore(context.device,semaphore,nullptr);
            presentFinished.clear();
            destroyFilter();filter.failed=false;
            destroyMid();resetInterpolation();interp.ready=interp.failed=false;interp.queue=nil;interp.exportObjects=nullptr;
            destroyUpscale();up.source=nil;
            if(pool)vkDestroyCommandPool(context.device,pool,nullptr);pool={};
            if(swapchain)vkDestroySwapchainKHR(context.device,swapchain,nullptr);swapchain={};
            if(negotiation && negotiation->destroy_device)negotiation->destroy_device();
            vkDestroyDevice(context.device,nullptr);context={};
        }
        if(surface)vkDestroySurfaceKHR(instance,surface,nullptr);surface={};
        if(instance)vkDestroyInstance(instance,nullptr);instance={};
        interface={};hasImage=forgotten=false;waits.clear();pendingCommands.clear();reset=false;
    }
    void forgetImage(){
        image={};hasImage=false;forgotten=true;waits.clear();pendingCommands.clear();releaseSignal={};
        interp.source=nil;up.source=nil;if(interp.active)resetInterpolation();
    }
    void makeSwapchain(){
        PhaseTimer timer(timingEnabled,timings.resizeMs);
        wait();
        VkSurfaceCapabilitiesKHR caps{};checked(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.gpu,surface,&caps),"surface capabilities");
        uint32_t count=0;checked(vkGetPhysicalDeviceSurfaceFormatsKHR(context.gpu,surface,&count,nullptr),"surface format count");
        std::vector<VkSurfaceFormatKHR> formats(count);checked(vkGetPhysicalDeviceSurfaceFormatsKHR(context.gpu,surface,&count,formats.data()),"surface formats");
        if(formats.empty())throw std::runtime_error("Metal surface has no Vulkan formats");
        auto chosen=formats[0];for(auto f:formats)if(f.format==VK_FORMAT_B8G8R8A8_UNORM){chosen=f;break;}
        if(!(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT))throw std::runtime_error("Metal swapchain cannot accept GPU transfers");
        extent=caps.currentExtent;
        if(extent.width==UINT32_MAX){
            const CGSize size=layer.drawableSize;
            extent.width=std::clamp(desiredWidth ? desiredWidth:unsigned(size.width),caps.minImageExtent.width,caps.maxImageExtent.width);
            extent.height=std::clamp(desiredHeight ? desiredHeight:unsigned(size.height),caps.minImageExtent.height,caps.maxImageExtent.height);
        }
        if(!extent.width || !extent.height)throw std::runtime_error("Metal layer has no drawable area");
        unsigned images=std::max(3u,caps.minImageCount);if(caps.maxImageCount)images=std::min(images,caps.maxImageCount);
        VkCompositeAlphaFlagBitsKHR alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if(!(caps.supportedCompositeAlpha&alpha))alpha=static_cast<VkCompositeAlphaFlagBitsKHR>(caps.supportedCompositeAlpha&(~caps.supportedCompositeAlpha+1));
        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface=surface;info.minImageCount=images;info.imageFormat=chosen.format;info.imageColorSpace=chosen.colorSpace;
        info.imageExtent=extent;info.imageArrayLayers=1;info.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT;
#if defined(NW_NATIVE_METAL_CHECK)
        info.imageUsage |= caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
#endif
        info.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE;info.preTransform=caps.currentTransform;info.compositeAlpha=alpha;
        info.presentMode=VK_PRESENT_MODE_FIFO_KHR;info.clipped=VK_TRUE;info.oldSwapchain=swapchain;
        VkSwapchainKHR next{};checked(vkCreateSwapchainKHR(context.device,&info,nullptr,&next),"create swapchain");
        if(swapchain)vkDestroySwapchainKHR(context.device,swapchain,nullptr);swapchain=next;format=chosen.format;
        checked(vkGetSwapchainImagesKHR(context.device,swapchain,&count,nullptr),"swapchain image count");swapImages.resize(count);
        checked(vkGetSwapchainImagesKHR(context.device,swapchain,&count,swapImages.data()),"swapchain images");
        for(auto semaphore:presentFinished)if(semaphore)vkDestroySemaphore(context.device,semaphore,nullptr);
        presentFinished.assign(count,VK_NULL_HANDLE);
        VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for(auto &semaphore:presentFinished)checked(vkCreateSemaphore(context.device,&semaphoreInfo,nullptr,&semaphore),"create per-image present semaphore");
        resized=false;pacing.lastGlassNs=0;
        ++swapchainGeneration;
        const char *diagnostics=std::getenv("NW_3DS_DIAGNOSTICS");
        if(diagnostics && std::strcmp(diagnostics,"1")==0 && swapchainGeneration<=64)
            std::fprintf(stderr,"[NW3DS swapchain] generation=%llu width=%u height=%u\n",static_cast<unsigned long long>(swapchainGeneration),extent.width,extent.height);
    }
    void initialize(){
        if(!layer || !negotiation || !callbacks.context_reset)throw std::runtime_error("Vulkan context negotiation is incomplete");
        if(instance)return;
        uint32_t extensionCount=0;checked(vkEnumerateInstanceExtensionProperties(nullptr,&extensionCount,nullptr),"instance extension count");
        std::vector<VkExtensionProperties> instanceExtensions(extensionCount);
        checked(vkEnumerateInstanceExtensionProperties(nullptr,&extensionCount,instanceExtensions.data()),"instance extensions");
        auto available=[&](const char *name){return std::any_of(instanceExtensions.begin(),instanceExtensions.end(),[&](auto &e){return std::strcmp(e.extensionName,name)==0;});};
        std::vector<const char*> extensions;
        for(auto required:{VK_KHR_SURFACE_EXTENSION_NAME,VK_EXT_METAL_SURFACE_EXTENSION_NAME}){
            if(!available(required))throw std::runtime_error(std::string("MoltenVK lacks required extension: ")+required);
            extensions.push_back(required);
        }
        const bool enumeratePortability=available(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        if(enumeratePortability)extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_1;app.pApplicationName="NW-Emuji";
        if(negotiation->get_application_info)app=*negotiation->get_application_info();
        app.apiVersion=std::max(app.apiVersion,VK_API_VERSION_1_2);
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};info.pApplicationInfo=&app;
        info.flags=enumeratePortability ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR:0;info.enabledExtensionCount=uint32_t(extensions.size());info.ppEnabledExtensionNames=extensions.data();
        checked(vkCreateInstance(&info,nullptr,&instance),"create Vulkan instance");
        VkMetalSurfaceCreateInfoEXT metal{VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT};metal.pLayer=layer;
        checked(vkCreateMetalSurfaceEXT(instance,&metal,nullptr,&surface),"create Metal surface");
        uint32_t count=0;checked(vkEnumeratePhysicalDevices(instance,&count,nullptr),"physical device count");
        std::vector<VkPhysicalDevice> devices(count);checked(vkEnumeratePhysicalDevices(instance,&count,devices.data()),"physical devices");
        if(devices.empty())throw std::runtime_error("MoltenVK found no Metal GPU");
        const char *required[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        if(!negotiation->create_device || !negotiation->create_device(&context,instance,devices[0],surface,negotiationProc,required,1,nullptr,0,nullptr))
            throw std::runtime_error("The 3DS engine rejected Vulkan device negotiation");
        VkBool32 supports=VK_FALSE;checked(vkGetPhysicalDeviceSurfaceSupportKHR(context.gpu,context.queue_family_index,surface,&supports),"Metal queue support");
        if(!supports || context.queue!=context.presentation_queue)throw std::runtime_error("The 3DS engine selected an incompatible presentation queue");
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};poolInfo.queueFamilyIndex=context.queue_family_index;poolInfo.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        checked(vkCreateCommandPool(context.device,&poolInfo,nullptr,&pool),"create frontend command pool");
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=2;
        VkCommandBuffer commands[2]{};checked(vkAllocateCommandBuffers(context.device,&allocate,commands),"allocate presentation commands");
        for(unsigned i=0;i<2;++i){
#if defined(NW_NATIVE_METAL_CHECK)
            allocate.commandBufferCount=1;
            checked(vkAllocateCommandBuffers(context.device,&allocate,&frames[i].acquireNative),"allocate Metal transition");
#endif
            frames[i].command=commands[i];VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};f.flags=VK_FENCE_CREATE_SIGNALED_BIT;
            checked(vkCreateFence(context.device,&f,nullptr,&frames[i].fence),"create presentation fence");
            VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            checked(vkCreateSemaphore(context.device,&s,nullptr,&frames[i].acquired),"create acquire semaphore");
        }
        interface.interface_type=RETRO_HW_RENDER_INTERFACE_VULKAN;interface.interface_version=RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
        interface.handle=this;interface.instance=instance;interface.gpu=context.gpu;interface.device=context.device;
        interface.get_device_proc_addr=vkGetDeviceProcAddr;interface.get_instance_proc_addr=vkGetInstanceProcAddr;
        interface.queue=context.queue;interface.queue_index=context.queue_family_index;
        interface.set_image=[](void *p,const retro_vulkan_image *image,uint32_t n,const VkSemaphore *semaphores,uint32_t family){
            auto &s=*static_cast<Presenter*>(p);
            if(family!=VK_QUEUE_FAMILY_IGNORED && family!=s.context.queue_family_index){s.error="Unexpected Vulkan queue ownership transfer";s.hasImage=false;return;}
            s.image=*image;s.hasImage=true;s.forgotten=false;s.waits.clear();if(n)s.waits.assign(semaphores,semaphores+n);
        };
        interface.get_sync_index=[](void *p)->uint32_t{return static_cast<Presenter*>(p)->index;};
        interface.get_sync_index_mask=[](void *)->uint32_t{return 3;};
        interface.wait_sync_index=[](void *p){auto &s=*static_cast<Presenter*>(p);if(s.context.device){PhaseTimer timer(s.timingEnabled,s.timings.fenceWaitMs);vkWaitForFences(s.context.device,1,&s.frames[s.index].fence,VK_TRUE,UINT64_MAX);}};
        interface.lock_queue=[](void *p){static_cast<Presenter*>(p)->queueMutex.lock();};
        interface.unlock_queue=[](void *p){static_cast<Presenter*>(p)->queueMutex.unlock();};
        interface.set_signal_semaphore=[](void *p,VkSemaphore sem){static_cast<Presenter*>(p)->releaseSignal=sem;};
        interface.set_command_buffers=[](void *p,uint32_t n,const VkCommandBuffer *commands){auto &s=*static_cast<Presenter*>(p);s.pendingCommands.assign(commands,commands+n);};
        makeSwapchain();
        pacing.clear();
        if(displayTimingEnabled)pacing.pastTiming=reinterpret_cast<PFN_vkGetPastPresentationTimingGOOGLE>(vkGetDeviceProcAddr(context.device,"vkGetPastPresentationTimingGOOGLE"));
    }
    static VkImageMemoryBarrier barrier(VkImage image,VkImageLayout oldLayout,VkImageLayout newLayout,VkAccessFlags source,VkAccessFlags destination){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.srcAccessMask=source;b.dstAccessMask=destination;b.oldLayout=oldLayout;b.newLayout=newLayout;
        b.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};return b;
    }
    void present(unsigned width,unsigned height){
        if(forgotten){presentTargetSeconds=0;return;}
        if(!hasImage || !context.device)throw std::runtime_error(error.empty() ? "No GPU frame available":error);
        const unsigned mode=outputFilter.load(std::memory_order_relaxed),flags=outputFlags.load(std::memory_order_relaxed);
        if(frameInfo.unchanged && shown.valid && !resized && !timingEnabled && !(flags&2) && shown.width==width && shown.height==height
           && shown.mode==mode && shown.flags==flags && waits.empty() && pendingCommands.empty() && !releaseSignal && CACurrentMediaTime()-shown.at<0.5){
            presentTargetSeconds=0;return;
        }
        shown.valid=false;
        if(resized)makeSwapchain();auto &frame=frames[index];
        uint32_t target=0;
        VkResult acquire;
        {const uint64_t t0=Pacing::now();PhaseTimer timer(timingEnabled,timings.acquireMs);acquire=vkAcquireNextImageKHR(context.device,swapchain,100000000,frame.acquired,VK_NULL_HANDLE,&target);pacing.acquireMax=std::max(pacing.acquireMax,(Pacing::now()-t0)/1e6);}
        if(acquire==VK_ERROR_OUT_OF_DATE_KHR){resized=true;if(timingEnabled)timings.presentStatus=3;return;}
        if(acquire==VK_TIMEOUT || acquire==VK_NOT_READY){if(timingEnabled)timings.presentStatus=2;return;}
        if(acquire!=VK_SUBOPTIMAL_KHR)checked(acquire,"acquire Metal drawable");
        checked(vkResetCommandBuffer(frame.command,0),"reset presentation command");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checked(vkBeginCommandBuffer(frame.command,&begin),"begin presentation command");
        const InterpolationStep step=planInterpolation((flags&2)!=0 && !NWFrameInterpolator::Suspended(),(flags&4)!=0);
        const bool upscale=planUpscale(step.show,mode,flags,width,height);
        bool split=step.split() || upscale;
        const VkImage sourceImage=upscale ? up.image:step.show ? interp.mid:image.create_info.image;
        const VkImageView sourceView=upscale ? up.view:step.show ? interp.view:image.image_view;
        const VkImageLayout sourceLayout=upscale || step.show ? VK_IMAGE_LAYOUT_GENERAL:image.image_layout;
        VkImageBlit blit{};blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        blit.srcOffsets[1]=upscale ? VkOffset3D{int32_t(extent.width),int32_t(extent.height),1}:VkOffset3D{int32_t(width),int32_t(height),1};
        blit.dstOffsets[1]={int32_t(extent.width),int32_t(extent.height),1};
#ifdef NW_3DS_TEST_HOOKS
        const bool forceCompute=testForceCompute;
#else
        const bool forceCompute=false;
#endif
#if defined(NW_NATIVE_METAL_CHECK)
        NWMetal::Submission direct;
        static std::atomic_uint loggedFrames{0};
        const bool traceNative = loggedFrames.fetch_add(1) < 3 &&
            [NSProcessInfo.processInfo.arguments containsObject:@"--nw-upscale-log"];
        if (traceNative)
            std::fprintf(stderr,"NWMetal 3DS route mode=%u flags=%u split=%d objects=%d\n",
                         mode,flags,split,metalObjectsEnabled);
        if (!split && mode <= 3 && !forceCompute && exportQueue()) {
            auto src = textureOf(sourceImage);
            auto dst = textureOf(swapImages[target]);
            if (traceNative)
                std::fprintf(stderr,"NWMetal 3DS in=%lux%lu expected=%ux%u out=%lux%lu expected=%ux%u\n",
                             src.width,src.height,width,height,dst.width,dst.height,extent.width,extent.height);
            if (src && dst && src.width == width && src.height == height &&
                dst.width == extent.width && dst.height == extent.height) {
                direct = NWMetal::preparePresentation(interp.queue, src, dst,
                                                       NWMetal::Pass::ThreeDS, mode == 0, {}, nullptr,
                                                       {mode, bool(flags & 1)});
                if (direct) {
                    split = true;
                }
            }
        }
        if (direct) {
            checked(vkResetCommandBuffer(frame.acquireNative,0),"reset Metal transition");
            checked(vkBeginCommandBuffer(frame.acquireNative,&begin),"begin Metal transition");
            const auto open = barrier(swapImages[target],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
                                      0,VK_ACCESS_MEMORY_WRITE_BIT);
            vkCmdPipelineBarrier(frame.acquireNative,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&open);
            checked(vkEndCommandBuffer(frame.acquireNative),"end Metal transition");
            const auto close = barrier(swapImages[target],VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                       VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT);
            vkCmdPipelineBarrier(frame.command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&close);
        } else
#endif
        if((mode>=2 || (flags&1) || forceCompute) && sourceView && ensureFilter()){
            lastFilterTarget=int(index);
            auto &out=filterTarget(index);
            VkDescriptorImageInfo sourceInfo{filter.sampler,sourceView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},targetInfo{VK_NULL_HANDLE,out.view,VK_IMAGE_LAYOUT_GENERAL};
            std::array<VkWriteDescriptorSet,2> writes{};
            writes[0]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,filter.sets[index],0,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&sourceInfo,nullptr,nullptr};
            writes[1]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,filter.sets[index],1,0,1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,&targetInfo,nullptr,nullptr};
            vkUpdateDescriptorSets(context.device,2,writes.data(),0,nullptr);
            std::array<VkImageMemoryBarrier,2> pre{barrier(sourceImage,sourceLayout,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_SHADER_READ_BIT),
                                                    barrier(out.image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,0,VK_ACCESS_SHADER_WRITE_BIT)};
            vkCmdPipelineBarrier(frame.command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,2,pre.data());
            vkCmdBindPipeline(frame.command,VK_PIPELINE_BIND_POINT_COMPUTE,filter.pipeline);
            vkCmdBindDescriptorSets(frame.command,VK_PIPELINE_BIND_POINT_COMPUTE,filter.layout,0,1,&filter.sets[index],0,nullptr);
            struct{float srcW,srcH,dstW,dstH;int32_t mode,colour,pad0,pad1;} push{float(width),float(height),float(extent.width),float(extent.height),int32_t(std::min(mode,3u)),int32_t(flags&1),0,0};
            vkCmdPushConstants(frame.command,filter.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),&push);
            vkCmdDispatch(frame.command,(extent.width+7)/8,(extent.height+7)/8,1);
            std::array<VkImageMemoryBarrier,2> mid{barrier(out.image,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT),
                                                    barrier(swapImages[target],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT)};
            vkCmdPipelineBarrier(frame.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,mid.data());
            VkImageBlit copy=blit;copy.srcOffsets[1]={int32_t(extent.width),int32_t(extent.height),1};
            vkCmdBlitImage(frame.command,out.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,swapImages[target],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy,VK_FILTER_NEAREST);
            std::array<VkImageMemoryBarrier,2> post{barrier(sourceImage,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,sourceLayout,VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT),
                                                     barrier(swapImages[target],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,VK_ACCESS_TRANSFER_WRITE_BIT,0)};
            vkCmdPipelineBarrier(frame.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,2,post.data());
        }else{
        auto source=barrier(sourceImage,sourceLayout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        auto destination=barrier(swapImages[target],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT);
        std::array<VkImageMemoryBarrier,2> barriers{source,destination};
        vkCmdPipelineBarrier(frame.command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,barriers.data());
        vkCmdBlitImage(frame.command,sourceImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,swapImages[target],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,mode==1 || upscale ? VK_FILTER_NEAREST:VK_FILTER_LINEAR);
        barriers={barrier(sourceImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,sourceLayout,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT),
                  barrier(swapImages[target],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,VK_ACCESS_TRANSFER_WRITE_BIT,0)};
        vkCmdPipelineBarrier(frame.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,2,barriers.data());
        }
        checked(vkEndCommandBuffer(frame.command),"end presentation command");
        std::vector<VkSemaphore> coreWaits;
        if(split)coreWaits.swap(waits);
        waits.push_back(frame.acquired);std::vector<VkPipelineStageFlags> stages(waits.size(),VK_PIPELINE_STAGE_TRANSFER_BIT);
        std::vector<VkCommandBuffer> commands;
        if(!split)commands=pendingCommands;
        commands.push_back(frame.command);
        const VkSemaphore finished=presentFinished.at(target);
        std::array<VkSemaphore,2> signals{finished,releaseSignal};unsigned signalCount=releaseSignal ? 2:1;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.waitSemaphoreCount=uint32_t(waits.size());submit.pWaitSemaphores=waits.data();submit.pWaitDstStageMask=stages.data();
        submit.commandBufferCount=uint32_t(commands.size());submit.pCommandBuffers=commands.data();submit.signalSemaphoreCount=signalCount;submit.pSignalSemaphores=signals.data();
        checked(vkResetFences(context.device,1,&frame.fence),"reset presentation fence");
        {
            std::unique_lock lock(queueMutex,std::defer_lock);
            {PhaseTimer timer(timingEnabled,timings.queueLockWaitMs);lock.lock();}
            if(split){
                if(!coreWaits.empty() || !pendingCommands.empty()){
                    std::vector<VkPipelineStageFlags> coreStages(coreWaits.size(),VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
                    VkSubmitInfo core{VK_STRUCTURE_TYPE_SUBMIT_INFO};core.waitSemaphoreCount=uint32_t(coreWaits.size());core.pWaitSemaphores=coreWaits.data();core.pWaitDstStageMask=coreStages.data();
                    core.commandBufferCount=uint32_t(pendingCommands.size());core.pCommandBuffers=pendingCommands.data();
                    checked(vkQueueSubmit(context.queue,1,&core,VK_NULL_HANDLE),"submit core frame");
                }
#if defined(NW_NATIVE_METAL_CHECK)
                if (direct) {
                    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
                    VkSubmitInfo handoff{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                    handoff.waitSemaphoreCount = 1;
                    handoff.pWaitSemaphores = &frame.acquired;
                    handoff.pWaitDstStageMask = &stage;
                    handoff.commandBufferCount = 1;
                    handoff.pCommandBuffers = &frame.acquireNative;
                    checked(vkQueueSubmit(context.queue,1,&handoff,VK_NULL_HANDLE),"acquire native drawable");
                    direct.commit();
                    submit.waitSemaphoreCount = 0;
                }
#endif
                if(step.split())encodeInterpolation(step);
                if(upscale)encodeUpscale();
            }
            {const uint64_t t0=Pacing::now();PhaseTimer timer(timingEnabled,timings.queueSubmitMs);checked(vkQueueSubmit(context.queue,1,&submit,frame.fence),"submit presentation");pacing.submitMax=std::max(pacing.submitMax,(Pacing::now()-t0)/1e6);}
            VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};info.waitSemaphoreCount=1;info.pWaitSemaphores=&finished;info.swapchainCount=1;info.pSwapchains=&swapchain;info.pImageIndices=&target;
            if(step.show && !step.again)interp.inBetweenShownAt=CACurrentMediaTime();
            else if(!step.show && interp.inBetweenShownAt>0){
                if(presentTargetSeconds<=0)presentTargetSeconds=interp.inBetweenShownAt+(interp.hold==2 ? 1.0/30.0:1.0/60.0)*0.9;
                interp.inBetweenShownAt=0;
            }
            VkPresentTimeGOOGLE presentTime{uint32_t(++pacing.presentID),presentTargetSeconds>0 ? uint64_t(presentTargetSeconds*1e9):0};
            presentTargetSeconds=0;
            VkPresentTimesInfoGOOGLE presentTimes{VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE};presentTimes.swapchainCount=1;presentTimes.pTimes=&presentTime;
            if(pacing.pastTiming)info.pNext=&presentTimes;
            VkResult status;
            {PhaseTimer timer(timingEnabled,timings.queuePresentMs);status=vkQueuePresentKHR(context.presentation_queue,&info);}
            if(timingEnabled)timings.presentStatus=status==VK_ERROR_OUT_OF_DATE_KHR ? 3:1;
            if(status==VK_ERROR_OUT_OF_DATE_KHR || status==VK_SUBOPTIMAL_KHR)resized=true;else checked(status,"present Metal drawable");
            shown={status==VK_SUCCESS,width,height,mode,flags,CACurrentMediaTime()};
        }
        waits.clear();pendingCommands.clear();releaseSignal={};++presented;
        pacing.present();pacing.glass(context.device,swapchain);
        countInterpolation(step);
    }
    void copyRGBA(uint32_t *pixels,unsigned width,unsigned height){
        if(!hasImage || !context.device)throw std::runtime_error("No GPU image to capture");
        wait();
        VkBuffer buffer{};VkDeviceMemory memory{};VkCommandBuffer command{};VkFence fence{};
        try{
            VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=VkDeviceSize(width)*height*4;info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            checked(vkCreateBuffer(context.device,&info,nullptr,&buffer),"create screenshot buffer");
            VkMemoryRequirements req{};vkGetBufferMemoryRequirements(context.device,buffer,&req);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=req.size;
            allocation.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            checked(vkAllocateMemory(context.device,&allocation,nullptr,&memory),"allocate screenshot memory");checked(vkBindBufferMemory(context.device,buffer,memory,0),"bind screenshot buffer");
            VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
            checked(vkAllocateCommandBuffers(context.device,&allocate,&command),"allocate screenshot command");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            checked(vkBeginCommandBuffer(command,&begin),"begin screenshot command");
            auto b=barrier(image.create_info.image,image.image_layout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_TRANSFER_READ_BIT);
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&b);
            VkBufferImageCopy region{};region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={width,height,1};
            vkCmdCopyImageToBuffer(command,image.create_info.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&region);
            b=barrier(image.create_info.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,image.image_layout,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT);
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
            checked(vkEndCommandBuffer(command),"end screenshot command");VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};checked(vkCreateFence(context.device,&fi,nullptr,&fence),"screenshot fence");
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
            {std::scoped_lock lock(queueMutex);checked(vkQueueSubmit(context.queue,1,&submit,fence),"screenshot submit");}
            checked(vkWaitForFences(context.device,1,&fence,VK_TRUE,UINT64_MAX),"screenshot completion");void *mapped=nullptr;
            checked(vkMapMemory(context.device,memory,0,info.size,0,&mapped),"map screenshot");std::memcpy(pixels,mapped,size_t(info.size));vkUnmapMemory(context.device,memory);
        }catch(...){if(fence)vkDestroyFence(context.device,fence,nullptr);if(command)vkFreeCommandBuffers(context.device,pool,1,&command);if(buffer)vkDestroyBuffer(context.device,buffer,nullptr);if(memory)vkFreeMemory(context.device,memory,nullptr);throw;}
        vkDestroyFence(context.device,fence,nullptr);vkFreeCommandBuffers(context.device,pool,1,&command);vkDestroyBuffer(context.device,buffer,nullptr);vkFreeMemory(context.device,memory,nullptr);
    }
} presenter;
}
bool NWVKAttach(void *raw){if(presenter.instance)return false;presenter.layer=(__bridge CAMetalLayer*)raw;return presenter.layer!=nil;}
bool NWVKAttached(){return presenter.layer!=nil;}
bool NWVKEnvironment(unsigned command,void *data){
    switch(command){
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:if(!NWVKAttached())return false;*static_cast<retro_hw_context_type*>(data)=RETRO_HW_CONTEXT_VULKAN;return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER:{auto *p=static_cast<retro_hw_render_callback*>(data);if(!NWVKAttached() || p->context_type!=RETRO_HW_CONTEXT_VULKAN)return false;presenter.callbacks=*p;return true;}
    case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:presenter.negotiation=static_cast<const retro_hw_render_context_negotiation_interface_vulkan*>(data);return NWVKAttached();
    case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:if(!presenter.context.device)return false;*static_cast<const retro_hw_render_interface**>(data)=reinterpret_cast<const retro_hw_render_interface*>(&presenter.interface);return true;
    default:return false;
    }
}
bool NWVKInitialize(){try{presenter.initialize();return true;}catch(const std::exception &e){presenter.error=e.what();return false;}}
void NWVKResetCoreContext(){if(presenter.callbacks.context_reset){presenter.callbacks.context_reset();presenter.reset=true;}}
void NWVKDestroyCoreContext(){if(presenter.reset && presenter.callbacks.context_destroy)presenter.callbacks.context_destroy();presenter.reset=false;}
void NWVKBeginFrame(){if(presenter.context.device){if(presenter.timingEnabled){presenter.timings={};presenter.timings.frameSerial=++presenter.timingSerial;}presenter.index=unsigned(presenter.presented%2);PhaseTimer timer(presenter.timingEnabled,presenter.timings.fenceWaitMs);vkWaitForFences(presenter.context.device,1,&presenter.frames[presenter.index].fence,VK_TRUE,UINT64_MAX);}}
bool NWVKPresent(unsigned width,unsigned height){try{presenter.present(width,height);return true;}catch(const std::exception &e){presenter.error=e.what();if(presenter.timingEnabled)presenter.timings.presentStatus=4;return false;}}
void NWVKResize(unsigned width,unsigned height){
    if(presenter.desiredWidth==width && presenter.desiredHeight==height)return;
    presenter.desiredWidth=width;presenter.desiredHeight=height;
    if(!presenter.context.device || presenter.extent.width!=width || presenter.extent.height!=height)
        presenter.resized=true;
}
bool NWVKCopyRGBA(uint32_t *pixels,size_t capacity,unsigned width,unsigned height){if(!pixels || capacity<size_t(width)*height)return false;try{presenter.copyRGBA(pixels,width,height);return true;}catch(const std::exception &e){presenter.error=e.what();return false;}}
void NWVKSetFrameInfo(bool newFrame,NWVKScreen top,NWVKScreen bottom,bool unchanged){frameInfo.newFrame=newFrame;frameInfo.screens[0]=top;frameInfo.screens[1]=bottom;frameInfo.unchanged=unchanged;}
void NWVKForgetShown(){shown.valid=false;}
bool NWVKHasImage(){return presenter.hasImage;}
void NWVKForgetImage(){presenter.forgetImage();shown.valid=false;}
void NWVKSetOutputFilter(unsigned filter,unsigned flags){outputFilter.store(std::min(filter,3u),std::memory_order_relaxed);outputFlags.store(flags,std::memory_order_relaxed);}
void NWVKSetPresentTime(double hostSeconds){presentTargetSeconds=hostSeconds>0 ? hostSeconds:0;}
void NWVKReadPacing(NW3DSPacingStats *stats,bool reset){if(stats)pacing.read(stats,reset);}
void NWVKClose(){pacing.clear();shown={};displayTimingEnabled=false;presenter.close();presenter.layer=nil;presenter.callbacks={};presenter.negotiation=nullptr;presenter.presented=0;presenter.swapchainGeneration=0;presenter.timingEnabled=false;presenter.timingSerial=0;presenter.timings={};}
const char *NWVKError(){return presenter.error.c_str();}
void NWVKSetTimingEnabled(bool enabled){presenter.timingEnabled=enabled;presenter.timingSerial=0;presenter.timings={};}
bool NWVKReadTimings(NW3DSGPUTimings *timings){if(!timings || !presenter.timingEnabled || !presenter.context.device || !presenter.timings.frameSerial)return false;*timings=presenter.timings;timings->swapchainGeneration=uint32_t(presenter.swapchainGeneration);return true;}
#ifdef NW_3DS_TEST_HOOKS
void NWVKTestForceFilter(bool on){presenter.testForceCompute=on;}
bool NWVKTestCopyOutput(std::vector<uint32_t> &pixels,unsigned &w,unsigned &h){return presenter.copyFilterOutput(pixels,w,h);}
#endif
