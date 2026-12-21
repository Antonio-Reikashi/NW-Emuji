// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cache.h"
#include "entries.h"
#include "unwritten.h"

#include <algorithm>
#include <cstring>
#include <thread>

namespace nwvk {
namespace {

uint64_t Hash(const uint32_t* words, size_t count) {
    uint64_t h = 0x9e3779b97f4a7c15ULL ^ count;
    for (size_t i = 0; i < count; ++i) {
        h = (h ^ words[i]) * 0xff51afd7ed558ccdULL;
        h ^= h >> 32;
    }
    return h;
}

template <class Attachment>
RenderPass::Attachment ToAttachment(const Attachment& a) {
    return {.format = a.format,
            .samples = uint32_t(a.samples),
            .load = a.loadOp,
            .stencilLoad = a.stencilLoadOp,
            .store = a.storeOp,
            .stencilStore = a.stencilStoreOp,
            .discards = a.initialLayout == VK_IMAGE_LAYOUT_UNDEFINED};
}

template <class Subpass>
RenderPass::Subpass ToSubpass(const Subpass& s) {
    RenderPass::Subpass out;
    for (uint32_t i = 0; i < s.colorAttachmentCount; ++i) out.colors.push_back(s.pColorAttachments[i].attachment);
    if (s.pResolveAttachments)
        for (uint32_t i = 0; i < s.colorAttachmentCount; ++i) out.resolves.push_back(s.pResolveAttachments[i].attachment);
    for (uint32_t i = 0; i < s.inputAttachmentCount; ++i) out.inputs.push_back(s.pInputAttachments[i].attachment);
    if (s.pDepthStencilAttachment) out.depth = s.pDepthStencilAttachment->attachment;
    return out;
}

template <class Info>
void ExternalDependencies(RenderPass& pass, const Info& info) {
    for (uint32_t i = 0; i < info.dependencyCount; ++i) {
        const auto& d = info.pDependencies[i];
        const bool incoming = d.srcSubpass == VK_SUBPASS_EXTERNAL;
        if (!incoming && d.dstSubpass != VK_SUBPASS_EXTERNAL) continue;
        const auto index = incoming ? d.dstSubpass : d.srcSubpass;
        if (index >= pass.subpasses.size()) continue;
        auto& sub = pass.subpasses[index];
        auto& dep = incoming ? sub.incoming : sub.outgoing;
        VkPipelineStageFlags2 src = d.srcStageMask, dst = d.dstStageMask;
        if constexpr (requires { d.pNext; }) {
            for (auto* p = static_cast<const VkBaseInStructure*>(d.pNext); p; p = p->pNext) {
                if (p->sType != VK_STRUCTURE_TYPE_MEMORY_BARRIER_2) continue;
                const auto* barrier = reinterpret_cast<const VkMemoryBarrier2*>(p);
                src = barrier->srcStageMask;
                dst = barrier->dstStageMask;
                break;
            }
        }
        dep.source |= src;
        dep.destination |= dst;
    }
}

void Describe(const VkGraphicsPipelineCreateInfo& info, VkResult result) {
    const auto* ia = info.pInputAssemblyState;
    const auto* rs = info.pRasterizationState;
    const auto* ms = info.pMultisampleState;
    const auto* ds = info.pDepthStencilState;
    const auto* cb = info.pColorBlendState;
    VkShaderStageFlags stages = 0;
    for (uint32_t i = 0; i < info.stageCount; ++i) stages |= info.pStages[i].stage;
    std::string chain;
    for (const void* head : {info.pNext, rs ? rs->pNext : nullptr, info.pViewportState ? info.pViewportState->pNext : nullptr,
                             info.pVertexInputState ? info.pVertexInputState->pNext : nullptr, cb ? cb->pNext : nullptr})
        for (auto* p = static_cast<const VkBaseInStructure*>(head); p; p = p->pNext) chain += " " + std::to_string(int(p->sType));
    Log("pipeline refused (%d): stages 0x%x topology %d polygon %d line %g clamp %d discard %d samples %d shading %d a2c %d a2one %d bounds %d "
        "logic %d flags 0x%x chain%s",
        int(result), stages, ia ? int(ia->topology) : -1, rs ? int(rs->polygonMode) : -1, rs ? rs->lineWidth : 0.f, rs ? int(rs->depthClampEnable) : -1,
        rs ? int(rs->rasterizerDiscardEnable) : -1, ms ? int(ms->rasterizationSamples) : 0, ms ? int(ms->sampleShadingEnable) : 0,
        ms ? int(ms->alphaToCoverageEnable) : 0, ms ? int(ms->alphaToOneEnable) : 0, ds ? int(ds->depthBoundsTestEnable) : 0,
        cb ? int(cb->logicOpEnable) : 0, info.flags, chain.c_str());
}

VkPipelineCacheHeaderVersionOne CacheHeader(VkDevice device) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(To<VkPhysicalDevice>(From<Device>(device)->physical), &properties);
    VkPipelineCacheHeaderVersionOne header{};
    header.headerSize = sizeof(header);
    header.headerVersion = VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
    header.vendorID = properties.vendorID;
    header.deviceID = properties.deviceID;
    std::memcpy(header.pipelineCacheUUID, properties.pipelineCacheUUID, VK_UUID_SIZE);
    return header;
}

template <typename Info, typename Build>
VkResult Batch(uint32_t count, const Info* infos, VkPipeline* output, Build build) {
    if (!count) return VK_SUCCESS;
    std::fill_n(output, count, VK_NULL_HANDLE);
    auto run = [&](uint32_t i) -> VkResult {
        @autoreleasepool {
            try {
                return build(infos[i], output[i]);
            } catch (const std::bad_alloc&) {
                return VK_ERROR_OUT_OF_HOST_MEMORY;
            } catch (...) {
                return VK_ERROR_INITIALIZATION_FAILED;
            }
        }
    };
    if (count == 1) return run(0);
    bool ordered = false;
    for (uint32_t i = 0; i < count; ++i)
        ordered |= bool(infos[i].flags & (VK_PIPELINE_CREATE_DERIVATIVE_BIT | VK_PIPELINE_CREATE_EARLY_RETURN_ON_FAILURE_BIT));
    VkResult result = VK_SUCCESS;
    if (ordered) {
        for (uint32_t i = 0; i < count; ++i) {
            const auto code = run(i);
            if (code == VK_SUCCESS) continue;
            result = code;
            if (infos[i].flags & VK_PIPELINE_CREATE_EARLY_RETURN_ON_FAILURE_BIT) break;
        }
    } else {
        std::atomic_size_t next{};
        std::mutex failures;
        size_t last = 0;
        const size_t lanes = std::min<size_t>(count, std::clamp(std::thread::hardware_concurrency(), 2u, 8u));
        auto work = [&] {
            for (;;) {
                const size_t i = next.fetch_add(1, std::memory_order_relaxed);
                if (i >= count) return;
                const auto code = run(uint32_t(i));
                if (code != VK_SUCCESS) {
                    std::scoped_lock lock{failures};
                    if (i >= last) {
                        result = code;
                        last = i;
                    }
                }
            }
        };
        dispatch_apply(lanes, DISPATCH_APPLY_AUTO, ^(size_t) { work(); });
    }
    return result;
}

}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateShaderModule(VkDevice, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks*,
                                                    VkShaderModule* out) {
    auto module = std::make_unique<ShaderModule>();
    module->code.assign(info->pCode, info->pCode + info->codeSize / sizeof(uint32_t));
    module->hash = Hash(module->code.data(), module->code.size());
    *out = To<VkShaderModule>(module.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyShaderModule(VkDevice, VkShaderModule module, const VkAllocationCallbacks*) {
    delete From<ShaderModule>(module);
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineCache(VkDevice device, const VkPipelineCacheCreateInfo* info, const VkAllocationCallbacks*,
                                                     VkPipelineCache* out) try {
    auto cache = std::make_unique<PipelineCache>();
    cache->device = From<Device>(device);
    @autoreleasepool {
        cache->Load(cache->device->mtl, CacheHeader(device), info->pInitialData, info->initialDataSize);
    }
    *out = To<VkPipelineCache>(cache.release());
    return VK_SUCCESS;
} catch (const std::bad_alloc&) {
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyPipelineCache(VkDevice, VkPipelineCache cache, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<PipelineCache>(cache); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPipelineCacheData(VkDevice device, VkPipelineCache cache, size_t* size, void* data) try {
    @autoreleasepool {
        return From<PipelineCache>(cache)->Save(CacheHeader(device), size, data);
    }
} catch (const std::bad_alloc&) {
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

VKAPI_ATTR VkResult VKAPI_CALL vkMergePipelineCaches(VkDevice, VkPipelineCache target, uint32_t count, const VkPipelineCache* sources) try {
    @autoreleasepool {
        for (uint32_t i = 0; i < count; ++i) From<PipelineCache>(target)->Merge(*From<PipelineCache>(sources[i]));
    }
    return VK_SUCCESS;
} catch (const std::bad_alloc&) {
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count,
                                                         const VkGraphicsPipelineCreateInfo* infos, const VkAllocationCallbacks*,
                                                         VkPipeline* out) {
    PipelineUse use(From<PipelineCache>(cache), count);
    return Batch(count, infos, out, [&](const auto& info, VkPipeline& handle) {
        auto pipeline = std::make_unique<GraphicsPipeline>();
        pipeline->bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        const auto r = BuildGraphics(*From<Device>(device), From<PipelineCache>(cache), info, *pipeline);
        if (const auto* pass = From<RenderPass>(info.renderPass); pass && info.subpass < pass->subpasses.size()) {
            const auto& subpass = pass->subpasses[info.subpass];
            for (size_t c = 0; c < subpass.colors.size() && c < MaxColors; ++c)
                if (subpass.colors[c] != VK_ATTACHMENT_UNUSED)
                    pipeline->colorFormats[c] = Format(pass->attachments[subpass.colors[c]].format).pixel;
            if (subpass.depth != VK_ATTACHMENT_UNUSED) pipeline->depthFormat = Format(pass->attachments[subpass.depth].format).pixel;
        }
        if (r == VK_SUCCESS) handle = To<VkPipeline>(static_cast<Pipeline*>(pipeline.release()));
        if (r != VK_SUCCESS && info.pStages) Describe(info, r);
        return r;
    });
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateComputePipelines(VkDevice device, VkPipelineCache cache, uint32_t count,
                                                        const VkComputePipelineCreateInfo* infos, const VkAllocationCallbacks*,
                                                        VkPipeline* out) {
    PipelineUse use(From<PipelineCache>(cache), count);
    return Batch(count, infos, out, [&](const auto& info, VkPipeline& handle) {
        auto pipeline = std::make_unique<ComputePipeline>();
        pipeline->bindPoint = VK_PIPELINE_BIND_POINT_COMPUTE;
        const auto r = BuildCompute(*From<Device>(device), From<PipelineCache>(cache), info, *pipeline);
        if (r == VK_SUCCESS) handle = To<VkPipeline>(static_cast<Pipeline*>(pipeline.release()));
        return r;
    });
}

VKAPI_ATTR void VKAPI_CALL vkDestroyPipeline(VkDevice, VkPipeline pipeline, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<Pipeline>(pipeline); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateRenderPass(VkDevice, const VkRenderPassCreateInfo* info, const VkAllocationCallbacks*,
                                                  VkRenderPass* out) {
    auto pass = std::make_unique<RenderPass>();
    for (uint32_t i = 0; i < info->attachmentCount; ++i) pass->attachments.push_back(ToAttachment(info->pAttachments[i]));
    for (uint32_t i = 0; i < info->subpassCount; ++i) pass->subpasses.push_back(ToSubpass(info->pSubpasses[i]));
    ExternalDependencies(*pass, *info);
    *out = To<VkRenderPass>(pass.release());
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateRenderPass2(VkDevice, const VkRenderPassCreateInfo2* info, const VkAllocationCallbacks*,
                                                   VkRenderPass* out) {
    auto pass = std::make_unique<RenderPass>();
    for (uint32_t i = 0; i < info->attachmentCount; ++i) pass->attachments.push_back(ToAttachment(info->pAttachments[i]));
    for (uint32_t i = 0; i < info->subpassCount; ++i) {
        auto& subpass = pass->subpasses.emplace_back(ToSubpass(info->pSubpasses[i]));
        for (auto* next = static_cast<const VkBaseInStructure*>(info->pSubpasses[i].pNext); next; next = next->pNext) {
            if (next->sType != VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE) continue;
            const auto* r = reinterpret_cast<const VkSubpassDescriptionDepthStencilResolve*>(next);
            if (!r->pDepthStencilResolveAttachment) continue;
            subpass.depthResolve = r->pDepthStencilResolveAttachment->attachment;
            subpass.depthResolveMode = r->depthResolveMode;
            subpass.stencilResolveMode = r->stencilResolveMode;
        }
    }
    ExternalDependencies(*pass, *info);
    *out = To<VkRenderPass>(pass.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyRenderPass(VkDevice, VkRenderPass pass, const VkAllocationCallbacks*) {
    delete From<RenderPass>(pass);
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateFramebuffer(VkDevice, const VkFramebufferCreateInfo* info, const VkAllocationCallbacks*,
                                                   VkFramebuffer* out) {
    auto framebuffer = std::make_unique<Framebuffer>();
    if (!(info->flags & VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT))
        for (uint32_t i = 0; i < info->attachmentCount; ++i) framebuffer->views.push_back(From<ImageView>(info->pAttachments[i]));
    framebuffer->extent = {info->width, info->height};
    framebuffer->layers = info->layers;
    *out = To<VkFramebuffer>(framebuffer.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyFramebuffer(VkDevice, VkFramebuffer framebuffer, const VkAllocationCallbacks*) {
    delete From<Framebuffer>(framebuffer);
}

VKAPI_ATTR void VKAPI_CALL vkGetRenderAreaGranularity(VkDevice, VkRenderPass, VkExtent2D* out) { *out = {1, 1}; }

VKAPI_ATTR VkResult VKAPI_CALL vkSetDebugUtilsObjectNameEXT(VkDevice, const VkDebugUtilsObjectNameInfoEXT*) { return VK_SUCCESS; }

VKAPI_ATTR VkResult VKAPI_CALL vkSetDebugUtilsObjectTagEXT(VkDevice, const VkDebugUtilsObjectTagInfoEXT*) { return VK_SUCCESS; }

VKAPI_ATTR void VKAPI_CALL vkLimitCompilationsNW(VkDevice, uint32_t count) {
    LimitCompilations(count);
}

}
