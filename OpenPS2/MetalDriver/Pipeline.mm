// SPDX-License-Identifier: GPL-3.0-or-later
#include "nwvk.h"
#include "cache.h"
#include <spirv.hpp>

#include <algorithm>
#include <bit>
#include <new>
#include <utility>

namespace nwvk {
namespace {

template <typename T>
const T* Find(const void* chain, VkStructureType type) {
    for (auto p = static_cast<const VkBaseInStructure*>(chain); p; p = p->pNext) {
        if (p->sType == type) return reinterpret_cast<const T*>(p);
    }
    return nullptr;
}

constexpr uint64_t PackFace(const DepthStencilKey::Face& face) {
    return face.fail | (face.pass << 3) | (face.depthFail << 6) | (face.compare << 9) |
           (face.readMask << 12) | (face.writeMask << 20);
}

MTLStencilDescriptor* Stencil(const DepthStencilKey::Face& face) {
    MTLStencilDescriptor* desc = [MTLStencilDescriptor new];
    desc.stencilCompareFunction = static_cast<MTLCompareFunction>(face.compare);
    desc.stencilFailureOperation = static_cast<MTLStencilOperation>(face.fail);
    desc.depthFailureOperation = static_cast<MTLStencilOperation>(face.depthFail);
    desc.depthStencilPassOperation = static_cast<MTLStencilOperation>(face.pass);
    desc.readMask = face.readMask;
    desc.writeMask = face.writeMask;
    return desc;
}

DepthStencilKey::Face Face(const VkStencilOpState& state) {
    return {.fail = static_cast<uint32_t>(state.failOp),
            .pass = static_cast<uint32_t>(state.passOp),
            .depthFail = static_cast<uint32_t>(state.depthFailOp),
            .compare = static_cast<uint32_t>(state.compareOp),
            .readMask = state.compareMask & 255,
            .writeMask = state.writeMask & 255};
}

VkResult Dynamic(const VkPipelineDynamicStateCreateInfo* info, GraphicsPipeline& out) {
    if (!info) return VK_SUCCESS;
    if (info->dynamicStateCount && !info->pDynamicStates) return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < info->dynamicStateCount; ++i) {
        switch (const auto state = info->pDynamicStates[i]) {
        case VK_DYNAMIC_STATE_VIEWPORT: out.dynamic |= DynViewport; break;
        case VK_DYNAMIC_STATE_SCISSOR: out.dynamic |= DynScissor; break;
        case VK_DYNAMIC_STATE_LINE_WIDTH: out.dynamic |= DynLineWidth; break;
        case VK_DYNAMIC_STATE_DEPTH_BIAS: out.dynamic |= DynDepthBias; break;
        case VK_DYNAMIC_STATE_BLEND_CONSTANTS: out.dynamic |= DynBlendConstants; break;
        case VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK: out.dynamic |= DynStencilCompareMask; break;
        case VK_DYNAMIC_STATE_STENCIL_WRITE_MASK: out.dynamic |= DynStencilWriteMask; break;
        case VK_DYNAMIC_STATE_STENCIL_REFERENCE: out.dynamic |= DynStencilReference; break;
        case VK_DYNAMIC_STATE_CULL_MODE: out.dynamic |= DynCull; break;
        case VK_DYNAMIC_STATE_FRONT_FACE: out.dynamic |= DynFrontFace; break;
        case VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY: out.dynamic |= DynTopology; break;
        case VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE: out.dynamic |= DynStride; break;
        case VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE: out.dynamic |= DynDepthTest; break;
        case VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE: out.dynamic |= DynDepthWrite; break;
        case VK_DYNAMIC_STATE_DEPTH_COMPARE_OP: out.dynamic |= DynDepthCompare; break;
        case VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE: out.dynamic |= DynStencilTest; break;
        case VK_DYNAMIC_STATE_STENCIL_OP: out.dynamic |= DynStencilOp; break;
        case VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE: out.dynamic |= DynDiscard; break;
        case VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE: out.dynamic |= DynDepthBiasEnable; break;
        case VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE: out.dynamic |= DynRestart; break;
        case VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT: out.dynamic |= DynViewport | DynViewportCount; break;
        case VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT: out.dynamic |= DynScissor | DynScissorCount; break;
        case VK_DYNAMIC_STATE_DEPTH_BOUNDS:
        case VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE:
            break;
        default: return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "dynamic state %u", uint32_t(state));
        }
    }
    out.dynamicStride = (out.dynamic & DynStride) != 0;
    return VK_SUCCESS;
}

VkResult Raster(const VkGraphicsPipelineCreateInfo& info, GraphicsPipeline& out,
                MTLRenderPipelineDescriptor* desc) {
    if (!info.pInputAssemblyState || !info.pRasterizationState) return VK_ERROR_INITIALIZATION_FAILED;
    const auto& ia = *info.pInputAssemblyState;
    const auto& rs = *info.pRasterizationState;
    auto& r = out.raster;
    r.topology = ia.topology;
    switch (ia.topology) {
    case VK_PRIMITIVE_TOPOLOGY_POINT_LIST:
        desc.inputPrimitiveTopology = MTLPrimitiveTopologyClassPoint;
        r.primitive = MTLPrimitiveTypePoint;
        break;
    case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:
    case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:
        desc.inputPrimitiveTopology = MTLPrimitiveTopologyClassLine;
        r.primitive = ia.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST
            ? MTLPrimitiveTypeLine : MTLPrimitiveTypeLineStrip;
        break;
    case VK_PRIMITIVE_TOPOLOGY_PATCH_LIST:
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN:
        desc.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
        r.primitive = ia.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
            ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
        break;
    default: return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "primitive topology %u", uint32_t(ia.topology));
    }
    if (rs.polygonMode != VK_POLYGON_MODE_FILL && rs.polygonMode != VK_POLYGON_MODE_LINE)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (!(out.dynamic & DynLineWidth) && rs.lineWidth != 1.f && rs.lineWidth != 0.f)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (auto* p = Find<VkPipelineRasterizationProvokingVertexStateCreateInfoEXT>(
            rs.pNext, VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT);
        p && p->provokingVertexMode != VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (auto* p = Find<VkPipelineRasterizationConservativeStateCreateInfoEXT>(
            rs.pNext, VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT);
        p && p->conservativeRasterizationMode != VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (auto* p = Find<VkPipelineRasterizationLineStateCreateInfoEXT>(
            rs.pNext, VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT);
        p && (p->stippledLineEnable || p->lineRasterizationMode != VK_LINE_RASTERIZATION_MODE_DEFAULT_EXT))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    r.restart = ia.primitiveRestartEnable;
    r.cullBoth = rs.cullMode == VK_CULL_MODE_FRONT_AND_BACK;
    r.cull = rs.cullMode == VK_CULL_MODE_FRONT_BIT ? MTLCullModeFront :
             rs.cullMode == VK_CULL_MODE_BACK_BIT ? MTLCullModeBack : MTLCullModeNone;
    r.winding = rs.frontFace == VK_FRONT_FACE_CLOCKWISE ? MTLWindingClockwise : MTLWindingCounterClockwise;
    r.fill = rs.polygonMode == VK_POLYGON_MODE_LINE ? MTLTriangleFillModeLines : MTLTriangleFillModeFill;
    r.depthClamp = rs.depthClampEnable;
    if (auto* p = Find<VkPipelineRasterizationDepthClipStateCreateInfoEXT>(
            rs.pNext, VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT);
        p && bool(p->depthClipEnable) == r.depthClamp)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    r.discard = rs.rasterizerDiscardEnable;
    r.depthBiasEnable = rs.depthBiasEnable;
    r.biasConstant = rs.depthBiasConstantFactor;
    r.biasClamp = rs.depthBiasClamp;
    r.biasSlope = rs.depthBiasSlopeFactor;
    desc.rasterizationEnabled = !r.discard || (out.dynamic & DynDiscard);
    if (!desc.rasterizationEnabled) return VK_SUCCESS;
    auto* vp = info.pViewportState;
    if (!vp || vp->viewportCount > MaxViewports || vp->scissorCount > MaxViewports)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (auto* p = Find<VkPipelineViewportDepthClipControlCreateInfoEXT>(
            vp->pNext, VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT);
        p && p->negativeOneToOne)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if (!(out.dynamic & DynViewportCount)) {
        if (!vp->viewportCount) return VK_ERROR_INITIALIZATION_FAILED;
        if (out.dynamic & DynViewport) out.viewports.resize(vp->viewportCount);
        else if (vp->pViewports) out.viewports.assign(vp->pViewports, vp->pViewports + vp->viewportCount);
        else return VK_ERROR_INITIALIZATION_FAILED;
    }
    if (!(out.dynamic & DynScissorCount)) {
        if (!vp->scissorCount) return VK_ERROR_INITIALIZATION_FAILED;
        if (out.dynamic & DynScissor) out.scissors.resize(vp->scissorCount);
        else if (vp->pScissors) out.scissors.assign(vp->pScissors, vp->pScissors + vp->scissorCount);
        else return VK_ERROR_INITIALIZATION_FAILED;
    }
    return VK_SUCCESS;
}

VkResult VertexInput(const VkPipelineVertexInputStateCreateInfo* info, GraphicsPipeline& out,
                     MTLRenderPipelineDescriptor* desc) {
    if (!info) return VK_SUCCESS;
    if (info->vertexBindingDescriptionCount > MaxVertexBindings ||
        (info->vertexBindingDescriptionCount && !info->pVertexBindingDescriptions) ||
        info->vertexAttributeDescriptionCount > 31 ||
        (info->vertexAttributeDescriptionCount && !info->pVertexAttributeDescriptions))
        return VK_ERROR_INITIALIZATION_FAILED;
    uint32_t declared = 0, attributes = 0;
    for (uint32_t i = 0; i < info->vertexBindingDescriptionCount; ++i) {
        const auto& b = info->pVertexBindingDescriptions[i];
        if (b.binding >= MaxVertexBindings || (declared & (1u << b.binding)) ||
            (!out.dynamicStride && b.stride > 4096) ||
            (b.inputRate != VK_VERTEX_INPUT_RATE_VERTEX && b.inputRate != VK_VERTEX_INPUT_RATE_INSTANCE))
            return VK_ERROR_INITIALIZATION_FAILED;
        declared |= 1u << b.binding;
        out.bindings[b.binding] = {.stride = b.stride, .instanced = b.inputRate == VK_VERTEX_INPUT_RATE_INSTANCE};
    }
    if (auto* ext = Find<VkPipelineVertexInputDivisorStateCreateInfoEXT>(
            info->pNext, VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT)) {
        if (ext->vertexBindingDivisorCount && !ext->pVertexBindingDivisors)
            return VK_ERROR_INITIALIZATION_FAILED;
        for (uint32_t i = 0; i < ext->vertexBindingDivisorCount; ++i) {
            const auto& d = ext->pVertexBindingDivisors[i];
            if (d.binding >= MaxVertexBindings || !out.bindings[d.binding].instanced)
                return VK_ERROR_INITIALIZATION_FAILED;
            out.bindings[d.binding].divisor = d.divisor;
        }
    }
    if (!info->vertexAttributeDescriptionCount) return VK_SUCCESS;
    auto* vd = [MTLVertexDescriptor vertexDescriptor];
    std::array<NSUInteger, MaxVertexBindings> extent{};
    for (uint32_t i = 0; i < info->vertexAttributeDescriptionCount; ++i) {
        const auto& a = info->pVertexAttributeDescriptions[i];
        if (a.location >= 31 || a.offset > 4095 || (attributes & (1u << a.location)) ||
            a.binding >= MaxVertexBindings || !(declared & (1u << a.binding)))
            return VK_ERROR_INITIALIZATION_FAILED;
        attributes |= 1u << a.location;
        const auto& fmt = Format(a.format);
        if (fmt.vertex == MTLVertexFormatInvalid || !fmt.blockBytes) return VK_ERROR_FORMAT_NOT_SUPPORTED;
        auto& b = out.bindings[a.binding];
        const NSUInteger end = NSUInteger(a.offset) + fmt.blockBytes;
        extent[a.binding] = std::max(extent[a.binding], end);
        if (end > 4096) return VK_ERROR_FEATURE_NOT_PRESENT;
        b.used = true;
        out.bindingMask |= 1u << a.binding;
        auto* attr = vd.attributes[a.location];
        attr.format = fmt.vertex;
        attr.bufferIndex = Slot::Vertex0 + a.binding;
        attr.offset = a.offset;
    }
    for (uint32_t mask = out.bindingMask; mask; mask &= mask - 1) {
        const uint32_t binding = std::countr_zero(mask);
        const auto& b = out.bindings[binding];
        auto* layout = vd.layouts[Slot::Vertex0 + binding];
        const bool constant = !b.divisor || (!out.dynamicStride && !b.stride);
        layout.stepFunction = constant ? MTLVertexStepFunctionConstant :
            b.instanced ? MTLVertexStepFunctionPerInstance : MTLVertexStepFunctionPerVertex;
        layout.stepRate = constant ? 0 : b.divisor;
        layout.stride = out.dynamicStride ? MTLBufferLayoutStrideDynamic :
            constant ? (extent[binding] + 3u) & ~NSUInteger(3) : b.stride;
    }
    desc.vertexDescriptor = vd;
    return VK_SUCCESS;
}

constexpr MTLBlendFactor BlendFactors[] = {
    MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorSourceColor, MTLBlendFactorOneMinusSourceColor,
    MTLBlendFactorDestinationColor, MTLBlendFactorOneMinusDestinationColor,
    MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
    MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha,
    MTLBlendFactorBlendColor, MTLBlendFactorOneMinusBlendColor,
    MTLBlendFactorBlendAlpha, MTLBlendFactorOneMinusBlendAlpha, MTLBlendFactorSourceAlphaSaturated,
    MTLBlendFactorSource1Color, MTLBlendFactorOneMinusSource1Color,
    MTLBlendFactorSource1Alpha, MTLBlendFactorOneMinusSource1Alpha,
};
static_assert(std::size(BlendFactors) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA + 1);

bool Blend(const VkPipelineColorBlendAttachmentState& in, MTLRenderPipelineColorAttachmentDescriptor* dst) {
    dst.writeMask = MTLColorWriteMask(((in.colorWriteMask & VK_COLOR_COMPONENT_R_BIT) ? MTLColorWriteMaskRed : 0) |
                                       ((in.colorWriteMask & VK_COLOR_COMPONENT_G_BIT) ? MTLColorWriteMaskGreen : 0) |
                                       ((in.colorWriteMask & VK_COLOR_COMPONENT_B_BIT) ? MTLColorWriteMaskBlue : 0) |
                                       ((in.colorWriteMask & VK_COLOR_COMPONENT_A_BIT) ? MTLColorWriteMaskAlpha : 0));
    if (!in.blendEnable) return true;
    if (uint32_t(in.colorBlendOp) > VK_BLEND_OP_MAX || uint32_t(in.alphaBlendOp) > VK_BLEND_OP_MAX ||
        uint32_t(in.srcColorBlendFactor) >= std::size(BlendFactors) ||
        uint32_t(in.dstColorBlendFactor) >= std::size(BlendFactors) ||
        uint32_t(in.srcAlphaBlendFactor) >= std::size(BlendFactors) ||
        uint32_t(in.dstAlphaBlendFactor) >= std::size(BlendFactors)) return false;
    dst.blendingEnabled = YES;
    dst.rgbBlendOperation = MTLBlendOperation(in.colorBlendOp);
    dst.alphaBlendOperation = MTLBlendOperation(in.alphaBlendOp);
    dst.sourceRGBBlendFactor = BlendFactors[in.srcColorBlendFactor];
    dst.destinationRGBBlendFactor = BlendFactors[in.dstColorBlendFactor];
    dst.sourceAlphaBlendFactor = BlendFactors[in.srcAlphaBlendFactor];
    dst.destinationAlphaBlendFactor = BlendFactors[in.dstAlphaBlendFactor];
    return true;
}

template <typename Options>
VkResult SampleState(const VkPipelineMultisampleStateCreateInfo& ms, Options& options, bool hasFragment) {
    const uint32_t mask = (1u << options.samples) - 1;
    const uint32_t enabled = ms.pSampleMask ? (*ms.pSampleMask & mask) : mask;
    const bool sampleShading = ms.sampleShadingEnable && ms.minSampleShading > 0 && options.samples > 1;
    if constexpr (requires { options.sampleShading; options.sampleMask; }) {
        if (!hasFragment && enabled != mask) return VK_ERROR_FEATURE_NOT_PRESENT;
        options.sampleMask = enabled == mask ? ~0u : enabled;
        options.sampleShading = sampleShading;
    } else if (sampleShading || enabled != mask) {
        return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    return VK_SUCCESS;
}

VkResult Targets(const VkGraphicsPipelineCreateInfo& info, MTLRenderPipelineDescriptor* desc,
                 ShaderCompiler::Options& options, GraphicsPipeline& out, bool hasFragment) {
    options.colorMask = 0;
    const auto* ms = info.pMultisampleState;
    if (!ms || !std::has_single_bit(uint32_t(ms->rasterizationSamples)) || ms->rasterizationSamples > 8)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    options.samples = ms->rasterizationSamples;
    if (auto r = SampleState(*ms, options, hasFragment); r != VK_SUCCESS) return r;
    desc.rasterSampleCount = options.samples;
    desc.alphaToCoverageEnabled = ms->alphaToCoverageEnable;
    desc.alphaToOneEnabled = options.alphaToOne = ms->alphaToOneEnable;
    std::array<VkFormat, MaxColors> colors{};
    uint32_t count = 0;
    VkFormat depth{}, stencil{};
    if (const auto* pass = From<RenderPass>(info.renderPass)) {
        if (info.subpass >= pass->subpasses.size()) return VK_ERROR_INITIALIZATION_FAILED;
        const auto& sub = pass->subpasses[info.subpass];
        if (sub.colors.size() > MaxColors) return VK_ERROR_INITIALIZATION_FAILED;
        count = uint32_t(sub.colors.size());
        for (uint32_t i = 0; i < count; ++i) {
            const auto idx = sub.colors[i];
            if (idx == VK_ATTACHMENT_UNUSED) continue;
            if (idx >= pass->attachments.size() || pass->attachments[idx].samples != options.samples)
                return VK_ERROR_INITIALIZATION_FAILED;
            colors[i] = pass->attachments[idx].format;
        }
        if (sub.depth != VK_ATTACHMENT_UNUSED) {
            if (sub.depth >= pass->attachments.size() || pass->attachments[sub.depth].samples != options.samples)
                return VK_ERROR_INITIALIZATION_FAILED;
            const auto f = pass->attachments[sub.depth].format;
            if (Format(f).depth()) depth = f;
            if (Format(f).stencil()) stencil = f;
            if (!depth && !stencil) return VK_ERROR_FORMAT_NOT_SUPPORTED;
        }
    } else {
        const auto* rendering = Find<VkPipelineRenderingCreateInfo>(
            info.pNext, VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        if (!rendering || rendering->colorAttachmentCount > MaxColors ||
            (rendering->colorAttachmentCount && !rendering->pColorAttachmentFormats))
            return VK_ERROR_INITIALIZATION_FAILED;
        if (rendering->viewMask) return VK_ERROR_FEATURE_NOT_PRESENT;
        count = rendering->colorAttachmentCount;
        if (count) std::copy_n(rendering->pColorAttachmentFormats, count, colors.begin());
        depth = rendering->depthAttachmentFormat;
        stencil = rendering->stencilAttachmentFormat;
    }
    if (depth) {
        const auto& f = Format(depth);
        if (!f.depth() || !f.pixel) return VK_ERROR_FORMAT_NOT_SUPPORTED;
        desc.depthAttachmentPixelFormat = f.pixel;
    }
    if (stencil) {
        const auto& f = Format(stencil);
        if (!f.stencil() || !f.pixel) return VK_ERROR_FORMAT_NOT_SUPPORTED;
        desc.stencilAttachmentPixelFormat = f.pixel;
    }
    if ((depth || stencil) && info.pDepthStencilState) {
        const auto& ds = *info.pDepthStencilState;
        if (ds.depthBoundsTestEnable) return VK_ERROR_FEATURE_NOT_PRESENT;
        auto& key = out.depthStencil;
        key.depthTest = depth && ds.depthTestEnable;
        key.depthWrite = depth && ds.depthWriteEnable;
        key.depthCompare = ds.depthCompareOp;
        key.stencilTest = stencil && ds.stencilTestEnable;
        key.front = Face(ds.front);
        key.back = Face(ds.back);
        out.raster.stencilFront = ds.front.reference & 255;
        out.raster.stencilBack = ds.back.reference & 255;
    }
    auto* cb = info.pColorBlendState;
    if (count && cb) {
        if (cb->logicOpEnable && uint32_t(cb->logicOp) > VK_LOGIC_OP_SET) return VK_ERROR_INITIALIZATION_FAILED;
        if (cb->logicOpEnable) options.logicOp = cb->logicOp;
        std::copy_n(cb->blendConstants, 4, out.raster.blendConstants.begin());
    }
    const auto* enabled = count && cb ? Find<VkPipelineColorWriteCreateInfoEXT>(
        cb->pNext, VK_STRUCTURE_TYPE_PIPELINE_COLOR_WRITE_CREATE_INFO_EXT) : nullptr;
    if (enabled && (enabled->attachmentCount != count || !enabled->pColorWriteEnables))
        return VK_ERROR_INITIALIZATION_FAILED;
    for (uint32_t i = 0; i < count; ++i) {
        if (colors[i] == VK_FORMAT_UNDEFINED) continue;
        const auto& f = Format(colors[i]);
        if (!f.pixel || f.depth() || f.stencil() || f.compressed()) return VK_ERROR_FORMAT_NOT_SUPPORTED;
        options.colorMask |= 1u << i;
        auto* dst = desc.colorAttachments[i];
        dst.pixelFormat = f.pixel;
        if (!hasFragment || (enabled && !enabled->pColorWriteEnables[i])) {
            dst.writeMask = MTLColorWriteMaskNone;
            continue;
        }
        if (!cb || !cb->pAttachments || i >= cb->attachmentCount) return VK_ERROR_INITIALIZATION_FAILED;
        if (!Blend(cb->pAttachments[i], dst)) return VK_ERROR_FEATURE_NOT_PRESENT;
        options.logicFormats[i] = f.pixel;
        if (cb->logicOpEnable) dst.blendingEnabled = NO;
    }
    return VK_SUCCESS;
}

bool CopyLayout(PipelineLayout& dst, VkPipelineLayout handle) {
    const auto* src = From<PipelineLayout>(handle);
    if (!src || src->setCount > MaxSets || src->pushBytes > MaxPushConstants) return false;
    dst = *src;
    return true;
}

template <class P>
void Publish(P& out, P&& built) {
    auto layout = std::move(built.layout);
    out = std::move(built);
    out.layout = std::move(layout);
}

VkResult Compile(Device& device, PipelineCache* cache, const VkPipelineShaderStageCreateInfo& stage,
                 const PipelineLayout& layout, const ShaderCompiler::Options& options,
                 std::shared_ptr<const Function>& out) {
    std::string error;
    out = device.shaders->Compile(stage, layout, options, error, cache);
    if (!out || !out->mtl)
        return Fail(VK_ERROR_INVALID_SHADER_NV, "stage %u: %s", uint32_t(stage.stage), error.c_str());
    if (out->mtl.device != device.mtl) return VK_ERROR_INITIALIZATION_FAILED;
    if (cache) cache->programs.Keep(out->program);
    return VK_SUCCESS;
}

id<MTLRenderPipelineState> RenderState(id<MTLDevice> gpu, PipelineCache* cache,
                                       MTLRenderPipelineDescriptor* desc, NSError** error) {
    if (auto archives = cache ? cache->Readers() : nil) {
        desc.binaryArchives = archives;
        auto hit = [gpu newRenderPipelineStateWithDescriptor:desc options:MTLPipelineOptionFailOnBinaryArchiveMiss
                                                 reflection:nil error:nil];
        desc.binaryArchives = nil;
        if (hit) {
            ++cache->renderHits;
            return hit;
        }
    }
    if (SinglePipeline) {
        auto state = [gpu newRenderPipelineStateWithDescriptor:desc error:error];
        if (state && cache) cache->Record(desc);
        return state;
    }
    __block id<MTLRenderPipelineState> state = nil;
    __block NSError* failure = nil;
    auto ready = dispatch_semaphore_create(0);
    [gpu newRenderPipelineStateWithDescriptor:desc completionHandler:^(id<MTLRenderPipelineState> value, NSError* err) {
        state = value;
        failure = err;
        dispatch_semaphore_signal(ready);
    }];
    dispatch_semaphore_wait(ready, DISPATCH_TIME_FOREVER);
    if (error) *error = failure;
    if (state && cache) cache->Record(desc);
    return state;
}

id<MTLComputePipelineState> ComputeState(id<MTLDevice> gpu, PipelineCache* cache,
                                         MTLComputePipelineDescriptor* desc, NSError** error) {
    if (auto archives = cache ? cache->Readers() : nil) {
        desc.binaryArchives = archives;
        auto hit = [gpu newComputePipelineStateWithDescriptor:desc options:MTLPipelineOptionFailOnBinaryArchiveMiss
                                                  reflection:nil error:nil];
        desc.binaryArchives = nil;
        if (hit) {
            ++cache->computeHits;
            return hit;
        }
    }
    if (SinglePipeline) {
        auto state = [gpu newComputePipelineStateWithDescriptor:desc options:MTLPipelineOptionNone
                                                     reflection:nil error:error];
        if (state && cache) cache->Record(desc);
        return state;
    }
    __block id<MTLComputePipelineState> state = nil;
    __block NSError* failure = nil;
    auto ready = dispatch_semaphore_create(0);
    [gpu newComputePipelineStateWithDescriptor:desc options:MTLPipelineOptionNone
                            completionHandler:^(id<MTLComputePipelineState> value, MTLComputePipelineReflection*, NSError* err) {
        state = value;
        failure = err;
        dispatch_semaphore_signal(ready);
    }];
    dispatch_semaphore_wait(ready, DISPATCH_TIME_FOREVER);
    if (error) *error = failure;
    if (state && cache) cache->Record(desc);
    return state;
}

id<MTLComputePipelineState> PatchIndexKernel(Device& device, PipelineCache* cache, NSError** error) {
    std::scoped_lock lock(device.patchMutex);
    if (!device.patchIndices || !device.patchCommands || !device.patchInstances) {
        NSString* source = @R"(
#include <metal_stdlib>
using namespace metal;
kernel void patchCommands(device const uint* draw [[buffer(0)]], device uint4* out [[buffer(1)]],
                          constant uint4& limits [[buffer(2)]], constant uint4& offsets [[buffer(3)]],
                          device atomic_uint* fault [[buffer(4)]]) {
    uint points = limits.x, width = limits.y, patches = draw[0] / points, instances = draw[1];
    uint first = draw[2], base = width ? draw[3] : first, start = draw[width ? 4 : 3];
    if (patches && instances && (instances > limits.w || patches > limits.z / instances ||
        (width && (first > offsets.z || patches * points > offsets.z - first)))) {
        atomic_store_explicit(fault, 1u, memory_order_relaxed);
        patches = 0;
    }
    if (!instances) patches = 0;
    if (!patches) instances = 0;
    out[0] = uint4(base, width, offsets.x + width * first, 0);
    out[1] = uint4(base, start, offsets.y, start);
    out[2] = uint4(points, patches, limits.z, 0);
    out[3] = uint4(patches, 1, 1, 0);
    out[4] = uint4(patches, instances, 1, 0);
    out[5] = uint4(patches, instances, 0, 0);
    out[6] = uint4(0, 0, 0, points * patches);
    out[7] = uint4(max(instances, 1u), 1, 0, 0);
}
kernel void patchInstances(device const uchar* src [[buffer(0)]], device uchar* dst [[buffer(1)]],
                           device const uint4* header [[buffer(2)]], constant uint4& layout [[buffer(3)]],
                           constant ulong& bytes [[buffer(4)]], uint2 id [[thread_position_in_grid]]) {
    if (id.y >= header[5].y) return;
    ulong row = ulong(header[1].y) + (layout.z ? id.y / layout.z : 0u);
    ulong at = row * layout.x + id.x;
    dst[id.y * layout.y + id.x] = at < bytes ? src[layout.w + at] : 0;
}
kernel void patchIndices(device const uchar* src [[buffer(0)]], device uint* dst [[buffer(1)]],
                         constant uint4& args [[buffer(2)]], uint i [[thread_position_in_grid]]) {
    uint index = i;
    ulong offset = args.z + ulong(i) * args.y;
    if (args.y == 1) index = src[offset];
    if (args.y == 2) index = *reinterpret_cast<device const ushort*>(src + offset);
    if (args.y == 4) index = *reinterpret_cast<device const uint*>(src + offset);
    dst[i] = index + args.x;
}
)";
        auto library = CompileLibrary(device.mtl, source, nil, error);
        if (!library) return nil;
        auto kernel = [&](NSString* name) {
            auto* desc = [MTLComputePipelineDescriptor new];
            desc.computeFunction = [library newFunctionWithName:name];
            return ComputeState(device.mtl, cache, desc, error);
        };
        device.patchIndices = kernel(@"patchIndices");
        if (!device.patchIndices) return nil;
        device.patchCommands = kernel(@"patchCommands");
        if (!device.patchCommands) return nil;
        device.patchInstances = kernel(@"patchInstances");
        if (!device.patchInstances) return nil;
    }
    return device.patchIndices;
}

bool IndependentPatches(const VkGraphicsPipelineCreateInfo& info, const PipelineLayout& layout, bool& pack) {
    for (uint32_t s = 0; s < layout.setCount; ++s) {
        for (const auto& binding : layout.sets[s].bindings) {
            if (!binding.count) continue;
            switch (binding.type) {
            case VK_DESCRIPTOR_TYPE_SAMPLER:
            case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
            case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
            case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
            case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: break;
            default: return false;
            }
        }
    }
    for (uint32_t i = 0; i < info.stageCount; ++i) {
        const auto& stage = info.pStages[i];
        const auto* module = From<ShaderModule>(stage.module);
        if (!module) return false;
        const auto& code = module->code;
        uint32_t entry = 0, function = 0, blocks = 0;
        for (size_t j = 5; j < code.size();) {
            const auto words = code[j] >> spv::WordCountShift;
            if (!words || words > code.size() - j) return false;
            const auto op = code[j] & spv::OpCodeMask;
            if (op == spv::OpCapability && words >= 2 && code[j + 1] == spv::CapabilityPhysicalStorageBufferAddresses)
                return false;
            if (stage.stage == VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT) {
                if (op == spv::OpEntryPoint && words >= 3) {
                    if (entry) pack = false;
                    entry = code[j + 2];
                }
                if (op == spv::OpFunction && words >= 3) {
                    function = code[j + 2];
                    blocks = 0;
                }
                if (op == spv::OpLabel) ++blocks;
                if (op == spv::OpControlBarrier && (!entry || entry != function || blocks != 1)) pack = false;
                if (op == spv::OpCapability && words >= 2 && code[j + 1] >= spv::CapabilityGroupNonUniform &&
                    code[j + 1] <= spv::CapabilityGroupNonUniformQuad) pack = false;
                if (op == spv::OpTypePointer && words >= 4 && code[j + 2] == spv::StorageClassWorkgroup) pack = false;
            }
            j += words;
        }
    }
    return true;
}

VkResult BuildPatches(Device& device, PipelineCache* cache, const VkGraphicsPipelineCreateInfo& info,
                      const VkPipelineShaderStageCreateInfo& vs, const VkPipelineShaderStageCreateInfo& tc,
                      const VkPipelineShaderStageCreateInfo& te, GraphicsPipeline& built,
                      MTLRenderPipelineDescriptor* desc, ShaderCompiler::Options options) {
    const auto* tess = info.pTessellationState;
    if (!tess || !tess->patchControlPoints || tess->patchControlPoints > 32 || !tc.module || !te.module ||
        !tc.pName || !te.pName || !desc.rasterizationEnabled)
        return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "unsupported patch configuration");
    built.patches = std::make_shared<PatchPipeline>();
    auto& p = *built.patches;
    p.inputs = tess->patchControlPoints;
    std::string error;
    if (!PatchModes(tc, te, p.domain, error))
        return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "tessellation: %s", error.c_str());
    options.domain = p.domain;
    if (auto r = Compile(device, cache, vs, built.layout, options, p.vertex); r != VK_SUCCESS) return r;
    options.previous = p.vertex.get();
    if (auto r = Compile(device, cache, tc, built.layout, options, p.control); r != VK_SUCCESS) return r;
    options.previous = p.control.get();
    if (auto r = Compile(device, cache, te, built.layout, options, built.vertex); r != VK_SUCCESS) return r;
    auto* fetch = [MTLComputePipelineDescriptor new];
    fetch.computeFunction = p.vertex->mtl;
    if (auto* vd = desc.vertexDescriptor) {
        auto* input = [MTLStageInputOutputDescriptor stageInputOutputDescriptor];
        input.indexType = MTLIndexTypeUInt32;
        input.indexBufferIndex = Slot::PatchIndices;
        const auto& vi = *info.pVertexInputState;
        for (uint32_t i = 0; i < vi.vertexAttributeDescriptionCount; ++i) {
            const auto& a = vi.pVertexAttributeDescriptions[i];
            if (built.bindings[a.binding].instanced) {
                auto& stride = p.instanceStrides[a.binding];
                stride = std::max(stride, (a.offset + Format(a.format).blockBytes + 3u) & ~3u);
            }
        }
        for (uint32_t i = 0; i < 31; ++i) {
            auto* a = vd.attributes[i];
            if (a.format == MTLVertexFormatInvalid) continue;
            auto* attr = input.attributes[i];
            attr.format = MTLAttributeFormat(a.format);
            attr.bufferIndex = a.bufferIndex;
            attr.offset = a.offset;
            auto* layout = input.layouts[a.bufferIndex];
            auto* original = vd.layouts[a.bufferIndex];
            const auto stride = p.instanceStrides[a.bufferIndex - Slot::Vertex0];
            layout.stride = stride ? stride : original.stride;
            layout.stepFunction = stride ? MTLStepFunctionThreadPositionInGridY :
                original.stepFunction == MTLVertexStepFunctionPerVertex ? MTLStepFunctionThreadPositionInGridXIndexed : MTLStepFunctionConstant;
            layout.stepRate = layout.stepFunction == MTLStepFunctionConstant ? 0 : 1;
        }
        fetch.stageInputDescriptor = input;
        desc.vertexDescriptor = nil;
    }
    NSError* e = nil;
    CompilerTurn turn;
    p.indices = PatchIndexKernel(device, cache, &e);
    if (p.indices) p.fetch = ComputeState(device.mtl, cache, fetch, &e);
    if (p.fetch) {
        auto hull = [MTLComputePipelineDescriptor new];
        hull.computeFunction = p.control->mtl;
        p.hull = ComputeState(device.mtl, cache, hull, &e);
    }
    if (!p.hull) return Fail(VK_ERROR_INITIALIZATION_FAILED, "patch kernels: %s", e.localizedDescription.UTF8String);
    if (p.domain.points > p.hull.maxTotalThreadsPerThreadgroup)
        return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "too many patch output points");
    bool pack = true;
    p.batchable = IndependentPatches(info, built.layout, pack);
    const auto width = std::min(p.hull.threadExecutionWidth, p.hull.maxTotalThreadsPerThreadgroup);
    const auto perGroup = p.batchable && pack ? std::max<NSUInteger>(1, width / p.domain.points) : 1;
    p.controlThreads = perGroup * p.domain.points;
    desc.tessellationPartitionMode = p.domain.partition;
    desc.maxTessellationFactor = 64;
    desc.tessellationFactorFormat = MTLTessellationFactorFormatHalf;
    desc.tessellationFactorStepFunction = MTLTessellationFactorStepFunctionPerPatchAndPerInstance;
    desc.tessellationControlPointIndexType = MTLTessellationControlPointIndexTypeNone;
    const auto* origin = Find<VkPipelineTessellationDomainOriginStateCreateInfo>(
        tess->pNext, VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO);
    const bool lowerLeft = origin && origin->domainOrigin == VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT;
    desc.tessellationOutputWindingOrder = p.domain.clockwise != lowerLeft ? MTLWindingCounterClockwise : MTLWindingClockwise;
    return VK_SUCCESS;
}

}

uint64_t DepthStencilKey::pack() const noexcept {
    return depthTest | (depthWrite << 1) | (depthCompare << 2) | (stencilTest << 5) |
           (PackFace(front) << 6) | (PackFace(back) << 34);
}

id<MTLDepthStencilState> DepthStencil(Device& device, const DepthStencilKey& key) {
    const auto packed = key.pack();
    std::scoped_lock lock{device.depthMutex};
    if (auto it = device.depthStates.find(packed); it != device.depthStates.end()) return it->second;
    @autoreleasepool {
        auto* desc = [MTLDepthStencilDescriptor new];
        desc.depthCompareFunction = key.depthTest ? MTLCompareFunction(key.depthCompare) : MTLCompareFunctionAlways;
        desc.depthWriteEnabled = key.depthTest && key.depthWrite;
        if (key.stencilTest) {
            desc.frontFaceStencil = Stencil(key.front);
            desc.backFaceStencil = Stencil(key.back);
        }
        auto state = [device.mtl newDepthStencilStateWithDescriptor:desc];
        if (state) device.depthStates.emplace(packed, state);
        return state;
    }
}

VkResult BuildGraphics(Device& device, PipelineCache* cache, const VkGraphicsPipelineCreateInfo& info,
                       GraphicsPipeline& out) try {
    @autoreleasepool {
        if (!device.mtl || !device.shaders || !info.pStages || !info.stageCount ||
            (cache && cache->device && cache->device != &device)) return VK_ERROR_INITIALIZATION_FAILED;
        if (info.flags & VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT)
            return VK_PIPELINE_COMPILE_REQUIRED;
        const VkPipelineShaderStageCreateInfo *vs = nullptr, *fs = nullptr, *tc = nullptr, *te = nullptr;
        for (uint32_t i = 0; i < info.stageCount; ++i) {
            const auto* stage = &info.pStages[i];
            if (stage->stage == VK_SHADER_STAGE_VERTEX_BIT && !vs) vs = stage;
            else if (stage->stage == VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT && !tc) tc = stage;
            else if (stage->stage == VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT && !te) te = stage;
            else if (stage->stage == VK_SHADER_STAGE_FRAGMENT_BIT && !fs) fs = stage;
            else return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "graphics stage %u", uint32_t(stage->stage));
        }
        GraphicsPipeline built;
        if (!vs || !CopyLayout(built.layout, info.layout)) return VK_ERROR_INITIALIZATION_FAILED;
        built.bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        auto* desc = [MTLRenderPipelineDescriptor new];
        if (auto r = Dynamic(info.pDynamicState, built); r != VK_SUCCESS) return r;
        if (auto r = Raster(info, built, desc); r != VK_SUCCESS) return r;
        if (auto r = VertexInput(info.pVertexInputState, built, desc); r != VK_SUCCESS) return r;
        ShaderCompiler::Options options;
        options.pointTopology = built.raster.primitive == MTLPrimitiveTypePoint;
        options.disableRasterization = !desc.rasterizationEnabled;
        if (desc.rasterizationEnabled) {
            if (auto r = Targets(info, desc, options, built, fs != nullptr); r != VK_SUCCESS) return r;
            if (![device.mtl supportsTextureSampleCount:options.samples]) return VK_ERROR_FEATURE_NOT_PRESENT;
        } else {
            options.colorMask = 0;
        }
        if (tc || te || built.raster.topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST) {
            if (!tc || !te || built.raster.topology != VK_PRIMITIVE_TOPOLOGY_PATCH_LIST)
                return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "patch list requires both tessellation stages");
            if (auto r = BuildPatches(device, cache, info, *vs, *tc, *te, built, desc, options); r != VK_SUCCESS) return r;
        } else if (SinglePipeline && fs && desc.rasterizationEnabled) {
            VkResult results[2]{};
            auto run = [&](size_t i) {
                @autoreleasepool {
                    const bool previous = SinglePipeline;
                    SinglePipeline = true;
                    try {
                        results[i] = Compile(device, cache, i ? *fs : *vs, built.layout, options,
                                             i ? built.fragment : built.vertex);
                    } catch (const std::bad_alloc&) {
                        results[i] = VK_ERROR_OUT_OF_HOST_MEMORY;
                    } catch (...) {
                        results[i] = VK_ERROR_INITIALIZATION_FAILED;
                    }
                    SinglePipeline = previous;
                }
            };
            dispatch_apply(2, DISPATCH_APPLY_AUTO, ^(size_t i) { run(i); });
            for (auto r : results) if (r != VK_SUCCESS) return r;
        } else if (auto r = Compile(device, cache, *vs, built.layout, options, built.vertex); r != VK_SUCCESS) return r;
        desc.vertexFunction = built.vertex->mtl;
        built.vertexSets = built.vertex->setMask;
        if (fs && desc.rasterizationEnabled && !built.fragment) {
            if (auto r = Compile(device, cache, *fs, built.layout, options, built.fragment); r != VK_SUCCESS) return r;
        }
        if (built.fragment) {
            desc.fragmentFunction = built.fragment->mtl;
            built.fragmentSets = built.fragment->setMask;
        }
        NSError* error = nil;
        {
            CompilerTurn turn;
            built.state = RenderState(device.mtl, cache, desc, &error);
        }
        if (!built.state)
            return Fail(VK_ERROR_INITIALIZATION_FAILED, "render pipeline: %s", error.localizedDescription.UTF8String);
        Publish(out, std::move(built));
        return VK_SUCCESS;
    }
} catch (const std::bad_alloc&) {
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

VkResult BuildCompute(Device& device, PipelineCache* cache, const VkComputePipelineCreateInfo& info,
                      ComputePipeline& out) try {
    @autoreleasepool {
        if (!device.mtl || !device.shaders || info.stage.stage != VK_SHADER_STAGE_COMPUTE_BIT ||
            (cache && cache->device && cache->device != &device)) return VK_ERROR_INITIALIZATION_FAILED;
        if (info.flags & VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT)
            return VK_PIPELINE_COMPILE_REQUIRED;
        ComputePipeline built;
        if (!CopyLayout(built.layout, info.layout)) return VK_ERROR_INITIALIZATION_FAILED;
        built.bindPoint = VK_PIPELINE_BIND_POINT_COMPUTE;
        if (auto r = Compile(device, cache, info.stage, built.layout, {}, built.function); r != VK_SUCCESS) return r;
        auto* desc = [MTLComputePipelineDescriptor new];
        desc.computeFunction = built.function->mtl;
        NSError* error = nil;
        if (SinglePipeline) {
            built.state = ComputeState(device.mtl, cache, desc, &error);
        } else {
            CompilerTurn turn;
            built.state = ComputeState(device.mtl, cache, desc, &error);
        }
        if (!built.state)
            return Fail(VK_ERROR_INITIALIZATION_FAILED, "compute pipeline: %s", error.localizedDescription.UTF8String);
        const auto local = built.function->localSize;
        const auto limit = device.mtl.maxThreadsPerThreadgroup;
        if (!local.width || !local.height || !local.depth || local.width > limit.width ||
            local.height > limit.height || local.depth > limit.depth ||
            local.width * local.height * local.depth > built.state.maxTotalThreadsPerThreadgroup)
            return VK_ERROR_FEATURE_NOT_PRESENT;
        Publish(out, std::move(built));
        return VK_SUCCESS;
    }
} catch (const std::bad_alloc&) {
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

}
