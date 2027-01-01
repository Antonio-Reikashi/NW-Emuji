// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "nwvk.h"
#include "unwritten.h"

#include <utility>

namespace nwvk {

struct CommandBuffer : Dispatchable {
    explicit CommandBuffer(Device& device);
    ~CommandBuffer();

    Device& device;
    CommandPool* pool = nullptr;

    void Begin();
    void End();
    void Discard();
    id<MTLCommandBuffer> Take(uint64_t submission, std::vector<id<MTLBuffer>>& uploads, std::vector<id>& keep);

    id<MTLRenderCommandEncoder> render = nil;
    id<MTLComputeCommandEncoder> compute = nil;
    id<MTLBlitCommandEncoder> blit = nil;
    void EndEncoder();
    id<MTLComputeCommandEncoder> OpenCompute();
    struct Use {
        const void* store = nullptr;
        uint64_t first = 0, end = 0;
        bool write = false;
    };
    static Use Reads(id<MTLBuffer> buffer, NSUInteger offset, NSUInteger size);
    static Use Writes(id<MTLBuffer> buffer, NSUInteger offset, NSUInteger size);
    static Use Reads(id<MTLTexture> texture);
    static Use Writes(id<MTLTexture> texture);
    bool SplitsBlit(std::initializer_list<Use> uses);
    bool CopiesInCompute(std::initializer_list<Use> uses, NSUInteger bytes);
    id<MTLBlitCommandEncoder> OpenBlit(std::initializer_list<Use> uses);
    std::vector<Use> blitUses;
    size_t blitOrdered = 0;
    MTLStages blitWaits = 0;
    id<MTLRenderCommandEncoder> OpenTransferPass(MTLRenderPassDescriptor* descriptor);
    bool OpenRender();

    enum Stage : uint32_t { Vertex, Fragment, Dispatch, Transfer, StageCount };
    std::array<MTLStages, StageCount> pending{};
    std::array<MTLStages, StageCount> pendingAttachments{};
    void Barrier(VkPipelineStageFlags2 source, VkPipelineStageFlags2 destination, bool attachmentsOnly = false);
    void FoldAttachmentBarriers();
    bool ReadsTargets() const;
    DepthStencilKey EffectiveDepth() const;
    MTLStages TakePending(Stage stage) { return std::exchange(pending[stage], MTLStages{0}); }

    struct BoundBuffer {
        __unsafe_unretained id<MTLBuffer> buffer = nil;
        NSUInteger offset = 0;
        uint32_t stride = 0;
    };
    struct BoundSets {
        std::array<BoundBuffer, MaxSets> sets{};
        std::array<std::vector<uint64_t>, MaxSets> pushed;
        std::array<std::vector<const Image*>, MaxSets> pushedImages;
        std::array<const std::vector<const Image*>*, MaxSets> images{};
        std::array<std::vector<DescriptorUse>, MaxSets> pushedUses;
        std::array<const std::vector<DescriptorUse>*, MaxSets> uses{};
    };

    FirstUses firstUses;
    static bool Open(const Image& image) { return image.unwritten && image.unwritten->Open(); }
    void NeedContents(const std::shared_ptr<Unwritten>& image, const PartRange& range, FirstUses::Reason reason);
    void NeedContents(const Image& image, const PartRange& range, FirstUses::Reason reason) {
        if (Open(image)) NeedContents(image.unwritten, range, reason);
    }
    void WriteContents(const Image& image, const PartRange& range, bool all) {
        if (!Open(image)) return;
        if (all) firstUses.Fill(image.unwritten, range);
        else NeedContents(image.unwritten, range, FirstUses::Reason::Partial);
    }
    void DiscardContents(const Image& image, const PartRange& range) {
        if (!Open(image)) return;
        firstUses.Discard(image.unwritten, range);
        dirtySets = dirtyComputeSets = ~0u;
    }
    void NeedSets(const BoundSets& bound, uint32_t count);

    struct Pass {
        const RenderPass* pass = nullptr;
        const Framebuffer* framebuffer = nullptr;
        std::vector<ImageView*> views;
        std::vector<VkClearValue> clears;
        VkRect2D area{};
        uint32_t subpass = 0;
        bool active = false;
        bool started = false;
        std::vector<VkImageAspectFlags> pendingClears;
    } current;
    struct Targets {
        std::vector<ImageView*> colors, resolves;
        ImageView* depth = nullptr;
        bool depthWritten = false;
        ImageView* depthResolve = nullptr;
        bool depthResolvePass = false;
        VkResolveModeFlagBits depthMode{}, stencilMode{};
        std::array<MTLStoreAction, MaxColors> colorStore{};
        MTLStoreAction depthStore = MTLStoreActionStore, stencilStore = MTLStoreActionStore;
        VkExtent2D extent{};
        uint32_t layers = 1, samples = 1;
        MetaPipelines::Attachments formats;
        __unsafe_unretained id<MTLBuffer> visibility = nil;
    } targets;
    bool renderSuspended = false;
    bool renderContinued = false;
    void BeginPass(const RenderPass& pass, const Framebuffer& framebuffer, VkRect2D area, std::span<const VkClearValue> clears,
                   std::span<const VkImageView> attachments);
    void EndPass();
    bool SameTargets() const;
    void ResolveDepth(const Targets& finished);

    enum Dirty : uint32_t {
        DirtyPipeline = 1u << 0,
        DirtyDepth = 1u << 1,
        DirtyRaster = 1u << 2,
        DirtyBias = 1u << 3,
        DirtyBlend = 1u << 4,
        DirtyViewport = 1u << 5,
        DirtyScissor = 1u << 6,
        DirtyReference = 1u << 7,
        DirtyPush = 1u << 8,
        DirtyAll = ~0u,
    };
    uint32_t dirty = DirtyAll;
    uint32_t dirtyVertex = ~0u;
    uint32_t dirtySets = ~0u, dirtyComputeSets = ~0u;
    bool dirtyCompute = true, dirtyComputePush = true;

    const GraphicsPipeline* graphics = nullptr;
    const ComputePipeline* computePipeline = nullptr;

    RasterState raster;
    DepthStencilKey depthStencil;
    DepthStencilKey encodedDepth;
    std::array<MTLViewport, MaxViewports> viewports{};
    std::array<VkRect2D, MaxViewports> scissors{};
    uint32_t viewportCount = 1, scissorCount = 1;

    std::array<BoundBuffer, MaxVertexBindings> vertices{};
    std::array<NSUInteger, MaxVertexBindings> vertexBytes{};
    BoundSets graphicsSets, computeSets;
    std::array<uint8_t, MaxPushConstants> push{};
    uint32_t pushBytes = 0;

    __unsafe_unretained id<MTLBuffer> indexBuffer = nil;
    NSUInteger indexOffset = 0, indexBytes = 0;
    VkIndexType indexType = VK_INDEX_TYPE_UINT16;

    std::array<__unsafe_unretained id<MTLBuffer>, 31> encodedVertex{}, encodedFragment{}, encodedCompute{};

    struct {
        QueryPool* pool = nullptr;
        uint32_t index = 0;
        bool precise = false;
        bool active = false;
        bool dirty = false;
    } query;
    id<MTLBuffer> lastVisibility = nil;
    std::vector<std::pair<QueryPool*, uint32_t>> finishedQueries;

    BoundSets& Bound(VkPipelineBindPoint point) { return point == VK_PIPELINE_BIND_POINT_COMPUTE ? computeSets : graphicsSets; }
    uint32_t& DirtySets(VkPipelineBindPoint point) { return point == VK_PIPELINE_BIND_POINT_COMPUTE ? dirtyComputeSets : dirtySets; }
    uint64_t* PushSet(VkPipelineBindPoint point, const DescriptorSetLayout& layout, uint32_t set);
    void CommitPushSet(VkPipelineBindPoint point, uint32_t set);

    Upload patchStorage{};
    NSUInteger patchCapacity = 0;
    id<MTLBuffer> patchFault = nil;
    void DrawPatches(uint32_t count, uint32_t instances, uint32_t first, int32_t base, uint32_t firstInstance, bool indexed,
                     const Buffer* indirect = nullptr, NSUInteger argsAt = 0, uint32_t drawID = 0);
    struct PatchState {
        std::array<BoundBuffer, MaxSets> sets;
        std::array<uint8_t, MaxPushConstants> push;
        RasterState raster;
        DepthStencilKey depth;
        std::array<MTLViewport, MaxViewports> viewports;
        std::array<VkRect2D, MaxViewports> scissors;
        uint32_t viewportCount, scissorCount, changed, changedSets;
    };
    struct PatchDraw {
        PatchState state;
        std::array<BoundBuffer, MaxVertexBindings> vertices;
        __unsafe_unretained id<MTLBuffer> indices;
        NSUInteger indexOffset, start, attributes, points, data, factors, factorStride;
        std::array<uint32_t, 4> indexArgs, params;
        DrawInfo draw;
        uint32_t count;
        bool nativeIndices, expand;
    };
    std::vector<PatchDraw> patchDraws;
    NSUInteger patchUsed = 0;
    bool CanBatchPatches() const;
    PatchState SavePatchState() const;
    void RestorePatchState(const PatchState& state);
    void FlushPatches();
    bool PrepareDraw(bool setsReady = false);
    bool PrepareDispatch();
    void SetDrawInfo(uint32_t firstVertex, uint32_t firstInstance, uint32_t drawIndex);
    void InvalidateEncoderState();
    void ClearRects(VkImageAspectFlags aspects, uint32_t color, const VkClearValue& value, const VkClearRect& rect);

    UploadRing uploads;
    id<MTLCommandBuffer> mtl = nil;
    std::vector<id> keep;
    uint32_t encoders = 0;
};

}
