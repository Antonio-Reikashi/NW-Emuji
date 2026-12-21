// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#import <Metal/Metal.h>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_METAL_EXT
#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nwvk {

struct Sampler;
struct PipelineCache;

inline constexpr uint32_t MaxSets = 4;
inline constexpr uint32_t MaxPushConstants = 256;
inline constexpr uint32_t MaxVertexBindings = 16;
inline constexpr uint32_t MaxColors = 8;
inline constexpr uint32_t MaxViewports = 16;
inline constexpr uint32_t MaxPushDescriptors = 64;
inline constexpr uint32_t DescriptorSize = 8;

namespace Slot {
inline constexpr uint32_t Set0 = 0;
inline constexpr uint32_t Push = 4;
inline constexpr uint32_t Sizes = 5;
inline constexpr uint32_t Draw = 6;
inline constexpr uint32_t PatchIn = 7, PatchOut = 8, PatchParams = 9, Factors = 10, PatchData = 11;
inline constexpr uint32_t PatchIndices = 12, VertexIndices = 13, PatchBase = 14;
inline constexpr uint32_t Vertex0 = 31 - MaxVertexBindings;
}

struct DrawInfo {
    uint32_t firstVertex;
    uint32_t firstInstance;
    uint32_t drawIndex;
    uint32_t reserved;
};

template <class T, class Handle>
inline T* From(Handle handle) noexcept {
    return reinterpret_cast<T*>(handle);
}
template <class Handle, class T>
inline Handle To(T* object) noexcept {
    return reinterpret_cast<Handle>(object);
}

struct SetLayoutBinding {
    VkDescriptorType type{};
    uint32_t count = 0;
    VkShaderStageFlags stages = 0;
    uint32_t slot = 0;
    std::vector<Sampler*> immutableSamplers;
};

struct DescriptorSetLayout {
    std::vector<SetLayoutBinding> bindings;
    uint32_t slots = 0;
    bool push = false;
    static uint32_t SlotsPerDescriptor(VkDescriptorType type) noexcept;
    uint32_t bytes() const noexcept { return slots * DescriptorSize; }
};

struct PipelineLayout {
    std::array<DescriptorSetLayout, MaxSets> sets;
    uint32_t setCount = 0;
    uint32_t pushBytes = 0;
};

struct ShaderModule {
    std::vector<uint32_t> code;
    uint64_t hash = 0;
};

struct PatchDomain {
    uint32_t points = 0;
    bool quad = false, clockwise = false;
    MTLTessellationPartitionMode partition = MTLTessellationPartitionModeInteger;
};

bool PatchModes(const VkPipelineShaderStageCreateInfo& control, const VkPipelineShaderStageCreateInfo& evaluation,
                PatchDomain& domain, std::string& error);

struct PatchField {
    uint32_t location, component, lanes, builtin;
    bool perPatch;
};

struct Program;

struct Function {
    id<MTLFunction> mtl = nil;
    std::shared_ptr<const Program> program;
    uint32_t setMask = 0;
    bool usesPush = false;
    bool usesDrawInfo = false;
    bool writesPointSize = false;
    bool writesLayer = false;
    std::vector<PatchField> outputs;
    uint32_t pointBytes = 0, patchBytes = 0;
    MTLSize localSize{1, 1, 1};
};

class ShaderCompiler {
public:
    struct Options {
        PatchDomain domain;
        const Function* previous = nullptr;
        bool pointTopology = false;
        bool disableRasterization = false;
        uint32_t colorMask = 0xff;
        uint32_t samples = 1;
        bool alphaToOne = false;
        bool sampleShading = false;
        uint32_t sampleMask = ~0u;
        VkLogicOp logicOp = VK_LOGIC_OP_COPY;
        std::array<MTLPixelFormat, MaxColors> logicFormats{};
    };
    static std::unique_ptr<ShaderCompiler> Create(id<MTLDevice> gpu);
    virtual ~ShaderCompiler() = default;
    virtual std::shared_ptr<const Function> Compile(const VkPipelineShaderStageCreateInfo& stage,
                                                    const PipelineLayout& layout,
                                                    const Options& options, std::string& error,
                                                    const PipelineCache* cache = nullptr) = 0;
};

}
