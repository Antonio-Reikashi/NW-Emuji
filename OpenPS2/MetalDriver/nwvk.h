// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#import <Metal/Metal.h>

#include "translator.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace nwvk {

struct Dispatchable {
    uintptr_t loader = 0x01CDC0DE;
};

struct FormatInfo {
    MTLPixelFormat pixel = MTLPixelFormatInvalid;
    MTLVertexFormat vertex = MTLVertexFormatInvalid;
    MTLTextureSwizzleChannels swizzle = MTLTextureSwizzleChannelsDefault;
    bool swizzled = false;
    uint8_t blockWidth = 1, blockHeight = 1;
    uint8_t blockBytes = 0;
    VkImageAspectFlags aspects = VK_IMAGE_ASPECT_COLOR_BIT;
    bool compressed() const noexcept { return blockWidth > 1; }
    bool depth() const noexcept { return aspects & VK_IMAGE_ASPECT_DEPTH_BIT; }
    bool stencil() const noexcept { return aspects & VK_IMAGE_ASPECT_STENCIL_BIT; }
};

const FormatInfo& Format(VkFormat format) noexcept;
VkFormatFeatureFlags2 LinearFeatures(id<MTLDevice> device, VkFormat format) noexcept;
VkFormatFeatureFlags2 OptimalFeatures(id<MTLDevice> device, VkFormat format) noexcept;
VkFormatFeatureFlags2 BufferFeatures(id<MTLDevice> device, VkFormat format) noexcept;

enum class Api : uint32_t { Metal3 = 3, Metal4 = 4 };

struct PhysicalDevice : Dispatchable {
    id<MTLDevice> mtl = nil;
    bool metal4 = false;
};

struct Instance : Dispatchable {
    std::vector<std::unique_ptr<PhysicalDevice>> physical;
};

struct Device;
struct Queue;
struct CommandBuffer;

struct Upload {
    __unsafe_unretained id<MTLBuffer> buffer = nil;
    NSUInteger offset = 0;
    uint8_t* host = nullptr;
    uint64_t address = 0;
};

class UploadRing {
public:
    static constexpr NSUInteger BlockBytes = 4u << 20;
    explicit UploadRing(Device& device) : device_{device} {}
    ~UploadRing();
    Upload Take(NSUInteger bytes, NSUInteger align = 16);
    std::vector<id<MTLBuffer>> Detach();

private:
    Device& device_;
    std::vector<id<MTLBuffer>> used_;
    __unsafe_unretained id<MTLBuffer> current_ = nil;
    uint8_t* host_ = nullptr;
    uint64_t address_ = 0;
    NSUInteger cursor_ = 0;
    NSUInteger size_ = 0;
};

class MetaPipelines;
class ShaderCompiler;

struct NullHandles {
    uint64_t buffer = 0, sampler = 0;
};

struct Device : Dispatchable {
    PhysicalDevice* physical = nullptr;
    id<MTLDevice> mtl = nil;
    Api api = Api::Metal3;
    std::unique_ptr<Queue> queue;

    std::mutex residencyMutex;
    id<MTLResidencySet> residency = nil;
    bool residencyDirty = false;
    void MakeResident(id<MTLAllocation> allocation);
    void EndResidency(id<MTLAllocation> allocation);
    void FlushResidency();

    std::mutex uploadMutex;
    std::vector<id<MTLBuffer>> freeUploads;
    id<MTLBuffer> AcquireUpload(NSUInteger bytes);
    void ReleaseUploads(std::vector<id<MTLBuffer>>&& blocks);

    id<MTLBuffer> nullBuffer = nil;
    id<MTLSamplerState> nullSampler = nil;
    id<MTLBuffer> Zeros();
    std::mutex zerosMutex;
    id<MTLBuffer> zeros = nil;

    std::unique_ptr<ShaderCompiler> shaders;
    std::unique_ptr<MetaPipelines> meta;

    NullHandles nulls() const noexcept { return {nullBuffer.gpuAddress, nullSampler.gpuResourceID._impl}; }

    std::mutex patchMutex;
    id<MTLComputePipelineState> patchIndices = nil, patchCommands = nil, patchInstances = nil;
    std::mutex depthMutex;
    std::unordered_map<uint64_t, id<MTLDepthStencilState>> depthStates;

    Device();
    ~Device();
};

struct Memory {
    Device* device = nullptr;
    VkDeviceSize size = 0;
    uint32_t type = 0;
    id<MTLHeap> heap = nil;
    id<MTLBuffer> buffer = nil;
    uint8_t* host = nullptr;
    std::shared_ptr<struct Placement> placement;
};

struct Buffer {
    VkDeviceSize size = 0;
    VkBufferUsageFlags2 usage = 0;
    Memory* memory = nullptr;
    id<MTLBuffer> mtl = nil;
    NSUInteger base = 0;
    uint64_t address = 0;
};

struct BufferView {
    Buffer* buffer = nullptr;
    id<MTLTexture> texture = nil;
    uint64_t handle = 0;
};

struct Image {
    Device* device = nullptr;
    VkImageType type{};
    VkImageCreateFlags flags = 0;
    VkFormat format{};
    const FormatInfo* info = nullptr;
    VkExtent3D extent{};
    uint32_t levels = 1, layers = 1;
    uint32_t samples = 1;
    VkImageUsageFlags usage = 0;
    MTLTextureDescriptor* descriptor = nil;
    MTLSizeAndAlign footprint{};
    bool linear = false;
    Memory* memory = nullptr;
    NSUInteger offset = 0;
    id<MTLTexture> texture = nil;
    std::shared_ptr<struct Placement> placement;
    std::shared_ptr<struct Unwritten> unwritten;
    id<MTLTexture> As(const FormatInfo& format);
    std::mutex viewsMutex;
    std::vector<std::pair<MTLPixelFormat, id<MTLTexture>>> views;
};

struct ImageView {
    Image* image = nullptr;
    VkFormat format{};
    const FormatInfo* info = nullptr;
    VkImageViewType type{};
    VkImageSubresourceRange range{};
    id<MTLTexture> sampled = nil;
    id<MTLTexture> storage = nil;
    id<MTLTexture> attachment = nil;
    uint64_t sampledHandle = 0;
    uint64_t storageHandle = 0;
    uint32_t level = 0, slice = 0, depthPlane = 0, layerCount = 1;
};

struct Sampler {
    id<MTLSamplerState> state = nil;
    uint64_t handle = 0;
};

struct DescriptorPool {
    Device* device = nullptr;
    VkDescriptorPoolCreateFlags flags = 0;
    id<MTLBuffer> buffer = nil;
    uint8_t* host = nullptr;
    uint64_t address = 0;
    NSUInteger size = 0, cursor = 0;
    uint32_t maxSets = 0;
    std::vector<std::unique_ptr<struct DescriptorSet>> sets;
    struct Hole {
        NSUInteger offset, bytes;
    };
    std::vector<Hole> holes;
};

struct DescriptorSet {
    DescriptorPool* pool = nullptr;
    const DescriptorSetLayout* layout = nullptr;
    NSUInteger offset = 0, bytes = 0;
    uint32_t index = 0;
    uint8_t* host = nullptr;
    std::vector<const Image*> images;
    std::vector<struct DescriptorUse> uses;
    DescriptorSet();
    ~DescriptorSet();
};

struct UpdateTemplate {
    DescriptorSetLayout layout;
    VkPipelineBindPoint bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    struct Entry {
        VkDescriptorType type;
        uint32_t binding, element, count;
        size_t offset, stride;
    };
    std::vector<Entry> entries;
};

void WriteDescriptors(const NullHandles& nulls, uint64_t* out, const Image** images, std::vector<DescriptorUse>& uses, uint32_t first, VkDescriptorType type,
                      uint32_t bindingCount, uint32_t element, uint32_t count, const uint8_t* data, size_t stride,
                      const std::vector<Sampler*>& immutableSamplers) noexcept;
void WriteSet(const NullHandles& nulls, const DescriptorSetLayout& layout, uint64_t* slots, const Image** images,
              std::vector<DescriptorUse>& uses, const VkWriteDescriptorSet& write) noexcept;
void ApplyTemplate(const NullHandles& nulls, const UpdateTemplate& update, uint64_t* slots, const Image** images,
                   std::vector<DescriptorUse>& uses, const void* data) noexcept;

struct VertexBinding {
    uint32_t stride = 0;
    uint32_t divisor = 1;
    bool instanced = false;
    bool used = false;
};

struct RasterState {
    MTLPrimitiveType primitive = MTLPrimitiveTypeTriangle;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    MTLCullMode cull = MTLCullModeNone;
    bool cullBoth = false;
    MTLWinding winding = MTLWindingClockwise;
    MTLTriangleFillMode fill = MTLTriangleFillModeFill;
    bool depthClamp = false;
    bool discard = false;
    bool depthBiasEnable = false;
    float biasConstant = 0, biasClamp = 0, biasSlope = 0;
    std::array<float, 4> blendConstants{};
    uint32_t stencilFront = 0, stencilBack = 0;
    bool restart = false;
};

struct DepthStencilKey {
    uint32_t depthTest : 1 = 0;
    uint32_t depthWrite : 1 = 0;
    uint32_t depthCompare : 3 = 0;
    uint32_t stencilTest : 1 = 0;
    struct Face {
        uint32_t fail : 3 = 0, pass : 3 = 0, depthFail : 3 = 0, compare : 3 = 0;
        uint32_t readMask : 8 = 0xff, writeMask : 8 = 0xff;
        bool operator==(const Face&) const = default;
    } front, back;
    bool operator==(const DepthStencilKey&) const = default;
    uint64_t pack() const noexcept;
};
id<MTLDepthStencilState> DepthStencil(Device& device, const DepthStencilKey& key);

enum DynamicBit : uint32_t {
    DynViewport = 1u << 0,
    DynScissor = 1u << 1,
    DynLineWidth = 1u << 2,
    DynDepthBias = 1u << 3,
    DynBlendConstants = 1u << 4,
    DynStencilCompareMask = 1u << 5,
    DynStencilWriteMask = 1u << 6,
    DynStencilReference = 1u << 7,
    DynCull = 1u << 8,
    DynFrontFace = 1u << 9,
    DynTopology = 1u << 10,
    DynStride = 1u << 11,
    DynDepthTest = 1u << 12,
    DynDepthWrite = 1u << 13,
    DynDepthCompare = 1u << 14,
    DynStencilTest = 1u << 15,
    DynStencilOp = 1u << 16,
    DynDiscard = 1u << 17,
    DynDepthBiasEnable = 1u << 18,
    DynRestart = 1u << 19,
    DynViewportCount = 1u << 20,
    DynScissorCount = 1u << 21,
};

struct Pipeline {
    VkPipelineBindPoint bindPoint{};
    PipelineLayout layout;
    virtual ~Pipeline() = default;
};

struct PatchPipeline {
    std::shared_ptr<const Function> vertex, control;
    id<MTLComputePipelineState> fetch = nil, hull = nil, indices = nil;
    uint32_t inputs = 0;
    bool batchable = false;
    NSUInteger controlThreads = 0;
    std::array<uint32_t, MaxVertexBindings> instanceStrides{};
    PatchDomain domain;
};

struct GraphicsPipeline final : Pipeline {
    id<MTLRenderPipelineState> state = nil;
    std::shared_ptr<const Function> vertex, fragment;
    std::shared_ptr<PatchPipeline> patches;
    RasterState raster;
    DepthStencilKey depthStencil;
    uint32_t dynamic = 0;
    std::vector<VkViewport> viewports;
    std::vector<VkRect2D> scissors;
    std::array<VertexBinding, MaxVertexBindings> bindings;
    uint32_t bindingMask = 0;
    bool dynamicStride = false;
    uint32_t vertexSets = 0, fragmentSets = 0;
    std::array<MTLPixelFormat, MaxColors> colorFormats{};
    MTLPixelFormat depthFormat = MTLPixelFormatInvalid;
};

struct ComputePipeline final : Pipeline {
    id<MTLComputePipelineState> state = nil;
    std::shared_ptr<const Function> function;
};

struct PipelineCache;

struct RenderPass {
    struct Attachment {
        VkFormat format{};
        uint32_t samples = 1;
        VkAttachmentLoadOp load{}, stencilLoad{};
        VkAttachmentStoreOp store{}, stencilStore{};
        bool discards = false;
    };
    struct Dependency {
        VkPipelineStageFlags2 source{}, destination{};
    };
    struct Subpass {
        Dependency incoming, outgoing;
        std::vector<uint32_t> colors;
        std::vector<uint32_t> resolves;
        std::vector<uint32_t> inputs;
        uint32_t depth = VK_ATTACHMENT_UNUSED;
        uint32_t depthResolve = VK_ATTACHMENT_UNUSED;
        VkResolveModeFlagBits depthResolveMode{}, stencilResolveMode{};
    };
    std::vector<Attachment> attachments;
    std::vector<Subpass> subpasses;
};

struct Framebuffer {
    std::vector<ImageView*> views;
    VkExtent2D extent{};
    uint32_t layers = 1;
};

struct Semaphore {
    bool timeline = false;
    id<MTLSharedEvent> event = nil;
    std::atomic<uint64_t> binaryValue{0};
    std::atomic<uint64_t> scheduled{0};
};

struct Fence {
    std::mutex mutex;
    std::condition_variable changed;
    bool signaled = false;
    void Signal();
};

struct Event {
    std::atomic<bool> set{false};
};

struct QueryPool {
    VkQueryType type{};
    uint32_t count = 0;
    id<MTLBuffer> results = nil;
    uint64_t* host = nullptr;
    std::unique_ptr<std::atomic<uint64_t>[]> ready;
};

struct CommandPool {
    CommandPool();
    ~CommandPool();
    Device* device = nullptr;
    std::vector<std::unique_ptr<CommandBuffer>> buffers;
};

struct Queue : Dispatchable {
    Device* device = nullptr;
    id<MTLCommandQueue> mtl = nil;
    std::mutex mutex;
    uint64_t submitted = 0;
    std::atomic<uint64_t> completed{0};
    std::mutex completionMutex;
    std::condition_variable completion;
    uint64_t pending = 0;
    void WaitUntil(uint64_t number);
};

VkResult BuildGraphics(Device& device, PipelineCache* cache, const VkGraphicsPipelineCreateInfo& info,
                       GraphicsPipeline& out);
VkResult BuildCompute(Device& device, PipelineCache* cache, const VkComputePipelineCreateInfo& info,
                      ComputePipeline& out);

class MetaPipelines {
public:
    static std::unique_ptr<MetaPipelines> Create(Device& device);
    virtual ~MetaPipelines() = default;

    struct Attachments {
        std::array<MTLPixelFormat, MaxColors> colors{};
        MTLPixelFormat depth = MTLPixelFormatInvalid, stencil = MTLPixelFormatInvalid;
        uint32_t samples = 1;
        bool layered = false;
    };

    struct BlitRegion {
        float srcX0, srcY0, srcX1, srcY1;
        float srcDepth;
        uint32_t srcLevel, srcSlice;
        float dstX0, dstY0, dstX1, dstY1;
    };
    virtual bool Blit(id<MTLRenderCommandEncoder> encoder, const Attachments& attachments,
                      id<MTLTexture> source, VkImageAspectFlags aspect, bool linear,
                      const BlitRegion& region) = 0;

    virtual bool Clear(id<MTLRenderCommandEncoder> encoder, const Attachments& attachments,
                       VkImageAspectFlags aspects, uint32_t color, const VkClearValue& value,
                       const VkClearRect& rect) = 0;

    virtual bool Fill(id<MTLComputeCommandEncoder> encoder, id<MTLBuffer> buffer, NSUInteger offset,
                      NSUInteger bytes, uint32_t value) = 0;

    virtual bool Copy(id<MTLComputeCommandEncoder> encoder, id<MTLBuffer> source, NSUInteger sourceOffset,
                      id<MTLBuffer> target, NSUInteger targetOffset, NSUInteger bytes) = 0;

    virtual bool ExpandIndices(id<MTLComputeCommandEncoder> encoder, id<MTLBuffer> source,
                               NSUInteger sourceOffset, VkIndexType type, uint32_t count, bool fan,
                               bool restart, id<MTLBuffer> output, NSUInteger outputOffset) = 0;

    virtual bool ResolveDepthStencil(id<MTLRenderCommandEncoder> encoder, const Attachments& attachments,
                                     id<MTLTexture> source, VkImageAspectFlags aspects,
                                     VkResolveModeFlagBits depthMode, const BlitRegion& region) = 0;
};

void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));
VkResult Fail(VkResult result, const char* format, ...) __attribute__((format(printf, 2, 3)));

PFN_vkVoidFunction FindFunction(const char* name) noexcept;

}
