// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "command.h"
#include "entries.h"

#include <TargetConditionals.h>
#include <algorithm>
#include <bit>
#include <cstring>

namespace nwvk {
namespace {

constexpr MTLStages AllStages = MTLStageVertex | MTLStageFragment | MTLStageDispatch | MTLStageBlit;
constexpr MTLStages StageBit[] = {MTLStageVertex, MTLStageFragment, MTLStageDispatch, MTLStageBlit};

constexpr MTLStages TransferStages = MTLStageBlit | MTLStageFragment | MTLStageDispatch;

MTLStages Stages(VkPipelineStageFlags2 flags, bool source) {
    if (flags & VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT) return AllStages;
    MTLStages out = 0;
    if (flags & (source ? VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT : VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT)) return AllStages;
    constexpr VkPipelineStageFlags2 vertex =
        VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT |
        VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT |
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_TESSELLATION_CONTROL_SHADER_BIT |
        VK_PIPELINE_STAGE_2_TESSELLATION_EVALUATION_SHADER_BIT | VK_PIPELINE_STAGE_2_GEOMETRY_SHADER_BIT |
        VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;
    constexpr VkPipelineStageFlags2 fragment =
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;
    constexpr VkPipelineStageFlags2 compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
    constexpr VkPipelineStageFlags2 transfer =
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_RESOLVE_BIT |
        VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT;
    if (flags & vertex) out |= MTLStageVertex;
    if (flags & fragment) out |= MTLStageFragment;
    if (flags & compute) out |= MTLStageDispatch;
    if (flags & transfer) out |= TransferStages;
    return out;
}

MTLIndexType IndexType(VkIndexType type) { return type == VK_INDEX_TYPE_UINT32 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16; }
NSUInteger IndexBytes(VkIndexType type) { return type == VK_INDEX_TYPE_UINT32 ? 4 : 2; }

MTLPrimitiveType Primitive(VkPrimitiveTopology topology) {
    switch (topology) {
    case VK_PRIMITIVE_TOPOLOGY_POINT_LIST: return MTLPrimitiveTypePoint;
    case VK_PRIMITIVE_TOPOLOGY_LINE_LIST: return MTLPrimitiveTypeLine;
    case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP: return MTLPrimitiveTypeLineStrip;
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: return MTLPrimitiveTypeTriangleStrip;
    default: return MTLPrimitiveTypeTriangle;
    }
}

NSUInteger PushLength(const PipelineLayout& layout) { return std::min<NSUInteger>((layout.pushBytes + 15) & ~15u, MaxPushConstants); }

VkExtent3D LevelExtent(const Image& image, uint32_t level) {
    return {std::max(image.extent.width >> level, 1u), std::max(image.extent.height >> level, 1u),
            std::max(image.extent.depth >> level, 1u)};
}

uint32_t Layers(const Image& image, uint32_t base, uint32_t count) {
    return count == VK_REMAINING_ARRAY_LAYERS ? image.layers - base : count;
}

MTLClearColor ClearColor(const FormatInfo& format, const VkClearColorValue& v) {
    switch (format.pixel) {
    case MTLPixelFormatR8Uint: case MTLPixelFormatRG8Uint: case MTLPixelFormatRGBA8Uint: case MTLPixelFormatR16Uint:
    case MTLPixelFormatRG16Uint: case MTLPixelFormatRGBA16Uint: case MTLPixelFormatR32Uint: case MTLPixelFormatRG32Uint:
    case MTLPixelFormatRGBA32Uint: case MTLPixelFormatRGB10A2Uint:
        return MTLClearColorMake(v.uint32[0], v.uint32[1], v.uint32[2], v.uint32[3]);
    case MTLPixelFormatR8Sint: case MTLPixelFormatRG8Sint: case MTLPixelFormatRGBA8Sint: case MTLPixelFormatR16Sint:
    case MTLPixelFormatRG16Sint: case MTLPixelFormatRGBA16Sint: case MTLPixelFormatR32Sint: case MTLPixelFormatRG32Sint:
    case MTLPixelFormatRGBA32Sint:
        return MTLClearColorMake(v.int32[0], v.int32[1], v.int32[2], v.int32[3]);
    default: return MTLClearColorMake(v.float32[0], v.float32[1], v.float32[2], v.float32[3]);
    }
}

}

CommandBuffer::CommandBuffer(Device& device_) : device{device_}, uploads{device_} {}
CommandBuffer::~CommandBuffer() { Discard(); }

void CommandBuffer::Discard() {
    patchDraws.clear();
    patchUsed = 0;
    if (mtl) EndEncoder();
    mtl = nil;
    keep.clear();
    finishedQueries.clear();
    if (auto blocks = uploads.Detach(); !blocks.empty()) device.ReleaseUploads(std::move(blocks));
}

void CommandBuffer::Begin() {
    @autoreleasepool {
        Discard();
        mtl = [device.queue->mtl commandBufferWithUnretainedReferences];
        pending.fill(AllStages);
        pendingAttachments = {};
        current = {};
        renderSuspended = false;
        graphics = nullptr;
        computePipeline = nullptr;
        vertices = {};
        vertexBytes = {};
        patchStorage = {};
        patchCapacity = 0;
        patchFault = nil;
        graphicsSets = {};
        computeSets = {};
        indexBuffer = nil;
        pushBytes = 0;
        query = {};
        encoders = 0;
        firstUses.Reset();
        InvalidateEncoderState();
    }
}

void CommandBuffer::End() {
    @autoreleasepool { EndEncoder(); }
}

id<MTLCommandBuffer> CommandBuffer::Take(uint64_t submission, std::vector<id<MTLBuffer>>& outUploads, std::vector<id>& outKeep) {
    for (auto& [queryPool, index] : finishedQueries) queryPool->ready[index].store(submission, std::memory_order_release);
    finishedQueries.clear();
    auto blocks = uploads.Detach();
    outUploads.insert(outUploads.end(), blocks.begin(), blocks.end());
    outKeep.insert(outKeep.end(), keep.begin(), keep.end());
    keep.clear();
    return std::exchange(mtl, nil);
}

void CommandBuffer::InvalidateEncoderState() {
    dirty = DirtyAll;
    dirtyVertex = ~0u;
    dirtySets = dirtyComputeSets = ~0u;
    dirtyCompute = dirtyComputePush = true;
    encodedVertex.fill(nil);
    encodedFragment.fill(nil);
    encodedCompute.fill(nil);
    query.dirty = query.active;
}

void CommandBuffer::FoldAttachmentBarriers() {
    for (uint32_t s = 0; s < StageCount; ++s) pending[s] |= std::exchange(pendingAttachments[s], MTLStages{0});
}

bool CommandBuffer::ReadsTargets() const {
    const DepthStencilKey key = EffectiveDepth();
    const bool writesDepth = targets.depthWritten || (key.depthTest && key.depthWrite) ||
                             (key.stencilTest && (key.front.writeMask || key.back.writeMask));
    const auto conflicts = [&](const Image* image) {
        if (writesDepth && targets.depth && targets.depth->image == image) return true;
        return std::ranges::any_of(targets.colors, [&](const ImageView* view) { return view && view->image == image; });
    };
    for (uint32_t set = 0; set < graphics->layout.setCount; ++set) {
        if (!graphicsSets.images[set]) continue;
        for (const Image* image : *graphicsSets.images[set])
            if (image && conflicts(image)) return true;
    }
    return false;
}

DepthStencilKey CommandBuffer::EffectiveDepth() const {
    const uint32_t dynamic = graphics->dynamic;
    DepthStencilKey key = graphics->depthStencil;
    if (dynamic & DynDepthTest) key.depthTest = depthStencil.depthTest;
    if (dynamic & DynDepthWrite) key.depthWrite = depthStencil.depthWrite;
    if (dynamic & DynDepthCompare) key.depthCompare = depthStencil.depthCompare;
    if (dynamic & DynStencilTest) key.stencilTest = depthStencil.stencilTest;
    const auto face = [&](DepthStencilKey::Face& out, const DepthStencilKey::Face& in) {
        if (dynamic & DynStencilOp) {
            out.fail = in.fail;
            out.pass = in.pass;
            out.depthFail = in.depthFail;
            out.compare = in.compare;
        }
        if (dynamic & DynStencilCompareMask) out.readMask = in.readMask;
        if (dynamic & DynStencilWriteMask) out.writeMask = in.writeMask;
    };
    face(key.front, depthStencil.front);
    face(key.back, depthStencil.back);
    return key;
}

void CommandBuffer::Barrier(VkPipelineStageFlags2 source, VkPipelineStageFlags2 destination, bool attachmentsOnly) {
    MTLStages after = Stages(source, true);
    if (!after) return;
    if (attachmentsOnly && renderSuspended) {
        const MTLStages before = Stages(destination, false);
        for (uint32_t s = 0; s < StageCount; ++s)
            if (before & StageBit[s]) pendingAttachments[s] |= after;
        return;
    }
#if !TARGET_OS_SIMULATOR
    if (render && current.active && !renderSuspended && !renderContinued && source == VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT) {
        const MTLStages before = Stages(destination, false);
        if (!(before & ~(MTLStageVertex | MTLStageFragment))) {
            [render memoryBarrierWithScope:MTLBarrierScopeBuffers
                               afterStages:MTLRenderStageVertex
                              beforeStages:before & MTLStageVertex ? MTLRenderStageVertex : MTLRenderStageFragment];
            return;
        }
    }
#endif
    FoldAttachmentBarriers();
    for (uint32_t s = 0; s < StageCount; ++s)
        if (after & StageBit[s]) after |= pending[s];
    const MTLStages before = Stages(destination, false);
    for (uint32_t s = 0; s < StageCount; ++s)
        if (before & StageBit[s]) pending[s] |= after;
}

void CommandBuffer::EndEncoder() {
    FoldAttachmentBarriers();
    if (render) {
        const bool final = !current.active || renderSuspended;
        for (uint32_t i = 0; i < targets.colors.size(); ++i) {
            if (!targets.colors[i]) continue;
            const bool resolves = i < targets.resolves.size() && targets.resolves[i];
            MTLStoreAction action = MTLStoreActionStore;
            if (final && resolves)
                action = targets.colorStore[i] == MTLStoreActionStore ? MTLStoreActionStoreAndMultisampleResolve : MTLStoreActionMultisampleResolve;
            else if (final) action = targets.colorStore[i];
            [render setColorStoreAction:action atIndex:i];
        }
        if (targets.depth) {
            const auto pick = [&](MTLStoreAction wanted) {
                if (!final || targets.depthResolvePass) return MTLStoreActionStore;
                return targets.depthResolve ? MTLStoreActionMultisampleResolve : wanted;
            };
            if (targets.formats.depth != MTLPixelFormatInvalid) [render setDepthStoreAction:pick(targets.depthStore)];
            if (targets.formats.stencil != MTLPixelFormatInvalid) [render setStencilStoreAction:pick(targets.stencilStore)];
        }
        [render endEncoding];
        render = nil;
        renderSuspended = false;
        if (final && targets.depthResolvePass) ResolveDepth(std::exchange(targets, {}));
    }
    if (compute) {
        [compute endEncoding];
        compute = nil;
    }
    if (blit) {
        [blit endEncoding];
        blit = nil;
    }
}

void CommandBuffer::ResolveDepth(const Targets& finished) {
    const ImageView& source = *finished.depth;
    const ImageView& target = *finished.depthResolve;
    VkImageAspectFlags aspects = 0;
    if (source.info->depth() && finished.depthMode) aspects |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if (source.info->stencil() && finished.stencilMode) aspects |= VK_IMAGE_ASPECT_STENCIL_BIT;
    if (!aspects) return;
    const float width = float(finished.extent.width), height = float(finished.extent.height);
    for (uint32_t layer = 0; layer < finished.layers; ++layer) {
        MTLRenderPassDescriptor* d = [MTLRenderPassDescriptor new];
        MetaPipelines::Attachments formats;
        const auto fill = [&](MTLRenderPassAttachmentDescriptor* a) {
            a.texture = target.attachment;
            a.level = target.level;
            a.slice = target.slice + layer;
            a.loadAction = MTLLoadActionLoad;
            a.storeAction = MTLStoreActionStore;
        };
        if (target.info->depth()) {
            fill(d.depthAttachment);
            formats.depth = target.attachment.pixelFormat;
        }
        if (target.info->stencil()) {
            fill(d.stencilAttachment);
            formats.stencil = target.attachment.pixelFormat;
        }
        id<MTLRenderCommandEncoder> encoder = [mtl renderCommandEncoderWithDescriptor:d];
        ++encoders;
        [encoder barrierAfterQueueStages:MTLStageFragment beforeStages:MTLStageFragment];
        const MetaPipelines::BlitRegion region{.srcX0 = 0, .srcY0 = 0, .srcX1 = width, .srcY1 = height, .srcDepth = 0, .srcLevel = 0,
                                               .srcSlice = source.slice + layer, .dstX0 = 0, .dstY0 = 0, .dstX1 = width, .dstY1 = height};
        if (!device.meta->ResolveDepthStencil(encoder, formats, source.attachment, aspects,
                                              finished.depthMode ? finished.depthMode : VK_RESOLVE_MODE_SAMPLE_ZERO_BIT, region))
            Log("depth resolve failed");
        [encoder endEncoding];
    }
    InvalidateEncoderState();
}

namespace {

CommandBuffer::Use Place(id<MTLResource> resource, uint64_t offset, uint64_t size, bool write) {
    const id<MTLHeap> heap = resource.heap;
    if (!heap) return {(__bridge const void*)resource, offset, offset + size, write};
    const uint64_t first = resource.heapOffset + offset;
    return {(__bridge const void*)heap, first, first + size, write};
}

CommandBuffer::Use Place(id<MTLTexture> texture, bool write) {
    if (const id<MTLBuffer> buffer = texture.buffer) return Place(buffer, 0, buffer.length, write);
    return Place(texture, 0, std::max<uint64_t>(texture.allocatedSize, 1), write);
}

}

CommandBuffer::Use CommandBuffer::Reads(id<MTLBuffer> buffer, NSUInteger offset, NSUInteger size) { return Place(buffer, offset, size, false); }
CommandBuffer::Use CommandBuffer::Writes(id<MTLBuffer> buffer, NSUInteger offset, NSUInteger size) { return Place(buffer, offset, size, true); }
CommandBuffer::Use CommandBuffer::Reads(id<MTLTexture> texture) { return Place(texture, false); }
CommandBuffer::Use CommandBuffer::Writes(id<MTLTexture> texture) { return Place(texture, true); }

bool CommandBuffer::SplitsBlit(std::initializer_list<Use> uses) {
    static constexpr size_t MaxUses = 128;
    if (pending[Transfer] & MTLStageBlit) blitOrdered = blitUses.size();
    const auto depends = [&](const Use& use) {
        return std::any_of(blitUses.begin(), blitUses.begin() + blitOrdered, [&](const Use& earlier) {
            return (use.write || earlier.write) && use.store == earlier.store && use.first < earlier.end && earlier.first < use.end;
        });
    };
    return blitUses.size() + uses.size() > MaxUses || std::ranges::any_of(uses, depends);
}

bool CommandBuffer::CopiesInCompute(std::initializer_list<Use> uses, NSUInteger bytes) {
    static constexpr NSUInteger MaxBytes = 256 * 1024;
    if (bytes > MaxBytes || !(compute || (blit && SplitsBlit(uses)))) return false;
    return true;
}

id<MTLBlitCommandEncoder> CommandBuffer::OpenBlit(std::initializer_list<Use> uses) {
    if (blit && SplitsBlit(uses)) EndEncoder();
    if (!blit) {
        EndEncoder();
        blit = [mtl blitCommandEncoder];
        ++encoders;
        InvalidateEncoderState();
        blitUses.clear();
        blitOrdered = 0;
        blitWaits = 0;
    }
    blitUses.insert(blitUses.end(), uses);
    if (const auto after = TakePending(Transfer) & ~blitWaits) {
        [blit barrierAfterQueueStages:after beforeStages:MTLStageBlit];
        blitWaits |= after;
    }
    return blit;
}

id<MTLComputeCommandEncoder> CommandBuffer::OpenCompute() {
    if (!compute) {
        EndEncoder();
        compute = [mtl computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent];
        ++encoders;
        InvalidateEncoderState();
        if (const auto after = TakePending(Dispatch)) [compute barrierAfterQueueStages:after beforeStages:MTLStageDispatch];
    } else if (const auto after = TakePending(Dispatch)) {
        if (after & MTLStageDispatch) [compute memoryBarrierWithScope:MTLBarrierScopeBuffers | MTLBarrierScopeTextures];
        [compute barrierAfterQueueStages:after beforeStages:MTLStageDispatch];
    }
    return compute;
}

id<MTLRenderCommandEncoder> CommandBuffer::OpenTransferPass(MTLRenderPassDescriptor* descriptor) {
    EndEncoder();
    id<MTLRenderCommandEncoder> encoder = [mtl renderCommandEncoderWithDescriptor:descriptor];
    ++encoders;
    InvalidateEncoderState();
    const MTLStages after = TakePending(Fragment) | TakePending(Transfer) | TakePending(Vertex);
    if (after) [encoder barrierAfterQueueStages:after beforeStages:MTLStageVertex | MTLStageFragment];
    if (after) pending[Transfer] |= after;
    if (after) pending[Vertex] |= after, pending[Fragment] |= after;
    return encoder;
}

void CommandBuffer::BeginPass(const RenderPass& pass, const Framebuffer& framebuffer, VkRect2D area,
                              std::span<const VkClearValue> clears, std::span<const VkImageView> attachments) {
    const auto& incoming = pass.subpasses.front().incoming;
    if (incoming.source) Barrier(incoming.source, incoming.destination);
    current.pass = &pass;
    current.framebuffer = &framebuffer;
    current.views = framebuffer.views;
    if (!attachments.empty()) {
        current.views.clear();
        for (auto view : attachments) current.views.push_back(From<ImageView>(view));
    }
    current.clears.assign(clears.begin(), clears.end());
    current.clears.resize(pass.attachments.size());
    current.area = area;
    current.subpass = 0;
    current.active = true;
    current.started = false;
    current.pendingClears.assign(pass.attachments.size(), 0);
    for (size_t i = 0; i < pass.attachments.size(); ++i) {
        const auto& a = pass.attachments[i];
        const auto aspects = Format(a.format).aspects;
        if (a.discards && current.views[i]) DiscardContents(*current.views[i]->image, PartsOf(*current.views[i], aspects));
        if (aspects & VK_IMAGE_ASPECT_COLOR_BIT) {
            if (a.load == VK_ATTACHMENT_LOAD_OP_CLEAR) current.pendingClears[i] = VK_IMAGE_ASPECT_COLOR_BIT;
        } else {
            if ((aspects & VK_IMAGE_ASPECT_DEPTH_BIT) && a.load == VK_ATTACHMENT_LOAD_OP_CLEAR) current.pendingClears[i] |= VK_IMAGE_ASPECT_DEPTH_BIT;
            if ((aspects & VK_IMAGE_ASPECT_STENCIL_BIT) && a.stencilLoad == VK_ATTACHMENT_LOAD_OP_CLEAR) current.pendingClears[i] |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }
    }
}

bool CommandBuffer::SameTargets() const {
    const auto& subpass = current.pass->subpasses[current.subpass];
    if (!subpass.resolves.empty() || subpass.depthResolve != VK_ATTACHMENT_UNUSED || !targets.resolves.empty() || targets.depthResolve)
        return false;
    if (subpass.colors.size() != targets.colors.size() || current.framebuffer->extent.width != targets.extent.width ||
        current.framebuffer->extent.height != targets.extent.height || current.framebuffer->layers != targets.layers)
        return false;
    for (size_t i = 0; i < subpass.colors.size(); ++i) {
        ImageView* view = subpass.colors[i] == VK_ATTACHMENT_UNUSED ? nullptr : current.views[subpass.colors[i]];
        if (view != targets.colors[i]) return false;
    }
    const ImageView* depth = subpass.depth == VK_ATTACHMENT_UNUSED ? nullptr : current.views[subpass.depth];
    return depth == targets.depth &&
           std::ranges::all_of(current.pendingClears, [](auto aspects) { return aspects == 0; });
}

void CommandBuffer::NeedContents(const std::shared_ptr<Unwritten>& image, const PartRange& range, FirstUses::Reason reason) {
    const auto here = firstUses.Need(image, range, reason);
    if (here.empty()) return;
    EndEncoder();
    EncodeZero(device, mtl, *image->image, here);
    ++encoders;
    for (auto& stage : pending) stage |= MTLStageBlit | MTLStageFragment;
    InvalidateEncoderState();
}

void CommandBuffer::NeedSets(const BoundSets& bound, uint32_t count) {
    for (uint32_t set = 0; set < count; ++set) {
        if (!bound.uses[set] || bound.uses[set]->empty()) continue;
        for (const auto& use : *bound.uses[set])
            if (use.image->Open())
                NeedContents(use.image, use.range, use.storage ? FirstUses::Reason::Storage : FirstUses::Reason::Sampled);
    }
}

bool CommandBuffer::OpenRender() {
    if (!current.active || current.subpass >= current.pass->subpasses.size()) return false;
    const bool drew = (pending[Vertex] | pending[Fragment]) & (MTLStageVertex | MTLStageFragment);
    if (render) {
        const bool reusable = !drew && (!renderSuspended || SameTargets()) &&
                              (!(pendingAttachments[Vertex] | pendingAttachments[Fragment]) || (graphics && !ReadsTargets()));
        if (reusable) {
            renderSuspended = false;
            if (const auto after = TakePending(Vertex)) [render barrierAfterQueueStages:after beforeStages:MTLStageVertex];
            if (const auto after = TakePending(Fragment)) [render barrierAfterQueueStages:after beforeStages:MTLStageFragment];
            current.started = true;
            return true;
        }
    }
    EndEncoder();

    const auto& pass = *current.pass;
    const auto& subpass = pass.subpasses[current.subpass];
    targets = {};
    targets.extent = current.framebuffer->extent;
    targets.layers = std::max(current.framebuffer->layers, 1u);
    targets.formats.layered = targets.layers > 1;
    MTLRenderPassDescriptor* d = [MTLRenderPassDescriptor new];
    d.renderTargetWidth = targets.extent.width;
    d.renderTargetHeight = targets.extent.height;
    if (targets.layers > 1) d.renderTargetArrayLength = targets.layers;

    const bool fullArea = current.area.offset.x == 0 && current.area.offset.y == 0 &&
                          current.area.extent.width >= targets.extent.width && current.area.extent.height >= targets.extent.height;
    struct Deferred {
        VkImageAspectFlags aspects;
        uint32_t color, attachment;
    };
    std::vector<Deferred> deferred;
    const auto covers = [&](const ImageView& view) {
        const auto e = LevelExtent(*view.image, view.level);
        return fullArea && e.width == targets.extent.width && e.height == targets.extent.height;
    };
    const auto loadFor = [&](uint32_t attachment, VkImageAspectFlags aspect, VkAttachmentLoadOp op, uint32_t color) {
        auto& clears = current.pendingClears[attachment];
        const bool whole = covers(*current.views[attachment]);
        if (clears & aspect) {
            clears &= ~aspect;
            if (whole) return MTLLoadActionClear;
            deferred.push_back({aspect, color, attachment});
            return MTLLoadActionLoad;
        }
        return op == VK_ATTACHMENT_LOAD_OP_DONT_CARE && !current.started && whole ? MTLLoadActionDontCare : MTLLoadActionLoad;
    };
    const auto storeFor = [](VkAttachmentStoreOp op) {
        return op == VK_ATTACHMENT_STORE_OP_DONT_CARE ? MTLStoreActionDontCare : MTLStoreActionStore;
    };
    const auto startsEmpty = [&](const ImageView& view, VkImageAspectFlags aspect, VkAttachmentStoreOp store, MTLRenderPassAttachmentDescriptor* out) {
        if (!Open(*view.image)) return false;
        const auto& image = view.image->unwritten;
        const bool volume = view.image->type == VK_IMAGE_TYPE_3D;
        const PartRange range{aspect, view.level, 1, volume ? 0 : view.slice, volume ? 1 : targets.layers};
        bool empty = false;
        if (volume || !covers(view)) {
            NeedContents(image, range, FirstUses::Reason::Partial);
            return false;
        }
        if (out.loadAction != MTLLoadActionClear) {
            empty = out.loadAction == MTLLoadActionDontCare || firstUses.MayStartEmpty(image, range);
            if (empty) out.loadAction = MTLLoadActionClear;
            else NeedContents(image, range, FirstUses::Reason::Partial);
        }
        if (store != VK_ATTACHMENT_STORE_OP_DONT_CARE) firstUses.Fill(image, range);
        return empty;
    };
    const auto resolvesTo = [&](const ImageView& view, VkImageAspectFlags aspects) {
        const bool volume = view.image->type == VK_IMAGE_TYPE_3D;
        WriteContents(*view.image, {aspects, view.level, 1, volume ? 0 : view.slice, volume ? 1 : targets.layers}, !volume && covers(view));
    };

    targets.colors.resize(subpass.colors.size());
    if (!subpass.resolves.empty()) targets.resolves.resize(subpass.colors.size());
    for (uint32_t i = 0; i < subpass.colors.size() && i < MaxColors; ++i) {
        const uint32_t index = subpass.colors[i];
        if (index == VK_ATTACHMENT_UNUSED || !current.views[index]) continue;
        ImageView* view = current.views[index];
        const auto& a = pass.attachments[index];
        targets.colors[i] = view;
        targets.samples = a.samples;
        targets.formats.colors[i] = view->attachment.pixelFormat;
        targets.colorStore[i] = storeFor(a.store);
        auto* c = d.colorAttachments[i];
        c.texture = view->attachment;
        c.level = view->level;
        c.slice = view->slice;
        c.depthPlane = view->depthPlane;
        c.loadAction = loadFor(index, VK_IMAGE_ASPECT_COLOR_BIT, a.load, i);
        c.clearColor = ClearColor(*view->info, current.clears[index].color);
        if (startsEmpty(*view, VK_IMAGE_ASPECT_COLOR_BIT, a.store, c)) c.clearColor = MTLClearColorMake(0, 0, 0, 0);
        c.storeAction = MTLStoreActionUnknown;
        if (i < subpass.resolves.size() && subpass.resolves[i] != VK_ATTACHMENT_UNUSED && current.views[subpass.resolves[i]]) {
            ImageView* resolve = current.views[subpass.resolves[i]];
            targets.resolves[i] = resolve;
            resolvesTo(*resolve, VK_IMAGE_ASPECT_COLOR_BIT);
            c.resolveTexture = resolve->attachment;
            c.resolveLevel = resolve->level;
            c.resolveSlice = resolve->slice;
            c.resolveDepthPlane = resolve->depthPlane;
        }
    }
    if (subpass.depth != VK_ATTACHMENT_UNUSED && current.views[subpass.depth]) {
        ImageView* view = current.views[subpass.depth];
        const auto& a = pass.attachments[subpass.depth];
        const auto& info = *view->info;
        targets.depth = view;
        targets.samples = a.samples;
        targets.depthStore = storeFor(a.store);
        targets.stencilStore = storeFor(a.stencilStore);
        ImageView* resolve = subpass.depthResolve == VK_ATTACHMENT_UNUSED ? nullptr : current.views[subpass.depthResolve];
        targets.depthResolve = resolve;
        targets.depthMode = subpass.depthResolveMode;
        targets.stencilMode = subpass.stencilResolveMode;
        if (resolve)
            resolvesTo(*resolve, (subpass.depthResolveMode ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (subpass.stencilResolveMode ? VK_IMAGE_ASPECT_STENCIL_BIT : 0));
        targets.depthResolvePass = resolve && (a.store == VK_ATTACHMENT_STORE_OP_STORE || a.stencilStore == VK_ATTACHMENT_STORE_OP_STORE);
        const auto& clear = current.clears[subpass.depth].depthStencil;
        const auto fill = [&](MTLRenderPassAttachmentDescriptor* out) {
            out.texture = view->attachment;
            out.level = view->level;
            out.slice = view->slice;
            out.storeAction = MTLStoreActionUnknown;
            if (!resolve || targets.depthResolvePass) return;
            out.resolveTexture = resolve->attachment;
            out.resolveLevel = resolve->level;
            out.resolveSlice = resolve->slice;
        };
        if (info.depth()) {
            fill(d.depthAttachment);
            d.depthAttachment.loadAction = loadFor(subpass.depth, VK_IMAGE_ASPECT_DEPTH_BIT, a.load, 0);
            d.depthAttachment.clearDepth = startsEmpty(*view, VK_IMAGE_ASPECT_DEPTH_BIT, a.store, d.depthAttachment) ? 0.0 : clear.depth;
            d.depthAttachment.depthResolveFilter =
                subpass.depthResolveMode == VK_RESOLVE_MODE_MIN_BIT   ? MTLMultisampleDepthResolveFilterMin
                : subpass.depthResolveMode == VK_RESOLVE_MODE_MAX_BIT ? MTLMultisampleDepthResolveFilterMax
                                                                      : MTLMultisampleDepthResolveFilterSample0;
            targets.formats.depth = view->attachment.pixelFormat;
        }
        if (info.stencil()) {
            fill(d.stencilAttachment);
            d.stencilAttachment.loadAction = loadFor(subpass.depth, VK_IMAGE_ASPECT_STENCIL_BIT, a.stencilLoad, 0);
            d.stencilAttachment.clearStencil = startsEmpty(*view, VK_IMAGE_ASPECT_STENCIL_BIT, a.stencilStore, d.stencilAttachment) ? 0 : clear.stencil;
            targets.formats.stencil = view->attachment.pixelFormat;
        }
    }
    targets.depthWritten = d.depthAttachment.loadAction == MTLLoadActionClear || d.stencilAttachment.loadAction == MTLLoadActionClear;
    targets.formats.samples = targets.samples;
    const bool empty = !targets.depth && std::ranges::all_of(targets.colors, [](auto* view) { return !view; });
    if (empty) d.defaultRasterSampleCount = 1;
    if (query.active) lastVisibility = query.pool->results;
    if (lastVisibility) {
        d.visibilityResultBuffer = lastVisibility;
#if !TARGET_OS_SIMULATOR
        d.visibilityResultType = MTLVisibilityResultTypeAccumulate;
#endif
        targets.visibility = lastVisibility;
    }

    render = [mtl renderCommandEncoderWithDescriptor:d];
    ++encoders;
    if (!render) return false;
    InvalidateEncoderState();
    renderContinued = current.started && !(pending[Vertex] & pending[Fragment] & MTLStageVertex);
    if (const auto after = TakePending(Vertex)) [render barrierAfterQueueStages:after beforeStages:MTLStageVertex];
    if (const auto after = TakePending(Fragment)) [render barrierAfterQueueStages:after beforeStages:MTLStageFragment];
    current.started = true;
    for (const auto& clear : deferred)
        ClearRects(clear.aspects, clear.color, current.clears[clear.attachment], {current.area, 0, targets.layers});
    return true;
}

void CommandBuffer::EndPass() {
    FlushPatches();
    if (!current.active) return;
    const auto& subpass = current.pass->subpasses[current.subpass];
    const bool work = std::ranges::any_of(current.pendingClears, [](auto aspects) { return aspects != 0; }) || !subpass.resolves.empty() ||
                      subpass.depthResolve != VK_ATTACHMENT_UNUSED;
    if (!current.started && work) OpenRender();
    const bool mine = render && !renderSuspended && current.started;
    current.active = false;
    if (mine) renderSuspended = true;
    if (subpass.outgoing.source) Barrier(subpass.outgoing.source, subpass.outgoing.destination);
}

void CommandBuffer::ClearRects(VkImageAspectFlags aspects, uint32_t color, const VkClearValue& value, const VkClearRect& rect) {
    if (aspects & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) targets.depthWritten = true;
    if (!device.meta->Clear(render, targets.formats, aspects, color, value, rect)) Log("clear inside a render pass failed");
    InvalidateEncoderState();
}

bool CommandBuffer::PrepareDraw(bool setsReady) {
    if (!graphics || !graphics->state) return false;
    const uint32_t dynamic = graphics->dynamic;
    const auto& fixed = graphics->raster;
    const auto pick = [&](uint32_t bit, auto fromCommand, auto fromPipeline) { return dynamic & bit ? fromCommand : fromPipeline; };
    if (pick(DynDiscard, raster.discard, fixed.discard) && !graphics->vertex) return false;
    if (query.active && query.dirty && render && targets.visibility != query.pool->results) {
        lastVisibility = query.pool->results;
        EndEncoder();
    }
    if (!setsReady && (dirtySets | (dirty & DirtyPipeline))) NeedSets(graphicsSets, graphics->layout.setCount);
    if (!OpenRender()) return false;

    if (query.dirty) {
        query.dirty = false;
        if (query.active) [render setVisibilityResultMode:MTLVisibilityResultModeCounting offset:query.index * sizeof(uint64_t)];
        else [render setVisibilityResultMode:MTLVisibilityResultModeDisabled offset:0];
    }
    if (dirty & DirtyPipeline) {
        if (graphics->colorFormats != targets.formats.colors ||
            graphics->depthFormat != (targets.formats.depth != MTLPixelFormatInvalid ? targets.formats.depth : targets.formats.stencil)) {
            Log("draw skipped: pipeline formats %lu,%lu,%lu depth %lu, pass %lu,%lu,%lu depth %lu (views %zu, suspended %d, started %d)",
                (unsigned long)graphics->colorFormats[0], (unsigned long)graphics->colorFormats[1], (unsigned long)graphics->colorFormats[2],
                (unsigned long)graphics->depthFormat, (unsigned long)targets.formats.colors[0], (unsigned long)targets.formats.colors[1],
                (unsigned long)targets.formats.colors[2], (unsigned long)targets.formats.depth, current.views.size(), renderSuspended, current.started);
            return false;
        }
        [render setRenderPipelineState:graphics->state];
    }
    if (dirty & (DirtyDepth | DirtyPipeline)) {
        DepthStencilKey key = EffectiveDepth();
        if (targets.formats.depth == MTLPixelFormatInvalid) key.depthTest = key.depthWrite = 0;
        if (targets.formats.stencil == MTLPixelFormatInvalid) key.stencilTest = 0;
        [render setDepthStencilState:DepthStencil(device, key)];
        encodedDepth = key;
    }
    if (dirty & (DirtyReference | DirtyPipeline))
        [render setStencilFrontReferenceValue:pick(DynStencilReference, raster.stencilFront, fixed.stencilFront)
                           backReferenceValue:pick(DynStencilReference, raster.stencilBack, fixed.stencilBack)];
    if (dirty & (DirtyRaster | DirtyPipeline)) {
        [render setCullMode:pick(DynCull, raster.cull, fixed.cull)];
        [render setFrontFacingWinding:pick(DynFrontFace, raster.winding, fixed.winding)];
        [render setTriangleFillMode:fixed.fill];
        [render setDepthClipMode:fixed.depthClamp ? MTLDepthClipModeClamp : MTLDepthClipModeClip];
    }
    if (dirty & (DirtyBias | DirtyPipeline)) {
        const bool enabled = pick(DynDepthBiasEnable, raster.depthBiasEnable, fixed.depthBiasEnable);
        const auto& source = dynamic & DynDepthBias ? raster : fixed;
        if (enabled) [render setDepthBias:source.biasConstant slopeScale:source.biasSlope clamp:source.biasClamp];
        else [render setDepthBias:0 slopeScale:0 clamp:0];
    }
    if (dirty & (DirtyBlend | DirtyPipeline)) {
        const auto& c = dynamic & DynBlendConstants ? raster.blendConstants : fixed.blendConstants;
        [render setBlendColorRed:c[0] green:c[1] blue:c[2] alpha:c[3]];
    }
    if (dirty & (DirtyViewport | DirtyPipeline)) {
        if (dynamic & DynViewport) {
            const uint32_t n = dynamic & DynViewportCount ? viewportCount : std::max<uint32_t>(uint32_t(graphics->viewports.size()), 1);
            [render setViewports:viewports.data() count:std::clamp(n, 1u, MaxViewports)];
        } else if (!graphics->viewports.empty()) {
            std::array<MTLViewport, MaxViewports> list;
            const auto n = std::min<size_t>(graphics->viewports.size(), MaxViewports);
            for (size_t i = 0; i < n; ++i) {
                const auto& v = graphics->viewports[i];
                list[i] = {v.x, v.y, v.width, v.height, v.minDepth, v.maxDepth};
            }
            [render setViewports:list.data() count:n];
        }
    }
    if (dirty & (DirtyScissor | DirtyPipeline)) {
        const bool own = dynamic & DynScissor;
        const uint32_t n = std::clamp(own && (dynamic & DynScissorCount) ? scissorCount : uint32_t(graphics->scissors.size()), 1u, MaxViewports);
        std::array<MTLScissorRect, MaxViewports> list;
        bool visible = false;
        for (uint32_t i = 0; i < n; ++i) {
            const VkRect2D r = own ? scissors[i] : i < graphics->scissors.size() ? graphics->scissors[i] : VkRect2D{{0, 0}, targets.extent};
            const int64_t x0 = std::clamp<int64_t>(r.offset.x, 0, targets.extent.width);
            const int64_t y0 = std::clamp<int64_t>(r.offset.y, 0, targets.extent.height);
            const int64_t x1 = std::clamp<int64_t>(int64_t(r.offset.x) + r.extent.width, x0, targets.extent.width);
            const int64_t y1 = std::clamp<int64_t>(int64_t(r.offset.y) + r.extent.height, y0, targets.extent.height);
            list[i] = {NSUInteger(x0), NSUInteger(y0), NSUInteger(x1 - x0), NSUInteger(y1 - y0)};
            visible |= x1 > x0 && y1 > y0;
        }
        if (!visible) return false;
        [render setScissorRects:list.data() count:n];
    }

    if (const uint32_t needed = (dirty & DirtyPipeline ? ~0u : dirtyVertex) & (graphics->patches ? 0u : graphics->bindingMask)) {
        for (uint32_t i = 0; i < MaxVertexBindings; ++i) {
            if (!(needed >> i & 1)) continue;
            const uint32_t slot = Slot::Vertex0 + i;
            BoundBuffer bound = vertices[i];
            if (!bound.buffer) bound = {device.nullBuffer, 0, 0};
            if (graphics->dynamicStride) {
                [render setVertexBuffer:bound.buffer offset:bound.offset attributeStride:bound.stride atIndex:slot];
                encodedVertex[slot] = nil;
            } else if (encodedVertex[slot] == bound.buffer) {
                [render setVertexBufferOffset:bound.offset atIndex:slot];
            } else {
                [render setVertexBuffer:bound.buffer offset:bound.offset atIndex:slot];
                encodedVertex[slot] = bound.buffer;
            }
        }
        dirtyVertex &= ~needed;
    }
    if (const uint32_t needed = dirty & DirtyPipeline ? ~0u : dirtySets) {
        for (uint32_t set = 0; set < graphics->layout.setCount; ++set) {
            if (!(needed >> set & 1)) continue;
            const auto& bound = graphicsSets.sets[set];
            if (!bound.buffer) continue;
            const uint32_t slot = Slot::Set0 + set;
            if (graphics->vertexSets >> set & 1) {
                if (encodedVertex[slot] == bound.buffer) [render setVertexBufferOffset:bound.offset atIndex:slot];
                else [render setVertexBuffer:bound.buffer offset:bound.offset atIndex:slot];
                encodedVertex[slot] = bound.buffer;
            }
            if (graphics->fragmentSets >> set & 1) {
                if (encodedFragment[slot] == bound.buffer) [render setFragmentBufferOffset:bound.offset atIndex:slot];
                else [render setFragmentBuffer:bound.buffer offset:bound.offset atIndex:slot];
                encodedFragment[slot] = bound.buffer;
            }
        }
        dirtySets = 0;
    }
    if ((dirty & (DirtyPush | DirtyPipeline)) && graphics->layout.pushBytes) {
        const NSUInteger bytes = PushLength(graphics->layout);
        if (graphics->vertex && graphics->vertex->usesPush) [render setVertexBytes:push.data() length:bytes atIndex:Slot::Push];
        if (graphics->fragment && graphics->fragment->usesPush) [render setFragmentBytes:push.data() length:bytes atIndex:Slot::Push];
    }
    targets.depthWritten |= (encodedDepth.depthTest && encodedDepth.depthWrite) ||
                            (encodedDepth.stencilTest && (encodedDepth.front.writeMask || encodedDepth.back.writeMask));
    dirty = 0;
    return !(pick(DynCull, raster.cullBoth, fixed.cullBoth) &&
             Primitive(pick(DynTopology, raster.topology, fixed.topology)) >= MTLPrimitiveTypeTriangle);
}

void CommandBuffer::SetDrawInfo(uint32_t firstVertex, uint32_t firstInstance, uint32_t drawIndex) {
    const DrawInfo info{firstVertex, firstInstance, drawIndex, 0};
    if (graphics->vertex && graphics->vertex->usesDrawInfo) [render setVertexBytes:&info length:sizeof(info) atIndex:Slot::Draw];
    if (graphics->fragment && graphics->fragment->usesDrawInfo) [render setFragmentBytes:&info length:sizeof(info) atIndex:Slot::Draw];
}

bool CommandBuffer::PrepareDispatch() {
    if (!computePipeline || !computePipeline->state) return false;
    if (dirtyComputeSets || dirtyCompute) NeedSets(computeSets, computePipeline->layout.setCount);
    OpenCompute();
    if (dirtyCompute) [compute setComputePipelineState:computePipeline->state];
    const uint32_t needed = dirtyCompute ? ~0u : dirtyComputeSets;
    for (uint32_t set = 0; set < computePipeline->layout.setCount; ++set) {
        const auto& bound = computeSets.sets[set];
        if (!(needed >> set & 1) || !bound.buffer) continue;
        const uint32_t slot = Slot::Set0 + set;
        if (encodedCompute[slot] == bound.buffer) [compute setBufferOffset:bound.offset atIndex:slot];
        else [compute setBuffer:bound.buffer offset:bound.offset atIndex:slot];
        encodedCompute[slot] = bound.buffer;
    }
    if ((dirtyComputePush || dirtyCompute) && computePipeline->layout.pushBytes)
        [compute setBytes:push.data() length:PushLength(computePipeline->layout) atIndex:Slot::Push];
    dirtyComputeSets = 0;
    dirtyCompute = dirtyComputePush = false;
    return true;
}

uint64_t* CommandBuffer::PushSet(VkPipelineBindPoint point, const DescriptorSetLayout& layout, uint32_t set) {
    auto& contents = Bound(point).pushed[set];
    auto& images = Bound(point).pushedImages[set];
    if (contents.size() < layout.slots) contents.resize(layout.slots);
    if (images.size() < layout.slots) images.resize(layout.slots);
    return contents.data();
}

void CommandBuffer::CommitPushSet(VkPipelineBindPoint point, uint32_t set) {
    const auto& contents = Bound(point).pushed[set];
    const NSUInteger bytes = contents.size() * DescriptorSize;
    const Upload at = uploads.Take(std::max<NSUInteger>(bytes, DescriptorSize), 64);
    std::memcpy(at.host, contents.data(), bytes);
    Bound(point).sets[set] = {at.buffer, at.offset, 0};
    Bound(point).images[set] = &Bound(point).pushedImages[set];
    Bound(point).uses[set] = &Bound(point).pushedUses[set];
    DirtySets(point) |= 1u << set;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateCommandPool(VkDevice device, const VkCommandPoolCreateInfo*, const VkAllocationCallbacks*,
                                                   VkCommandPool* out) {
    auto pool = std::make_unique<CommandPool>();
    pool->device = From<Device>(device);
    *out = To<VkCommandPool>(pool.release());
    return VK_SUCCESS;
}

CommandPool::CommandPool() = default;
CommandPool::~CommandPool() = default;

VKAPI_ATTR void VKAPI_CALL vkDestroyCommandPool(VkDevice, VkCommandPool pool, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<CommandPool>(pool); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkResetCommandPool(VkDevice, VkCommandPool pool, VkCommandPoolResetFlags) {
    @autoreleasepool {
        for (auto& cb : From<CommandPool>(pool)->buffers) cb->Discard();
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkTrimCommandPool(VkDevice, VkCommandPool, VkCommandPoolTrimFlags) {}

VKAPI_ATTR VkResult VKAPI_CALL vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo* info, VkCommandBuffer* out) {
    if (info->level != VK_COMMAND_BUFFER_LEVEL_PRIMARY) return Fail(VK_ERROR_FEATURE_NOT_PRESENT, "secondary command buffers");
    auto* pool = From<CommandPool>(info->commandPool);
    for (uint32_t i = 0; i < info->commandBufferCount; ++i) {
        auto cb = std::make_unique<CommandBuffer>(*From<Device>(device));
        cb->pool = pool;
        out[i] = To<VkCommandBuffer>(cb.get());
        pool->buffers.push_back(std::move(cb));
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkFreeCommandBuffers(VkDevice, VkCommandPool pool, uint32_t count, const VkCommandBuffer* buffers) {
    @autoreleasepool {
        for (uint32_t i = 0; i < count; ++i)
            std::erase_if(From<CommandPool>(pool)->buffers, [&](auto& cb) { return cb.get() == From<CommandBuffer>(buffers[i]); });
    }
}

VKAPI_ATTR VkResult VKAPI_CALL vkBeginCommandBuffer(VkCommandBuffer cb, const VkCommandBufferBeginInfo*) {
    From<CommandBuffer>(cb)->Begin();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkEndCommandBuffer(VkCommandBuffer cb) {
    From<CommandBuffer>(cb)->End();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkResetCommandBuffer(VkCommandBuffer cb, VkCommandBufferResetFlags) {
    @autoreleasepool { From<CommandBuffer>(cb)->Discard(); }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkCmdBeginRenderPass(VkCommandBuffer handle, const VkRenderPassBeginInfo* info, VkSubpassContents) {
    std::span<const VkImageView> attachments;
    for (auto* next = static_cast<const VkBaseInStructure*>(info->pNext); next; next = next->pNext) {
        if (next->sType != VK_STRUCTURE_TYPE_RENDER_PASS_ATTACHMENT_BEGIN_INFO) continue;
        const auto* a = reinterpret_cast<const VkRenderPassAttachmentBeginInfo*>(next);
        attachments = {a->pAttachments, a->attachmentCount};
    }
    From<CommandBuffer>(handle)->BeginPass(*From<RenderPass>(info->renderPass), *From<Framebuffer>(info->framebuffer),
                                           info->renderArea, {info->pClearValues, info->clearValueCount}, attachments);
}

VKAPI_ATTR void VKAPI_CALL vkCmdBeginRenderPass2(VkCommandBuffer cb, const VkRenderPassBeginInfo* info, const VkSubpassBeginInfo*) {
    vkCmdBeginRenderPass(cb, info, VK_SUBPASS_CONTENTS_INLINE);
}

VKAPI_ATTR void VKAPI_CALL vkCmdNextSubpass(VkCommandBuffer handle, VkSubpassContents) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const uint32_t next = cb->current.subpass + 1;
        cb->EndPass();
        cb->EndEncoder();
        cb->Barrier(VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT);
        cb->current.active = true;
        cb->current.started = true;
        cb->current.subpass = next;
        const auto& incoming = cb->current.pass->subpasses[next].incoming;
        if (incoming.source) cb->Barrier(incoming.source, incoming.destination);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdNextSubpass2(VkCommandBuffer cb, const VkSubpassBeginInfo*, const VkSubpassEndInfo*) {
    vkCmdNextSubpass(cb, VK_SUBPASS_CONTENTS_INLINE);
}

VKAPI_ATTR void VKAPI_CALL vkCmdEndRenderPass(VkCommandBuffer cb) {
    @autoreleasepool { From<CommandBuffer>(cb)->EndPass(); }
}

VKAPI_ATTR void VKAPI_CALL vkCmdEndRenderPass2(VkCommandBuffer cb, const VkSubpassEndInfo*) { vkCmdEndRenderPass(cb); }

VKAPI_ATTR void VKAPI_CALL vkCmdBindPipeline(VkCommandBuffer handle, VkPipelineBindPoint point, VkPipeline pipeline) {
    auto* cb = From<CommandBuffer>(handle);
    if (point == VK_PIPELINE_BIND_POINT_COMPUTE) {
        const auto* next = static_cast<const ComputePipeline*>(From<Pipeline>(pipeline));
        if (next == cb->computePipeline) return;
        cb->computePipeline = next;
        cb->dirtyCompute = true;
    } else {
        const auto* next = static_cast<const GraphicsPipeline*>(From<Pipeline>(pipeline));
        if (next == cb->graphics) return;
        cb->FlushPatches();
        cb->graphics = next;
        cb->dirty |= CommandBuffer::DirtyPipeline;
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdBindDescriptorSets(VkCommandBuffer handle, VkPipelineBindPoint point, VkPipelineLayout, uint32_t first,
                                                   uint32_t count, const VkDescriptorSet* sets, uint32_t, const uint32_t*) {
    auto* cb = From<CommandBuffer>(handle);
    for (uint32_t i = 0; i < count; ++i) {
        const auto* set = From<DescriptorSet>(sets[i]);
        if (!set) continue;
        cb->Bound(point).sets[first + i] = {set->pool->buffer, set->offset, 0};
        cb->Bound(point).images[first + i] = &set->images;
        cb->Bound(point).uses[first + i] = &set->uses;
        cb->DirtySets(point) |= 1u << (first + i);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdPushDescriptorSetKHR(VkCommandBuffer handle, VkPipelineBindPoint point, VkPipelineLayout layout_,
                                                     uint32_t set, uint32_t count, const VkWriteDescriptorSet* writes) {
    auto* cb = From<CommandBuffer>(handle);
    const auto& layout = From<PipelineLayout>(layout_)->sets[set];
    auto* slots = cb->PushSet(point, layout, set);
    for (uint32_t i = 0; i < count; ++i) WriteSet(cb->device.nulls(), layout, slots, cb->Bound(point).pushedImages[set].data(), cb->Bound(point).pushedUses[set], writes[i]);
    cb->CommitPushSet(point, set);
}

VKAPI_ATTR void VKAPI_CALL vkCmdPushDescriptorSetWithTemplateKHR(VkCommandBuffer handle, VkDescriptorUpdateTemplate update_,
                                                                 VkPipelineLayout, uint32_t set, const void* data) {
    auto* cb = From<CommandBuffer>(handle);
    const auto* update = From<UpdateTemplate>(update_);
    auto* slots = cb->PushSet(update->bindPoint, update->layout, set);
    ApplyTemplate(cb->device.nulls(), *update, slots, cb->Bound(update->bindPoint).pushedImages[set].data(), cb->Bound(update->bindPoint).pushedUses[set], data);
    cb->CommitPushSet(update->bindPoint, set);
}

VKAPI_ATTR void VKAPI_CALL vkCmdPushConstants(VkCommandBuffer handle, VkPipelineLayout, VkShaderStageFlags stages, uint32_t offset,
                                              uint32_t size, const void* data) {
    auto* cb = From<CommandBuffer>(handle);
    if (offset >= MaxPushConstants) return;
    std::memcpy(cb->push.data() + offset, data, std::min(size, MaxPushConstants - offset));
    if (stages & VK_SHADER_STAGE_COMPUTE_BIT) cb->dirtyComputePush = true;
    if (stages & ~VK_SHADER_STAGE_COMPUTE_BIT) cb->dirty |= CommandBuffer::DirtyPush;
}

VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers2(VkCommandBuffer handle, uint32_t first, uint32_t count, const VkBuffer* buffers,
                                                   const VkDeviceSize* offsets, const VkDeviceSize* sizes, const VkDeviceSize* strides) {
    auto* cb = From<CommandBuffer>(handle);
    for (uint32_t i = 0; i < count && first + i < MaxVertexBindings; ++i) {
        const auto* buffer = From<Buffer>(buffers[i]);
        auto& bound = cb->vertices[first + i];
        bound.buffer = buffer ? buffer->mtl : nil;
        bound.offset = buffer ? buffer->base + offsets[i] : 0;
        const NSUInteger available = buffer && offsets[i] < buffer->size ? buffer->size - offsets[i] : 0;
        cb->vertexBytes[first + i] = sizes ? std::min<NSUInteger>(sizes[i], available) : available;
        if (strides) bound.stride = uint32_t(strides[i]);
        cb->dirtyVertex |= 1u << (first + i);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkBuffer* buffers,
                                                  const VkDeviceSize* offsets) {
    vkCmdBindVertexBuffers2(cb, first, count, buffers, offsets, nullptr, nullptr);
}

VKAPI_ATTR void VKAPI_CALL vkCmdBindIndexBuffer(VkCommandBuffer handle, VkBuffer buffer_, VkDeviceSize offset, VkIndexType type) {
    auto* cb = From<CommandBuffer>(handle);
    const auto* buffer = From<Buffer>(buffer_);
    cb->indexBuffer = buffer ? buffer->mtl : nil;
    cb->indexOffset = buffer ? buffer->base + offset : 0;
    cb->indexBytes = buffer && offset < buffer->size ? buffer->size - offset : 0;
    cb->indexType = type;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetViewport(VkCommandBuffer handle, uint32_t first, uint32_t count, const VkViewport* in) {
    auto* cb = From<CommandBuffer>(handle);
    for (uint32_t i = 0; i < count && first + i < MaxViewports; ++i)
        cb->viewports[first + i] = {in[i].x, in[i].y, in[i].width, in[i].height, in[i].minDepth, in[i].maxDepth};
    cb->dirty |= CommandBuffer::DirtyViewport;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetViewportWithCount(VkCommandBuffer handle, uint32_t count, const VkViewport* in) {
    From<CommandBuffer>(handle)->viewportCount = count;
    vkCmdSetViewport(handle, 0, count, in);
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetScissor(VkCommandBuffer handle, uint32_t first, uint32_t count, const VkRect2D* in) {
    auto* cb = From<CommandBuffer>(handle);
    for (uint32_t i = 0; i < count && first + i < MaxViewports; ++i) cb->scissors[first + i] = in[i];
    cb->dirty |= CommandBuffer::DirtyScissor;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetScissorWithCount(VkCommandBuffer handle, uint32_t count, const VkRect2D* in) {
    From<CommandBuffer>(handle)->scissorCount = count;
    vkCmdSetScissor(handle, 0, count, in);
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetLineWidth(VkCommandBuffer, float) {}
VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthBounds(VkCommandBuffer, float, float) {}
VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthBoundsTestEnable(VkCommandBuffer, VkBool32) {}

VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthBias(VkCommandBuffer handle, float constant, float clamp, float slope) {
    auto* cb = From<CommandBuffer>(handle);
    cb->raster.biasConstant = constant;
    cb->raster.biasClamp = clamp;
    cb->raster.biasSlope = slope;
    cb->dirty |= CommandBuffer::DirtyBias;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthBiasEnable(VkCommandBuffer handle, VkBool32 enable) {
    auto* cb = From<CommandBuffer>(handle);
    cb->raster.depthBiasEnable = enable;
    cb->dirty |= CommandBuffer::DirtyBias;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetBlendConstants(VkCommandBuffer handle, const float constants[4]) {
    auto* cb = From<CommandBuffer>(handle);
    std::copy_n(constants, 4, cb->raster.blendConstants.begin());
    cb->dirty |= CommandBuffer::DirtyBlend;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilCompareMask(VkCommandBuffer handle, VkStencilFaceFlags faces, uint32_t mask) {
    auto* cb = From<CommandBuffer>(handle);
    if (faces & VK_STENCIL_FACE_FRONT_BIT) cb->depthStencil.front.readMask = mask & 0xff;
    if (faces & VK_STENCIL_FACE_BACK_BIT) cb->depthStencil.back.readMask = mask & 0xff;
    cb->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilWriteMask(VkCommandBuffer handle, VkStencilFaceFlags faces, uint32_t mask) {
    auto* cb = From<CommandBuffer>(handle);
    if (faces & VK_STENCIL_FACE_FRONT_BIT) cb->depthStencil.front.writeMask = mask & 0xff;
    if (faces & VK_STENCIL_FACE_BACK_BIT) cb->depthStencil.back.writeMask = mask & 0xff;
    cb->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilReference(VkCommandBuffer handle, VkStencilFaceFlags faces, uint32_t reference) {
    auto* cb = From<CommandBuffer>(handle);
    if (faces & VK_STENCIL_FACE_FRONT_BIT) cb->raster.stencilFront = reference & 0xff;
    if (faces & VK_STENCIL_FACE_BACK_BIT) cb->raster.stencilBack = reference & 0xff;
    cb->dirty |= CommandBuffer::DirtyReference;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetCullMode(VkCommandBuffer handle, VkCullModeFlags mode) {
    auto* cb = From<CommandBuffer>(handle);
    cb->raster.cullBoth = mode == VK_CULL_MODE_FRONT_AND_BACK;
    cb->raster.cull = mode == VK_CULL_MODE_FRONT_BIT ? MTLCullModeFront : mode == VK_CULL_MODE_BACK_BIT ? MTLCullModeBack : MTLCullModeNone;
    cb->dirty |= CommandBuffer::DirtyRaster;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetFrontFace(VkCommandBuffer handle, VkFrontFace face) {
    auto* cb = From<CommandBuffer>(handle);
    cb->raster.winding = face == VK_FRONT_FACE_CLOCKWISE ? MTLWindingClockwise : MTLWindingCounterClockwise;
    cb->dirty |= CommandBuffer::DirtyRaster;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetPrimitiveTopology(VkCommandBuffer handle, VkPrimitiveTopology topology) {
    From<CommandBuffer>(handle)->raster.topology = topology;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthTestEnable(VkCommandBuffer handle, VkBool32 enable) {
    From<CommandBuffer>(handle)->depthStencil.depthTest = enable != 0;
    From<CommandBuffer>(handle)->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthWriteEnable(VkCommandBuffer handle, VkBool32 enable) {
    From<CommandBuffer>(handle)->depthStencil.depthWrite = enable != 0;
    From<CommandBuffer>(handle)->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthCompareOp(VkCommandBuffer handle, VkCompareOp op) {
    From<CommandBuffer>(handle)->depthStencil.depthCompare = op;
    From<CommandBuffer>(handle)->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilTestEnable(VkCommandBuffer handle, VkBool32 enable) {
    From<CommandBuffer>(handle)->depthStencil.stencilTest = enable != 0;
    From<CommandBuffer>(handle)->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilOp(VkCommandBuffer handle, VkStencilFaceFlags faces, VkStencilOp fail, VkStencilOp pass,
                                             VkStencilOp depthFail, VkCompareOp compare) {
    auto* cb = From<CommandBuffer>(handle);
    const auto set = [&](DepthStencilKey::Face& face) {
        face.fail = fail;
        face.pass = pass;
        face.depthFail = depthFail;
        face.compare = compare;
    };
    if (faces & VK_STENCIL_FACE_FRONT_BIT) set(cb->depthStencil.front);
    if (faces & VK_STENCIL_FACE_BACK_BIT) set(cb->depthStencil.back);
    cb->dirty |= CommandBuffer::DirtyDepth;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetRasterizerDiscardEnable(VkCommandBuffer handle, VkBool32 enable) {
    From<CommandBuffer>(handle)->raster.discard = enable != 0;
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetPrimitiveRestartEnable(VkCommandBuffer handle, VkBool32 enable) {
    From<CommandBuffer>(handle)->raster.restart = enable != 0;
}

bool CommandBuffer::CanBatchPatches() const {
    if (!graphics->patches->batchable || query.active || !current.active) return false;
    const auto& subpass = current.pass->subpasses[current.subpass];
    if (!subpass.inputs.empty() || !subpass.resolves.empty() || subpass.depthResolve != VK_ATTACHMENT_UNUSED)
        return false;
    for (uint32_t s = 0; s < graphics->layout.setCount; ++s) {
        const auto* images = graphicsSets.images[s];
        if (!images) continue;
        for (const Image* image : *images) {
            if (!image) continue;
            for (const ImageView* view : current.views)
                if (view && view->image == image) return false;
        }
    }
    return true;
}

CommandBuffer::PatchState CommandBuffer::SavePatchState() const {
    return {graphicsSets.sets, push, raster, depthStencil, viewports, scissors, viewportCount, scissorCount, dirty, dirtySets};
}

void CommandBuffer::RestorePatchState(const PatchState& state) {
    graphicsSets.sets = state.sets;
    push = state.push;
    raster = state.raster;
    depthStencil = state.depth;
    viewports = state.viewports;
    scissors = state.scissors;
    viewportCount = state.viewportCount;
    scissorCount = state.scissorCount;
    dirty |= state.changed;
    dirtySets |= state.changedSets;
}

void CommandBuffer::FlushPatches() {
    if (patchDraws.empty()) return;
    const auto& p = *graphics->patches;
    auto storage = patchStorage.buffer;
    FoldAttachmentBarriers();
    pending[Dispatch] |= pending[Vertex] | MTLStageVertex | MTLStageDispatch;
    OpenCompute();
    bool expanded = false;
    for (const auto& job : patchDraws) {
        if (!job.expand) continue;
        if (!expanded) [compute setComputePipelineState:p.indices];
        expanded = true;
        [compute setBuffer:job.indices offset:job.indexOffset atIndex:0];
        [compute setBuffer:storage offset:job.start atIndex:1];
        [compute setBytes:job.indexArgs.data() length:sizeof(job.indexArgs) atIndex:2];
        [compute dispatchThreads:MTLSizeMake(job.count, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(p.indices.threadExecutionWidth, 1, 1)];
    }
    if (expanded) [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
    const auto bind = [&](const Function& fn, const PatchDraw& job) {
        for (uint32_t s = 0; s < graphics->layout.setCount; ++s) {
            const auto& set = job.state.sets[s];
            if ((fn.setMask >> s & 1) && set.buffer)
                [compute setBuffer:set.buffer offset:set.offset atIndex:Slot::Set0 + s];
        }
        if (fn.usesPush) [compute setBytes:job.state.push.data() length:PushLength(graphics->layout) atIndex:Slot::Push];
        if (fn.usesDrawInfo) [compute setBytes:&job.draw length:sizeof(job.draw) atIndex:Slot::Draw];
    };
    [compute setComputePipelineState:p.fetch];
    for (const auto& job : patchDraws) {
        bind(*p.vertex, job);
        [compute setBytes:&job.draw length:sizeof(job.draw) atIndex:Slot::PatchBase];
        auto indices = job.nativeIndices ? job.indices : storage;
        [compute setBuffer:indices offset:job.start atIndex:Slot::PatchIndices];
        [compute setBuffer:indices offset:job.start atIndex:Slot::VertexIndices];
        [compute setBuffer:storage offset:job.attributes atIndex:Slot::PatchOut];
        for (uint32_t mask = graphics->bindingMask; mask; mask &= mask - 1) {
            const auto i = std::countr_zero(mask);
            const auto& b = job.vertices[i];
            if (graphics->dynamicStride && !graphics->bindings[i].instanced)
                [compute setBuffer:b.buffer offset:b.offset attributeStride:b.stride atIndex:Slot::Vertex0 + i];
            else [compute setBuffer:b.buffer offset:b.offset atIndex:Slot::Vertex0 + i];
        }
        [compute setStageInRegion:MTLRegionMake3D(0, 0, 0, job.count, 1, 1)];
        [compute dispatchThreads:MTLSizeMake(job.count, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(p.fetch.threadExecutionWidth, 1, 1)];
    }
    [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
    [compute setComputePipelineState:p.hull];
    for (const auto& job : patchDraws) {
        bind(*p.control, job);
        [compute setBuffer:storage offset:job.attributes atIndex:Slot::PatchIn];
        [compute setBuffer:storage offset:job.points atIndex:Slot::PatchOut];
        [compute setBytes:job.params.data() length:sizeof(job.params) atIndex:Slot::PatchParams];
        [compute setBytes:job.params.data() length:sizeof(job.params) atIndex:Slot::PatchBase];
        [compute setBuffer:storage offset:job.data atIndex:Slot::PatchData];
        [compute setBuffer:storage offset:job.factors atIndex:Slot::Factors];
        [compute dispatchThreads:MTLSizeMake(NSUInteger(job.params[1]) * p.domain.points, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(p.controlThreads, 1, 1)];
    }
    pending[Vertex] |= MTLStageDispatch;
    pending[Fragment] |= MTLStageDispatch;
    const auto saved = SavePatchState();
    for (const auto& job : patchDraws) {
        RestorePatchState(job.state);
        if (!PrepareDraw(true)) continue;
        SetDrawInfo(job.draw.firstVertex, job.draw.firstInstance, job.draw.drawIndex);
        [render setVertexBytes:job.params.data() length:sizeof(job.params) atIndex:Slot::PatchParams];
        [render setVertexBuffer:storage offset:job.points atIndex:Slot::PatchIn];
        [render setVertexBuffer:storage offset:job.data atIndex:Slot::PatchData];
        [render setVertexBuffer:storage offset:job.factors atIndex:Slot::Factors];
        [render setTessellationFactorBuffer:storage offset:job.factors instanceStride:job.factorStride];
        [render drawPatches:p.domain.points patchStart:0 patchCount:job.params[1] patchIndexBuffer:nil
             patchIndexBufferOffset:0 instanceCount:1 baseInstance:0];
    }
    RestorePatchState(saved);
    patchDraws.clear();
    patchUsed = 0;
}

void CommandBuffer::DrawPatches(uint32_t count, uint32_t instances, uint32_t first, int32_t base, uint32_t firstInstance,
                                bool indexed, const Buffer* indirect, NSUInteger argsAt, uint32_t drawID) {
    const auto& p = *graphics->patches;
    constexpr uint32_t maxInstances = 32;
    const auto pointCost = p.inputs * (4 + p.vertex->pointBytes) + p.domain.points * p.control->pointBytes + p.control->patchBytes;
    const uint32_t patches = indirect ? std::min(16384u, (8u << 20) / pointCost) : count / p.inputs;
    if (!patches || !instances) return;
    const uint32_t vertices = patches * p.inputs;
    const NSUInteger width = !indexed ? 0 : indexType == VK_INDEX_TYPE_UINT8 ? 1 : IndexBytes(indexType);
    const NSUInteger start = indexed ? indexOffset + first * width : 0;
    if (indexed && (start >= indexBuffer.length || (!indirect && (NSUInteger(first) + vertices) * width > indexBytes))) {
        Log("patch index range outside buffer");
        return;
    }
    const auto align = [](NSUInteger n) { return (n + 255) & ~NSUInteger(255); };
    const NSUInteger attributes = align(sizeof(uint32_t) * vertices);
    const NSUInteger inputSize = std::max<NSUInteger>(p.vertex->pointBytes, 1) * vertices;
    const NSUInteger outputSize = std::max<NSUInteger>(p.control->pointBytes, 1) * patches * p.domain.points;
    const NSUInteger dataSize = std::max<NSUInteger>(p.control->patchBytes, 1) * patches;
    const NSUInteger factorStride = patches * (p.domain.quad ? sizeof(MTLQuadTessellationFactorsHalf) :
                                                            sizeof(MTLTriangleTessellationFactorsHalf));
    NSUInteger directRows = 1;
    if (!indirect && instances > 1 && instances <= 65535) {
        NSUInteger rowBytes = inputSize + outputSize + dataSize + factorStride;
        for (auto stride : p.instanceStrides) rowBytes += stride;
        constexpr NSUInteger padding = (4 + MaxVertexBindings) * 256;
        if (attributes + padding < UploadRing::BlockBytes &&
            rowBytes <= (UploadRing::BlockBytes - attributes - padding) / instances)
            directRows = instances;
    }
    const auto points = attributes + align(inputSize * directRows);
    const auto data = points + align(outputSize * directRows);
    const auto factors = data + align(dataSize * directRows);
    const NSUInteger capacity = indirect ? maxInstances : directRows;
    NSUInteger bytes = factors + align(factorStride * capacity);
    std::array<NSUInteger, MaxVertexBindings> rows{};
    if (capacity > 1) {
        for (uint32_t i = 0; i < MaxVertexBindings; ++i) {
            if (!p.instanceStrides[i]) continue;
            rows[i] = bytes;
            bytes += align(p.instanceStrides[i] * capacity);
        }
    }
    if (bytes > device.mtl.maxBufferLength) {
        Log("patch storage exceeds buffer limit");
        return;
    }
    const bool batch = !indirect && directRows == 1 && bytes <= UploadRing::BlockBytes / 2 && CanBatchPatches();
    if (!batch || patchCapacity < UploadRing::BlockBytes) FlushPatches();
    const auto reserve = batch ? UploadRing::BlockBytes : bytes;
    if (patchCapacity < reserve) {
        patchStorage = uploads.Take(reserve, 256);
        patchCapacity = patchStorage.buffer ? reserve : 0;
        if (!patchCapacity) {
            Log("patch storage allocation failed");
            return;
        }
    }
    auto storage = patchStorage.buffer;
    const auto offset = patchStorage.offset;
    const uint32_t startVertex = indexed ? uint32_t(base) : first;
    const uint32_t params[]{p.inputs, patches, patches, 0};
    if (batch) {
        NeedSets(graphicsSets, graphics->layout.setCount);
        const bool native = width == sizeof(uint32_t) && !base && !(start & 3);
        auto indices = indexed ? indexBuffer : device.nullBuffer;
        const NSUInteger indexAt = start & ~NSUInteger(3);
        const std::array<uint32_t, 4> args{startVertex, uint32_t(width), uint32_t(start & 3), 0};
        for (uint32_t instance = 0; instance < instances; ++instance) {
            bool reuse = !native && !patchDraws.empty() && patchDraws.back().count == vertices &&
                         patchDraws.back().indices == indices && patchDraws.back().indexOffset == indexAt &&
                         patchDraws.back().indexArgs == args;
            const auto used = [&] { return native || reuse ? bytes - attributes : bytes; };
            if (patchUsed + used() > patchCapacity || patchDraws.size() >= 64) {
                FlushPatches();
                reuse = false;
            }
            auto bound = this->vertices;
            for (uint32_t mask = graphics->bindingMask; mask; mask &= mask - 1) {
                const auto i = std::countr_zero(mask);
                const auto& binding = graphics->bindings[i];
                auto& b = bound[i];
                if (!b.buffer) b = {device.nullBuffer, 0, 0};
                else if (binding.instanced) {
                    const NSUInteger row = NSUInteger(firstInstance) + (binding.divisor ? instance / binding.divisor : 0);
                    b.offset += row * (graphics->dynamicStride ? b.stride : binding.stride);
                }
                if (b.offset >= b.buffer.length) {
                    Log("patch attribute outside buffer");
                    return;
                }
            }
            const auto at = offset + patchUsed;
            const auto indexStart = native ? indexAt : reuse ? patchDraws.back().start : at;
            const auto skip = native || reuse ? attributes : 0;
            patchDraws.push_back({SavePatchState(), bound, indices, indexAt, indexStart, at + attributes - skip,
                                  at + points - skip, at + data - skip, at + factors - skip, factorStride,
                                  args, {p.inputs, patches, patches, 0},
                                  {startVertex, firstInstance, drawID, firstInstance + instance}, vertices, native, !native && !reuse});
            patchUsed += used();
            dirty = dirtySets = 0;
        }
        return;
    }
    Upload header{};
    if (indirect) {
        const auto size = indexed ? sizeof(VkDrawIndexedIndirectCommand) : sizeof(VkDrawIndirectCommand);
        if (argsAt > indirect->size || size > indirect->size - argsAt) {
            Log("patch indirect command outside buffer");
            return;
        }
        if (!patchFault) {
            auto fault = [device.mtl newBufferWithLength:sizeof(uint32_t) options:MTLResourceStorageModeShared];
            if (!fault) {
                Log("patch status allocation failed");
                return;
            }
            patchFault = fault;
            [mtl addCompletedHandler:^(id<MTLCommandBuffer>) {
                if (*static_cast<const uint32_t*>(fault.contents))
                    Log("indirect patch count or index range exceeded reserved space");
            }];
        }
        header = uploads.Take(128, 256);
        if (!header.buffer) {
            Log("patch arguments allocation failed");
            return;
        }
    }
    NeedSets(graphicsSets, graphics->layout.setCount);
    for (uint32_t instance = 0; instance < instances; instance += uint32_t(directRows)) {
        FoldAttachmentBarriers();
        pending[Dispatch] |= pending[Vertex] | MTLStageVertex | MTLStageDispatch;
        OpenCompute();
        if (indirect) {
            const uint32_t available = width ? uint32_t(std::min<NSUInteger>(indexBytes / width, (UINT32_MAX - (start & 3)) / width)) : 0;
            const uint32_t limits[]{p.inputs, uint32_t(width), patches, maxInstances};
            const uint32_t offsets[]{uint32_t(start & 3), drawID, available, 0};
            [compute setComputePipelineState:device.patchCommands];
            [compute setBuffer:indirect->mtl offset:indirect->base + argsAt atIndex:0];
            [compute setBuffer:header.buffer offset:header.offset atIndex:1];
            [compute setBytes:limits length:sizeof(limits) atIndex:2];
            [compute setBytes:offsets length:sizeof(offsets) atIndex:3];
            [compute setBuffer:patchFault offset:0 atIndex:4];
            [compute dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
            [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        }
        if (capacity > 1) {
            uint32_t direct[6][4]{};
            direct[1][1] = firstInstance;
            direct[5][1] = instances;
            for (uint32_t i = 0; i < MaxVertexBindings; ++i) {
                const auto row = p.instanceStrides[i];
                if (!row) continue;
                const auto& b = graphics->bindings[i];
                const auto& bound = this->vertices[i];
                const uint32_t layout[]{graphics->dynamicStride ? bound.stride : b.stride, row, b.divisor,
                                        uint32_t(bound.offset & 3)};
                auto source = bound.buffer ?: device.nullBuffer;
                [compute setComputePipelineState:device.patchInstances];
                [compute setBuffer:source offset:bound.offset & ~NSUInteger(3) atIndex:0];
                [compute setBuffer:storage offset:offset + rows[i] atIndex:1];
                if (indirect) [compute setBuffer:header.buffer offset:header.offset atIndex:2];
                else [compute setBytes:direct length:sizeof(direct) atIndex:2];
                [compute setBytes:layout length:sizeof(layout) atIndex:3];
                [compute setBytes:&vertexBytes[i] length:sizeof(NSUInteger) atIndex:4];
                [compute dispatchThreads:MTLSizeMake(row, capacity, 1)
                    threadsPerThreadgroup:MTLSizeMake(device.patchInstances.threadExecutionWidth, 1, 1)];
            }
        }
        const auto set = [&](uint32_t slot, const void* value, NSUInteger word) {
            if (indirect) [compute setBuffer:header.buffer offset:header.offset + word * 16 atIndex:slot];
            else [compute setBytes:value length:16 atIndex:slot];
        };
        const auto dispatch = [&](NSUInteger word, NSUInteger group) {
            [compute dispatchThreadgroupsWithIndirectBuffer:header.buffer indirectBufferOffset:header.offset + word * 16
                                     threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        };
        if (!instance) {
            [compute setComputePipelineState:p.indices];
            const uint32_t args[]{startVertex, uint32_t(width), uint32_t(start & 3), 0};
            [compute setBuffer:indexed ? indexBuffer : device.nullBuffer offset:start & ~NSUInteger(3) atIndex:0];
            [compute setBuffer:storage offset:offset atIndex:1];
            set(2, args, 0);
            if (indirect) dispatch(3, p.inputs);
            else [compute dispatchThreads:MTLSizeMake(vertices, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(p.indices.threadExecutionWidth, 1, 1)];
            [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        }
        const DrawInfo draw{startVertex, firstInstance, drawID, firstInstance + instance};
        const auto bind = [&](const Function& fn) {
            for (uint32_t s = 0; s < graphics->layout.setCount; ++s) {
                const auto& set = graphicsSets.sets[s];
                if ((fn.setMask >> s & 1) && set.buffer)
                    [compute setBuffer:set.buffer offset:set.offset atIndex:Slot::Set0 + s];
            }
            if (fn.usesPush) [compute setBytes:push.data() length:PushLength(graphics->layout) atIndex:Slot::Push];
            if (fn.usesDrawInfo) set(Slot::Draw, &draw, 1);
        };
        [compute setComputePipelineState:p.fetch];
        bind(*p.vertex);
        set(Slot::PatchBase, &draw, 1);
        [compute setBuffer:storage offset:offset atIndex:Slot::PatchIndices];
        [compute setBuffer:storage offset:offset atIndex:Slot::VertexIndices];
        [compute setBuffer:storage offset:offset + attributes atIndex:Slot::PatchOut];
        for (uint32_t i = 0; i < MaxVertexBindings; ++i) {
            if (!(graphics->bindingMask >> i & 1)) continue;
            const auto& b = graphics->bindings[i];
            if (capacity > 1 && b.instanced) {
                [compute setBuffer:storage offset:offset + rows[i] atIndex:Slot::Vertex0 + i];
                continue;
            }
            const auto& bound = this->vertices[i];
            auto buffer = bound.buffer ?: device.nullBuffer;
            const NSUInteger stride = graphics->dynamicStride ? bound.stride : b.stride;
            NSUInteger at = bound.offset;
            if (b.instanced && bound.buffer) at += (firstInstance + (b.divisor ? instance / b.divisor : 0)) * stride;
            if (at >= buffer.length) {
                EndEncoder();
                Log("patch attribute outside buffer");
                return;
            }
            if (graphics->dynamicStride && !b.instanced)
                [compute setBuffer:buffer offset:at attributeStride:stride atIndex:Slot::Vertex0 + i];
            else [compute setBuffer:buffer offset:at atIndex:Slot::Vertex0 + i];
        }
        if (indirect) {
            [compute setStageInRegionWithIndirectBuffer:header.buffer indirectBufferOffset:header.offset + 96];
            dispatch(4, p.inputs);
        } else {
            const auto groupX = std::min<NSUInteger>(vertices, p.fetch.threadExecutionWidth);
            const auto groupY = std::min(directRows, p.fetch.threadExecutionWidth / groupX);
            [compute setStageInRegion:MTLRegionMake3D(0, 0, 0, vertices, directRows, 1)];
            [compute dispatchThreads:MTLSizeMake(vertices, directRows, 1)
                threadsPerThreadgroup:MTLSizeMake(groupX, groupY, 1)];
        }
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers | MTLBarrierScopeTextures];
        [compute setComputePipelineState:p.hull];
        bind(*p.control);
        [compute setBuffer:storage offset:offset + attributes atIndex:Slot::PatchIn];
        [compute setBuffer:storage offset:offset + points atIndex:Slot::PatchOut];
        set(Slot::PatchParams, params, 2);
        set(Slot::PatchBase, params, 2);
        [compute setBuffer:storage offset:offset + data atIndex:Slot::PatchData];
        [compute setBuffer:storage offset:offset + factors atIndex:Slot::Factors];
        if (indirect) dispatch(4, p.domain.points);
        else {
            const NSUInteger count = NSUInteger(patches) * p.domain.points;
            const auto groupX = std::min(count, p.controlThreads);
            const auto groupY = std::min(directRows, p.controlThreads / groupX);
            [compute dispatchThreads:MTLSizeMake(count, directRows, 1)
                threadsPerThreadgroup:MTLSizeMake(groupX, groupY, 1)];
        }
        pending[Vertex] |= MTLStageDispatch;
        pending[Fragment] |= MTLStageDispatch;
        if (!PrepareDraw()) return;
        SetDrawInfo(startVertex, firstInstance, drawID);
        if (indirect) [render setVertexBuffer:header.buffer offset:header.offset + 32 atIndex:Slot::PatchParams];
        else [render setVertexBytes:params length:sizeof(params) atIndex:Slot::PatchParams];
        [render setVertexBuffer:storage offset:offset + points atIndex:Slot::PatchIn];
        [render setVertexBuffer:storage offset:offset + data atIndex:Slot::PatchData];
        [render setVertexBuffer:storage offset:offset + factors atIndex:Slot::Factors];
        [render setTessellationFactorBuffer:storage offset:offset + factors instanceStride:factorStride];
        if (indirect)
            [render drawPatches:p.domain.points patchIndexBuffer:nil patchIndexBufferOffset:0
                 indirectBuffer:header.buffer indirectBufferOffset:header.offset + 80];
        else [render drawPatches:p.domain.points patchStart:0 patchCount:patches patchIndexBuffer:nil
             patchIndexBufferOffset:0 instanceCount:directRows baseInstance:0];
    }
}

static VkPrimitiveTopology Topology(const CommandBuffer& cb) {
    return cb.graphics->dynamic & DynTopology ? cb.raster.topology : cb.graphics->raster.topology;
}

VKAPI_ATTR void VKAPI_CALL vkCmdDraw(VkCommandBuffer handle, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex,
                                     uint32_t firstInstance) {
    if (!vertexCount || !instanceCount) return;
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        if (cb->graphics && cb->graphics->patches)
            return cb->DrawPatches(vertexCount, instanceCount, firstVertex, 0, firstInstance, false);
        if (!cb->PrepareDraw()) return;
        cb->SetDrawInfo(firstVertex, firstInstance, 0);
        if (Topology(*cb) == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN) {
            if (vertexCount < 3) return;
            const uint32_t count = (vertexCount - 2) * 3;
            const Upload at = cb->uploads.Take(count * sizeof(uint32_t));
            auto* out = reinterpret_cast<uint32_t*>(at.host);
            for (uint32_t i = 1; i + 1 < vertexCount; ++i, out += 3) {
                out[0] = i;
                out[1] = i + 1;
                out[2] = 0;
            }
            [cb->render drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:count indexType:MTLIndexTypeUInt32 indexBuffer:at.buffer
                            indexBufferOffset:at.offset instanceCount:instanceCount baseVertex:firstVertex baseInstance:firstInstance];
            return;
        }
        [cb->render drawPrimitives:Primitive(Topology(*cb)) vertexStart:firstVertex vertexCount:vertexCount instanceCount:instanceCount
                      baseInstance:firstInstance];
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexed(VkCommandBuffer handle, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex,
                                            int32_t vertexOffset, uint32_t firstInstance) {
    if (!indexCount || !instanceCount) return;
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        if (!cb->indexBuffer) return;
        if (cb->graphics && cb->graphics->patches)
            return cb->DrawPatches(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance, true);
        const bool fan = cb->graphics && Topology(*cb) == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
        if (fan || cb->indexType == VK_INDEX_TYPE_UINT8) {
            Log("indexed fans and 8-bit indices are expanded by the engine");
            return;
        }
        if (!cb->PrepareDraw()) return;
        cb->SetDrawInfo(uint32_t(vertexOffset), firstInstance, 0);
        [cb->render drawIndexedPrimitives:Primitive(Topology(*cb)) indexCount:indexCount indexType:IndexType(cb->indexType)
                              indexBuffer:cb->indexBuffer indexBufferOffset:cb->indexOffset + firstIndex * IndexBytes(cb->indexType)
                            instanceCount:instanceCount baseVertex:vertexOffset baseInstance:firstInstance];
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndirect(VkCommandBuffer handle, VkBuffer buffer_, VkDeviceSize offset, uint32_t count, uint32_t stride) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* buffer = From<Buffer>(buffer_);
        if (cb->graphics && cb->graphics->patches) {
            for (uint32_t i = 0; i < count; ++i)
                cb->DrawPatches(0, 1, 0, 0, 0, false, buffer, offset + VkDeviceSize(i) * stride, i);
            return;
        }
        if (!count || !cb->PrepareDraw()) return;
        for (uint32_t i = 0; i < count; ++i) {
            cb->SetDrawInfo(0, 0, i);
            [cb->render drawPrimitives:Primitive(Topology(*cb)) indirectBuffer:buffer->mtl
                  indirectBufferOffset:buffer->base + offset + VkDeviceSize(i) * stride];
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexedIndirect(VkCommandBuffer handle, VkBuffer buffer_, VkDeviceSize offset, uint32_t count,
                                                    uint32_t stride) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* buffer = From<Buffer>(buffer_);
        if (cb->graphics && cb->graphics->patches) {
            if (!cb->indexBuffer) return;
            for (uint32_t i = 0; i < count; ++i)
                cb->DrawPatches(0, 1, 0, 0, 0, true, buffer, offset + VkDeviceSize(i) * stride, i);
            return;
        }
        if (!count || !cb->indexBuffer || cb->indexType == VK_INDEX_TYPE_UINT8 || !cb->PrepareDraw()) return;
        for (uint32_t i = 0; i < count; ++i) {
            cb->SetDrawInfo(0, 0, i);
            [cb->render drawIndexedPrimitives:Primitive(Topology(*cb)) indexType:IndexType(cb->indexType) indexBuffer:cb->indexBuffer
                            indexBufferOffset:cb->indexOffset indirectBuffer:buffer->mtl
                         indirectBufferOffset:buffer->base + offset + VkDeviceSize(i) * stride];
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdDispatch(VkCommandBuffer handle, uint32_t x, uint32_t y, uint32_t z) {
    if (!x || !y || !z) return;
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        if (!cb->PrepareDispatch()) return;
        [cb->compute dispatchThreadgroups:MTLSizeMake(x, y, z) threadsPerThreadgroup:cb->computePipeline->function->localSize];
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdDispatchIndirect(VkCommandBuffer handle, VkBuffer buffer_, VkDeviceSize offset) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* buffer = From<Buffer>(buffer_);
        if (!cb->PrepareDispatch()) return;
        [cb->compute dispatchThreadgroupsWithIndirectBuffer:buffer->mtl indirectBufferOffset:buffer->base + offset
                                      threadsPerThreadgroup:cb->computePipeline->function->localSize];
    }
}

namespace {

constexpr VkPipelineStageFlags2 AttachmentStages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                                   VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
constexpr VkAccessFlags2 AttachmentWrites =
    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

template <class Barrier>
void Discard(CommandBuffer& cb, const Barrier& b) {
    const auto* image = From<Image>(b.image);
    if (b.oldLayout != VK_IMAGE_LAYOUT_UNDEFINED || !image || !CommandBuffer::Open(*image)) return;
    const auto& r = b.subresourceRange;
    const bool volume = image->type == VK_IMAGE_TYPE_3D;
    cb.DiscardContents(*image, {r.aspectMask, r.baseMipLevel, r.levelCount == VK_REMAINING_MIP_LEVELS ? image->levels - r.baseMipLevel : r.levelCount,
                                volume ? 0 : r.baseArrayLayer, volume ? 1 : Layers(*image, r.baseArrayLayer, r.layerCount)});
}

bool CoversAttachments(VkPipelineStageFlags2 stages, VkAccessFlags2 access) {
    return stages && !(stages & ~AttachmentStages) && !(access & ~AttachmentWrites);
}

}

VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier(VkCommandBuffer cb, VkPipelineStageFlags source, VkPipelineStageFlags destination,
                                                VkDependencyFlags, uint32_t memoryCount, const VkMemoryBarrier*, uint32_t bufferCount,
                                                const VkBufferMemoryBarrier*, uint32_t imageCount, const VkImageMemoryBarrier* images) {
    From<CommandBuffer>(cb)->FlushPatches();
    const bool attachments = !memoryCount && !bufferCount && imageCount &&
                             std::all_of(images, images + imageCount, [&](const auto& b) { return CoversAttachments(source, b.srcAccessMask); });
    for (uint32_t i = 0; i < imageCount; ++i) Discard(*From<CommandBuffer>(cb), images[i]);
    From<CommandBuffer>(cb)->Barrier(source, destination, attachments);
}

VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier2(VkCommandBuffer handle, const VkDependencyInfo* info) {
    auto* cb = From<CommandBuffer>(handle);
    cb->FlushPatches();
    for (uint32_t i = 0; i < info->memoryBarrierCount; ++i)
        cb->Barrier(info->pMemoryBarriers[i].srcStageMask, info->pMemoryBarriers[i].dstStageMask);
    for (uint32_t i = 0; i < info->bufferMemoryBarrierCount; ++i)
        cb->Barrier(info->pBufferMemoryBarriers[i].srcStageMask, info->pBufferMemoryBarriers[i].dstStageMask);
    for (uint32_t i = 0; i < info->imageMemoryBarrierCount; ++i) {
        const auto& b = info->pImageMemoryBarriers[i];
        Discard(*cb, b);
        cb->Barrier(b.srcStageMask, b.dstStageMask, CoversAttachments(b.srcStageMask, b.srcAccessMask));
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdSetEvent(VkCommandBuffer, VkEvent, VkPipelineStageFlags) {}
VKAPI_ATTR void VKAPI_CALL vkCmdResetEvent(VkCommandBuffer, VkEvent, VkPipelineStageFlags) {}

VKAPI_ATTR void VKAPI_CALL vkCmdWaitEvents(VkCommandBuffer cb, uint32_t, const VkEvent*, VkPipelineStageFlags source,
                                           VkPipelineStageFlags destination, uint32_t, const VkMemoryBarrier*, uint32_t,
                                           const VkBufferMemoryBarrier*, uint32_t imageCount, const VkImageMemoryBarrier* images) {
    From<CommandBuffer>(cb)->FlushPatches();
    for (uint32_t i = 0; i < imageCount; ++i) Discard(*From<CommandBuffer>(cb), images[i]);
    From<CommandBuffer>(cb)->Barrier(source, destination);
}

VKAPI_ATTR void VKAPI_CALL vkCmdBeginQuery(VkCommandBuffer handle, VkQueryPool pool, uint32_t index, VkQueryControlFlags flags) {
    auto* cb = From<CommandBuffer>(handle);
    cb->FlushPatches();
    cb->query = {From<QueryPool>(pool), index, (flags & VK_QUERY_CONTROL_PRECISE_BIT) != 0, true, true};
}

VKAPI_ATTR void VKAPI_CALL vkCmdEndQuery(VkCommandBuffer handle, VkQueryPool pool, uint32_t index) {
    auto* cb = From<CommandBuffer>(handle);
    cb->finishedQueries.emplace_back(From<QueryPool>(pool), index);
    cb->query.active = false;
    cb->query.dirty = cb->render != nil;
}

VKAPI_ATTR void VKAPI_CALL vkCmdResetQueryPool(VkCommandBuffer handle, VkQueryPool pool_, uint32_t first, uint32_t count) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        auto* pool = From<QueryPool>(pool_);
        count = std::min(count, pool->count - first);
        for (uint32_t i = first; i < first + count; ++i) pool->ready[i] = ~0ULL;
        cb->Barrier(VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
        const NSRange range = NSMakeRange(first * sizeof(uint64_t), count * sizeof(uint64_t));
        [cb->OpenBlit({cb->Writes(pool->results, range.location, range.length)}) fillBuffer:pool->results range:range value:0];
        cb->Barrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdCopyQueryPoolResults(VkCommandBuffer handle, VkQueryPool pool_, uint32_t first, uint32_t count,
                                                     VkBuffer buffer_, VkDeviceSize offset, VkDeviceSize stride, VkQueryResultFlags flags) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* pool = From<QueryPool>(pool_);
        const auto* buffer = From<Buffer>(buffer_);
        const NSUInteger bytes = flags & VK_QUERY_RESULT_64_BIT ? 8 : 4;
        cb->Barrier(VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
        id<MTLBlitCommandEncoder> blit = cb->OpenBlit({cb->Reads(pool->results, first * 8, count * 8),
                                                       cb->Writes(buffer->mtl, buffer->base + offset, (count ? count - 1 : 0) * stride + 2 * bytes)});
        if (stride == 8 && bytes == 8 && !(flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT)) {
            [blit copyFromBuffer:pool->results sourceOffset:first * 8 toBuffer:buffer->mtl destinationOffset:buffer->base + offset size:count * 8];
            return;
        }
        const Upload one = cb->uploads.Take(8);
        *reinterpret_cast<uint64_t*>(one.host) = 1;
        for (uint32_t i = 0; i < count; ++i) {
            const NSUInteger at = buffer->base + offset + i * stride;
            [blit copyFromBuffer:pool->results sourceOffset:(first + i) * 8 toBuffer:buffer->mtl destinationOffset:at size:bytes];
            if (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT)
                [blit copyFromBuffer:one.buffer sourceOffset:one.offset toBuffer:buffer->mtl destinationOffset:at + bytes size:bytes];
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdWriteTimestamp(VkCommandBuffer, VkPipelineStageFlagBits, VkQueryPool, uint32_t) {}

VKAPI_ATTR void VKAPI_CALL vkCmdBeginDebugUtilsLabelEXT(VkCommandBuffer, const VkDebugUtilsLabelEXT*) {}
VKAPI_ATTR void VKAPI_CALL vkCmdEndDebugUtilsLabelEXT(VkCommandBuffer) {}
VKAPI_ATTR void VKAPI_CALL vkCmdInsertDebugUtilsLabelEXT(VkCommandBuffer, const VkDebugUtilsLabelEXT*) {}

VKAPI_ATTR void VKAPI_CALL vkCmdClearAttachments(VkCommandBuffer handle, uint32_t attachmentCount, const VkClearAttachment* attachments,
                                                 uint32_t rectCount, const VkClearRect* rects) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        cb->FlushPatches();
        if (!cb->OpenRender()) return;
        for (uint32_t a = 0; a < attachmentCount; ++a)
            for (uint32_t r = 0; r < rectCount; ++r)
                cb->ClearRects(attachments[a].aspectMask, attachments[a].colorAttachment, attachments[a].clearValue, rects[r]);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdCopyBuffer(VkCommandBuffer handle, VkBuffer source_, VkBuffer target_, uint32_t count, const VkBufferCopy* regions) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* source = From<Buffer>(source_);
        const auto* target = From<Buffer>(target_);
        VkDeviceSize from = ~0ull, fromEnd = 0, to = ~0ull, toEnd = 0;
        for (uint32_t i = 0; i < count; ++i) {
            from = std::min(from, regions[i].srcOffset);
            fromEnd = std::max(fromEnd, regions[i].srcOffset + regions[i].size);
            to = std::min(to, regions[i].dstOffset);
            toEnd = std::max(toEnd, regions[i].dstOffset + regions[i].size);
        }
        if (!count) return;
        VkDeviceSize bytes = 0, bits = source->base | target->base;
        for (uint32_t i = 0; i < count; ++i) {
            bytes += regions[i].size;
            bits |= regions[i].srcOffset | regions[i].dstOffset | regions[i].size;
        }
        const auto reads = cb->Reads(source->mtl, source->base + from, fromEnd - from);
        const auto writes = cb->Writes(target->mtl, target->base + to, toEnd - to);
        if (!(bits & 3) && count <= 16 && cb->CopiesInCompute({reads, writes}, bytes)) {
            for (uint32_t i = 0; i < count; ++i)
                if (!cb->device.meta->Copy(cb->OpenCompute(), source->mtl, source->base + regions[i].srcOffset, target->mtl,
                                           target->base + regions[i].dstOffset, regions[i].size)) Log("buffer copy failed");
            cb->InvalidateEncoderState();
            return;
        }
        id<MTLBlitCommandEncoder> blit = cb->OpenBlit({reads, writes});
        for (uint32_t i = 0; i < count; ++i)
            if (regions[i].size)
                [blit copyFromBuffer:source->mtl sourceOffset:source->base + regions[i].srcOffset toBuffer:target->mtl
                   destinationOffset:target->base + regions[i].dstOffset size:regions[i].size];
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdUpdateBuffer(VkCommandBuffer handle, VkBuffer target_, VkDeviceSize offset, VkDeviceSize size, const void* data) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* target = From<Buffer>(target_);
        const Upload at = cb->uploads.Take(size);
        std::memcpy(at.host, data, size);
        id<MTLBlitCommandEncoder> blit = cb->OpenBlit({cb->Reads(at.buffer, at.offset, size), cb->Writes(target->mtl, target->base + offset, size)});
        [blit copyFromBuffer:at.buffer sourceOffset:at.offset toBuffer:target->mtl destinationOffset:target->base + offset size:size];
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdFillBuffer(VkCommandBuffer handle, VkBuffer target_, VkDeviceSize offset, VkDeviceSize size, uint32_t value) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto* target = From<Buffer>(target_);
        if (size == VK_WHOLE_SIZE) size = (target->size - offset) & ~VkDeviceSize{3};
        if (!size) return;
        const uint8_t byte = uint8_t(value);
        const auto writes = cb->Writes(target->mtl, target->base + offset, size);
        if (value == byte * 0x01010101u && (((target->base + offset) | size) & 3 || !cb->CopiesInCompute({writes}, size))) {
            id<MTLBlitCommandEncoder> blit = cb->OpenBlit({writes});
            [blit fillBuffer:target->mtl range:NSMakeRange(target->base + offset, size) value:byte];
            return;
        }
        if (!cb->device.meta->Fill(cb->OpenCompute(), target->mtl, target->base + offset, size, value)) Log("buffer fill failed");
        cb->InvalidateEncoderState();
    }
}

namespace {

struct Plane {
    NSUInteger bytes;
    MTLBlitOption option;
};

Plane PlaneOf(const FormatInfo& format, VkImageAspectFlags aspect) {
    if (format.depth() && format.stencil())
        return aspect & VK_IMAGE_ASPECT_STENCIL_BIT ? Plane{1, MTLBlitOptionStencilFromDepthStencil} : Plane{format.blockBytes, MTLBlitOptionDepthFromDepthStencil};
    return {format.blockBytes, MTLBlitOptionNone};
}

struct Layout {
    NSUInteger row, image;
};

Layout BufferLayout(const FormatInfo& format, const Plane& plane, uint32_t rowLength, uint32_t imageHeight, VkExtent3D extent) {
    const NSUInteger width = rowLength ? rowLength : extent.width;
    const NSUInteger height = imageHeight ? imageHeight : extent.height;
    const NSUInteger row = (width + format.blockWidth - 1) / format.blockWidth * plane.bytes;
    return {row, row * ((height + format.blockHeight - 1) / format.blockHeight)};
}

PartRange PartsOf(const Image& image, const VkImageSubresourceLayers& r) {
    const bool volume = image.type == VK_IMAGE_TYPE_3D;
    return {r.aspectMask, r.mipLevel, 1, volume ? 0 : r.baseArrayLayer, volume ? 1 : Layers(image, r.baseArrayLayer, r.layerCount)};
}

bool CoversLevel(const Image& image, uint32_t level, VkOffset3D offset, VkExtent3D extent) {
    const auto full = LevelExtent(image, level);
    return offset.x <= 0 && offset.y <= 0 && offset.z <= 0 && offset.x + int64_t(extent.width) >= full.width &&
           offset.y + int64_t(extent.height) >= full.height && (image.type != VK_IMAGE_TYPE_3D || offset.z + int64_t(extent.depth) >= full.depth);
}

void CopyBufferImage(CommandBuffer& cb, const Buffer& buffer, const Image& image, std::span<const VkBufferImageCopy> regions, bool upload) {
    for (const auto& r : regions) {
        if (upload) cb.WriteContents(image, PartsOf(image, r.imageSubresource), CoversLevel(image, r.imageSubresource.mipLevel, r.imageOffset, r.imageExtent));
        else cb.NeedContents(image, PartsOf(image, r.imageSubresource), FirstUses::Reason::CopySource);
    }
    id<MTLBlitCommandEncoder> blit = upload ? cb.OpenBlit({cb.Reads(buffer.mtl, buffer.base, buffer.size), cb.Writes(image.texture)})
                                            : cb.OpenBlit({cb.Writes(buffer.mtl, buffer.base, buffer.size), cb.Reads(image.texture)});
    const bool volume = image.type == VK_IMAGE_TYPE_3D;
    for (const auto& r : regions) {
        const Plane plane = PlaneOf(*image.info, r.imageSubresource.aspectMask);
        const Layout layout = BufferLayout(*image.info, plane, r.bufferRowLength, r.bufferImageHeight, r.imageExtent);
        const auto origin = MTLOriginMake(r.imageOffset.x, r.imageOffset.y, volume ? r.imageOffset.z : 0);
        const auto size = MTLSizeMake(r.imageExtent.width, r.imageExtent.height, volume ? r.imageExtent.depth : 1);
        const uint32_t layers = volume ? 1 : Layers(image, r.imageSubresource.baseArrayLayer, r.imageSubresource.layerCount);
        for (uint32_t layer = 0; layer < layers; ++layer) {
            const NSUInteger at = buffer.base + r.bufferOffset + layer * layout.image;
            const NSUInteger slice = volume ? 0 : r.imageSubresource.baseArrayLayer + layer;
            if (upload)
                [blit copyFromBuffer:buffer.mtl sourceOffset:at sourceBytesPerRow:layout.row sourceBytesPerImage:layout.image sourceSize:size
                           toTexture:image.texture destinationSlice:slice destinationLevel:r.imageSubresource.mipLevel
                   destinationOrigin:origin options:plane.option];
            else
                [blit copyFromTexture:image.texture sourceSlice:slice sourceLevel:r.imageSubresource.mipLevel sourceOrigin:origin sourceSize:size
                             toBuffer:buffer.mtl destinationOffset:at destinationBytesPerRow:layout.row destinationBytesPerImage:layout.image
                              options:plane.option];
        }
    }
}

MTLRenderPassDescriptor* TransferPass(const Image& image, uint32_t level, uint32_t slice, uint32_t layers, VkImageAspectFlags aspects,
                                      MTLLoadAction load, MetaPipelines::Attachments& formats) {
    MTLRenderPassDescriptor* d = [MTLRenderPassDescriptor new];
    const auto extent = LevelExtent(image, level);
    d.renderTargetWidth = extent.width;
    d.renderTargetHeight = extent.height;
    if (layers > 1) d.renderTargetArrayLength = layers;
    const bool volume = image.type == VK_IMAGE_TYPE_3D;
    const auto fill = [&](MTLRenderPassAttachmentDescriptor* a) {
        a.texture = image.texture;
        a.level = level;
        a.slice = volume ? 0 : slice;
        a.depthPlane = volume ? slice : 0;
        a.loadAction = load;
        a.storeAction = MTLStoreActionStore;
    };
    formats = {};
    formats.samples = image.samples;
    formats.layered = layers > 1;
    if (image.info->aspects == VK_IMAGE_ASPECT_COLOR_BIT) {
        fill(d.colorAttachments[0]);
        formats.colors[0] = image.info->pixel;
    } else {
        if (image.info->depth()) {
            fill(d.depthAttachment);
            if (!(aspects & VK_IMAGE_ASPECT_DEPTH_BIT)) d.depthAttachment.loadAction = MTLLoadActionLoad;
            formats.depth = image.info->pixel;
        }
        if (image.info->stencil()) {
            fill(d.stencilAttachment);
            if (!(aspects & VK_IMAGE_ASPECT_STENCIL_BIT)) d.stencilAttachment.loadAction = MTLLoadActionLoad;
            formats.stencil = image.info->pixel;
        }
    }
    return d;
}

template <class SetValue>
void ClearImage(CommandBuffer& cb, const Image& image, std::span<const VkImageSubresourceRange> ranges, SetValue&& setValue) {
    if (!(image.texture.usage & MTLTextureUsageRenderTarget)) {
        Log("clear of image format %d, which cannot be rendered to", int(image.format));
        return;
    }
    for (const auto& range : ranges) {
        const uint32_t levels = range.levelCount == VK_REMAINING_MIP_LEVELS ? image.levels - range.baseMipLevel : range.levelCount;
        const bool whole = image.type == VK_IMAGE_TYPE_3D;
        cb.WriteContents(image, {range.aspectMask, range.baseMipLevel, levels, whole ? 0 : range.baseArrayLayer,
                                 whole ? 1 : Layers(image, range.baseArrayLayer, range.layerCount)}, true);
        for (uint32_t level = range.baseMipLevel; level < range.baseMipLevel + levels; ++level) {
            const bool volume = image.type == VK_IMAGE_TYPE_3D;
            const uint32_t first = volume ? 0 : range.baseArrayLayer;
            const uint32_t layers = volume ? LevelExtent(image, level).depth : Layers(image, range.baseArrayLayer, range.layerCount);
            MetaPipelines::Attachments formats;
            MTLRenderPassDescriptor* d = TransferPass(image, level, first, layers, range.aspectMask, MTLLoadActionClear, formats);
            setValue(d);
            [cb.OpenTransferPass(d) endEncoding];
        }
    }
}

}

VKAPI_ATTR void VKAPI_CALL vkCmdCopyBufferToImage(VkCommandBuffer handle, VkBuffer buffer, VkImage image, VkImageLayout, uint32_t count,
                                                  const VkBufferImageCopy* regions) {
    @autoreleasepool {
        CopyBufferImage(*From<CommandBuffer>(handle), *From<Buffer>(buffer), *From<Image>(image), {regions, count}, true);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdCopyImageToBuffer(VkCommandBuffer handle, VkImage image, VkImageLayout, VkBuffer buffer, uint32_t count,
                                                  const VkBufferImageCopy* regions) {
    @autoreleasepool {
        CopyBufferImage(*From<CommandBuffer>(handle), *From<Buffer>(buffer), *From<Image>(image), {regions, count}, false);
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdCopyImage(VkCommandBuffer handle, VkImage source_, VkImageLayout, VkImage target_, VkImageLayout,
                                          uint32_t count, const VkImageCopy* regions) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        auto& source = *From<Image>(source_);
        auto& target = *From<Image>(target_);
        id<MTLTexture> sourceTexels = source.texture, targetTexels = target.texture;
        bool same = source.info->pixel == target.info->pixel;
        if (!same) {
            if (id<MTLTexture> view = source.As(*target.info)) sourceTexels = view, same = true;
            else if ((view = target.As(*source.info))) targetTexels = view, same = true;
        }
        for (uint32_t i = 0; i < count; ++i) {
            const auto& r = regions[i];
            const auto &from = *source.info, &to = *target.info;
            const VkExtent3D box{(r.extent.width + from.blockWidth - 1) / from.blockWidth * to.blockWidth,
                                 (r.extent.height + from.blockHeight - 1) / from.blockHeight * to.blockHeight, std::max(r.extent.depth, r.srcSubresource.layerCount)};
            auto into = PartsOf(target, r.dstSubresource);
            if (target.type != VK_IMAGE_TYPE_3D && source.type == VK_IMAGE_TYPE_3D) into.layers = std::max(r.extent.depth, 1u);
            cb->NeedContents(source, PartsOf(source, r.srcSubresource), FirstUses::Reason::CopySource);
            cb->WriteContents(target, into, CoversLevel(target, r.dstSubresource.mipLevel, r.dstOffset, box));
        }
        for (uint32_t i = 0; i < count; ++i) {
            const auto& r = regions[i];
            const bool sourceVolume = source.type == VK_IMAGE_TYPE_3D, targetVolume = target.type == VK_IMAGE_TYPE_3D;
            const uint32_t slices = sourceVolume || targetVolume
                                        ? std::max(r.extent.depth, 1u)
                                        : Layers(source, r.srcSubresource.baseArrayLayer, r.srcSubresource.layerCount);
            const auto& from = *source.info;
            const auto& to = *target.info;
            const VkExtent3D blocks{(r.extent.width + from.blockWidth - 1) / from.blockWidth,
                                    (r.extent.height + from.blockHeight - 1) / from.blockHeight, 1};
            const auto targetLevel = LevelExtent(target, r.dstSubresource.mipLevel);
            const MTLSize targetSize = same ? MTLSizeMake(r.extent.width, r.extent.height, 1)
                                            : MTLSizeMake(std::min<NSUInteger>(blocks.width * to.blockWidth, targetLevel.width - r.dstOffset.x),
                                                          std::min<NSUInteger>(blocks.height * to.blockHeight, targetLevel.height - r.dstOffset.y), 1);
            const bool lone = from.depth() && from.stencil() && to.depth() && to.stencil() &&
                              (r.srcSubresource.aspectMask & from.aspects) != from.aspects;
            const Plane sourcePlane = PlaneOf(from, r.srcSubresource.aspectMask);
            const Plane targetPlane = PlaneOf(to, r.dstSubresource.aspectMask);
            for (uint32_t slice = 0; slice < slices; ++slice) {
                const NSUInteger fromSlice = sourceVolume ? 0 : r.srcSubresource.baseArrayLayer + slice;
                const NSUInteger toSlice = targetVolume ? 0 : r.dstSubresource.baseArrayLayer + slice;
                const auto fromOrigin = MTLOriginMake(r.srcOffset.x, r.srcOffset.y, sourceVolume ? r.srcOffset.z + slice : 0);
                const auto toOrigin = MTLOriginMake(r.dstOffset.x, r.dstOffset.y, targetVolume ? r.dstOffset.z + slice : 0);
                const auto size = MTLSizeMake(r.extent.width, r.extent.height, 1);
                if (same && !lone) {
                    id<MTLBlitCommandEncoder> blit = cb->OpenBlit({cb->Reads(source.texture), cb->Writes(target.texture)});
                    [blit copyFromTexture:sourceTexels sourceSlice:fromSlice sourceLevel:r.srcSubresource.mipLevel
                                       sourceOrigin:fromOrigin sourceSize:size toTexture:targetTexels destinationSlice:toSlice
                                   destinationLevel:r.dstSubresource.mipLevel destinationOrigin:toOrigin];
                    continue;
                }
                const NSUInteger row = NSUInteger(blocks.width) * sourcePlane.bytes;
                const NSUInteger bytes = row * blocks.height;
                const Upload staging = cb->uploads.Take(bytes, 256);
                id<MTLBlitCommandEncoder> blit = cb->OpenBlit({cb->Reads(source.texture), cb->Writes(staging.buffer, staging.offset, bytes)});
                [blit copyFromTexture:source.texture sourceSlice:fromSlice sourceLevel:r.srcSubresource.mipLevel sourceOrigin:fromOrigin
                                     sourceSize:size toBuffer:staging.buffer destinationOffset:staging.offset destinationBytesPerRow:row
                       destinationBytesPerImage:bytes options:sourcePlane.option];
                cb->Barrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
                blit = cb->OpenBlit({cb->Reads(staging.buffer, staging.offset, bytes), cb->Writes(target.texture)});
                [blit copyFromBuffer:staging.buffer sourceOffset:staging.offset sourceBytesPerRow:row sourceBytesPerImage:bytes
                                    sourceSize:targetSize toTexture:target.texture destinationSlice:toSlice
                              destinationLevel:r.dstSubresource.mipLevel destinationOrigin:toOrigin options:targetPlane.option];
            }
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdBlitImage(VkCommandBuffer handle, VkImage source_, VkImageLayout, VkImage target_, VkImageLayout,
                                          uint32_t count, const VkImageBlit* regions, VkFilter filter) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto& source = *From<Image>(source_);
        const auto& target = *From<Image>(target_);
        if (!(target.texture.usage & MTLTextureUsageRenderTarget)) {
            Log("scaled copy into format %d, which cannot be rendered to", int(target.format));
            return;
        }
        id<MTLTexture> texture = source.texture;
        if (source.info->swizzled) {
            texture = [source.texture newTextureViewWithPixelFormat:source.texture.pixelFormat textureType:source.texture.textureType
                                                             levels:NSMakeRange(0, source.levels) slices:NSMakeRange(0, source.texture.arrayLength)
                                                            swizzle:source.info->swizzle];
            cb->keep.push_back(texture);
        }
        for (uint32_t i = 0; i < count; ++i) {
            const auto& r = regions[i];
            const VkOffset3D low{std::min(r.dstOffsets[0].x, r.dstOffsets[1].x), std::min(r.dstOffsets[0].y, r.dstOffsets[1].y), std::min(r.dstOffsets[0].z, r.dstOffsets[1].z)};
            const VkExtent3D box{uint32_t(std::max(r.dstOffsets[0].x, r.dstOffsets[1].x) - low.x), uint32_t(std::max(r.dstOffsets[0].y, r.dstOffsets[1].y) - low.y),
                                 uint32_t(std::max(r.dstOffsets[0].z, r.dstOffsets[1].z) - low.z)};
            cb->NeedContents(source, PartsOf(source, r.srcSubresource), FirstUses::Reason::CopySource);
            cb->WriteContents(target, PartsOf(target, r.dstSubresource), CoversLevel(target, r.dstSubresource.mipLevel, low, box));
            const bool sourceVolume = source.type == VK_IMAGE_TYPE_3D, targetVolume = target.type == VK_IMAGE_TYPE_3D;
            const int32_t z0 = std::min(r.dstOffsets[0].z, r.dstOffsets[1].z), z1 = std::max(r.dstOffsets[0].z, r.dstOffsets[1].z);
            const uint32_t slices = targetVolume ? uint32_t(z1 - z0) : Layers(target, r.dstSubresource.baseArrayLayer, r.dstSubresource.layerCount);
            for (uint32_t slice = 0; slice < slices; ++slice) {
                MetaPipelines::BlitRegion region{
                    .srcX0 = float(r.srcOffsets[0].x), .srcY0 = float(r.srcOffsets[0].y),
                    .srcX1 = float(r.srcOffsets[1].x), .srcY1 = float(r.srcOffsets[1].y),
                    .srcDepth = 0,
                    .srcLevel = r.srcSubresource.mipLevel,
                    .srcSlice = sourceVolume ? 0 : r.srcSubresource.baseArrayLayer + slice,
                    .dstX0 = float(r.dstOffsets[0].x), .dstY0 = float(r.dstOffsets[0].y),
                    .dstX1 = float(r.dstOffsets[1].x), .dstY1 = float(r.dstOffsets[1].y),
                };
                if (sourceVolume) {
                    const float span = float(r.dstOffsets[1].z - r.dstOffsets[0].z);
                    const float position = targetVolume && span != 0 ? (float(z0 + int32_t(slice)) + 0.5f - float(r.dstOffsets[0].z)) / span
                                                                     : (float(slice) + 0.5f) / float(slices);
                    const float z = float(r.srcOffsets[0].z) + position * float(r.srcOffsets[1].z - r.srcOffsets[0].z);
                    region.srcDepth = z / float(LevelExtent(source, r.srcSubresource.mipLevel).depth);
                }
                MetaPipelines::Attachments formats;
                const uint32_t targetSlice = targetVolume ? uint32_t(z0) + slice : r.dstSubresource.baseArrayLayer + slice;
                MTLRenderPassDescriptor* d = TransferPass(target, r.dstSubresource.mipLevel, targetSlice, 1, r.dstSubresource.aspectMask,
                                                          MTLLoadActionLoad, formats);
                id<MTLRenderCommandEncoder> encoder = cb->OpenTransferPass(d);
                for (VkImageAspectFlags aspect : {VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_ASPECT_STENCIL_BIT}) {
                    if (!(r.srcSubresource.aspectMask & aspect)) continue;
                    if (!cb->device.meta->Blit(encoder, formats, texture, aspect, filter == VK_FILTER_LINEAR, region))
                        Log("scaled copy from format %d to %d failed", int(source.format), int(target.format));
                }
                [encoder endEncoding];
            }
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdResolveImage(VkCommandBuffer handle, VkImage source_, VkImageLayout, VkImage target_, VkImageLayout,
                                             uint32_t count, const VkImageResolve* regions) {
    @autoreleasepool {
        auto* cb = From<CommandBuffer>(handle);
        const auto& source = *From<Image>(source_);
        const auto& target = *From<Image>(target_);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& r = regions[i];
            const auto extent = LevelExtent(target, r.dstSubresource.mipLevel);
            const auto full = LevelExtent(source, 0);
            const bool whole = !r.dstOffset.x && !r.dstOffset.y && !r.srcOffset.x && !r.srcOffset.y && r.extent.width == extent.width &&
                               r.extent.height == extent.height && full.width == extent.width && full.height == extent.height;
            cb->NeedContents(source, PartsOf(source, r.srcSubresource), FirstUses::Reason::CopySource);
            cb->WriteContents(target, PartsOf(target, r.dstSubresource), CoversLevel(target, r.dstSubresource.mipLevel, r.dstOffset, r.extent));
            const uint32_t layers = Layers(source, r.srcSubresource.baseArrayLayer, r.srcSubresource.layerCount);
            for (uint32_t layer = 0; layer < layers; ++layer) {
                MetaPipelines::Attachments formats;
                MTLRenderPassDescriptor* d = TransferPass(source, 0, r.srcSubresource.baseArrayLayer + layer, 1, VK_IMAGE_ASPECT_COLOR_BIT,
                                                          MTLLoadActionLoad, formats);
                d.colorAttachments[0].storeAction = MTLStoreActionStoreAndMultisampleResolve;
                if (whole) {
                    d.colorAttachments[0].resolveTexture = target.texture;
                    d.colorAttachments[0].resolveLevel = r.dstSubresource.mipLevel;
                    d.colorAttachments[0].resolveSlice = r.dstSubresource.baseArrayLayer + layer;
                    [cb->OpenTransferPass(d) endEncoding];
                    continue;
                }
                MTLTextureDescriptor* t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:source.info->pixel width:full.width
                                                                                            height:full.height mipmapped:NO];
                t.storageMode = MTLStorageModePrivate;
                t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                id<MTLTexture> resolved = [cb->device.mtl newTextureWithDescriptor:t];
                if (!resolved) {
                    Log("no memory for a partial multisample resolve");
                    return;
                }
                cb->keep.push_back(resolved);
                d.colorAttachments[0].resolveTexture = resolved;
                [cb->OpenTransferPass(d) endEncoding];
                cb->Barrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
                id<MTLBlitCommandEncoder> blit = cb->OpenBlit({cb->Reads(resolved), cb->Writes(target.texture)});
                [blit copyFromTexture:resolved sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(r.srcOffset.x, r.srcOffset.y, 0)
                                     sourceSize:MTLSizeMake(r.extent.width, r.extent.height, 1) toTexture:target.texture
                               destinationSlice:r.dstSubresource.baseArrayLayer + layer destinationLevel:r.dstSubresource.mipLevel
                              destinationOrigin:MTLOriginMake(r.dstOffset.x, r.dstOffset.y, 0)];
            }
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdClearColorImage(VkCommandBuffer handle, VkImage image_, VkImageLayout, const VkClearColorValue* value,
                                                uint32_t count, const VkImageSubresourceRange* ranges) {
    @autoreleasepool {
        const auto& image = *From<Image>(image_);
        ClearImage(*From<CommandBuffer>(handle), image, {ranges, count}, [&](MTLRenderPassDescriptor* d) {
            d.colorAttachments[0].clearColor = ClearColor(*image.info, *value);
        });
    }
}

VKAPI_ATTR void VKAPI_CALL vkCmdClearDepthStencilImage(VkCommandBuffer handle, VkImage image_, VkImageLayout, const VkClearDepthStencilValue* value,
                                                       uint32_t count, const VkImageSubresourceRange* ranges) {
    @autoreleasepool {
        ClearImage(*From<CommandBuffer>(handle), *From<Image>(image_), {ranges, count}, [&](MTLRenderPassDescriptor* d) {
            d.depthAttachment.clearDepth = value->depth;
            d.stencilAttachment.clearStencil = value->stencil;
        });
    }
}

}
