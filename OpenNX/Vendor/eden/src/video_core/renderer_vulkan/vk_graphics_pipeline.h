// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <type_traits>
#include <vector>

#include "video_core/renderer_vulkan/vk_pipeline_workers.h"
#include "shader_recompiler/shader_info.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/pipeline_helper.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_descriptor_buffer.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_geometry_scratch.h"
#include "video_core/renderer_vulkan/vk_position_limit.h"
#include "video_core/renderer_vulkan/vk_query_cache.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace VideoCore {
class ShaderNotify;
}

namespace Vulkan {

struct GraphicsPipelineCacheKey {
    std::array<u64, 6> unique_hashes;
    FixedPipelineState state;

    size_t Hash() const noexcept;

    bool operator==(const GraphicsPipelineCacheKey& rhs) const noexcept;

    bool operator!=(const GraphicsPipelineCacheKey& rhs) const noexcept {
        return !operator==(rhs);
    }

    size_t Size() const noexcept {
        return sizeof(unique_hashes) + state.Size();
    }
};
static_assert(std::has_unique_object_representations_v<GraphicsPipelineCacheKey>);
static_assert(std::is_trivially_copyable_v<GraphicsPipelineCacheKey>);
static_assert(std::is_trivially_constructible_v<GraphicsPipelineCacheKey>);

} // namespace Vulkan

namespace std {
template <>
struct hash<Vulkan::GraphicsPipelineCacheKey> {
    size_t operator()(const Vulkan::GraphicsPipelineCacheKey& k) const noexcept {
        return k.Hash();
    }
};
} // namespace std

namespace Vulkan {

class Device;
class PipelineStatistics;

struct GeometryStageEmulation {
    enum class Mode : u8 {
        None,
        Writes,
        Emit,
    };

    Mode mode{};
    vk::ShaderModule compute;
    vk::ShaderModule replay_vertex;
    Shader::PrimitiveAssembly assembly{};
    u32 input_vertices{};
    u32 invocations{};
    u32 output_vertices{};
    u32 record_words{};
    u32 emitted_record_words{};
    VkPrimitiveTopology output_topology{};

    [[nodiscard]] u32 NumBindings() const noexcept {
        return mode == Mode::None ? 0 : (mode == Mode::Emit ? 4 : 2);
    }
};
struct LeftOutDraws {
    void Count(u32 frame, const Tegra::Engines::Maxwell3D::Regs& regs, bool fills) noexcept;

    void Continue(const LeftOutDraws& earlier) noexcept;

    MissedDraws latest;
    u32 total{};
    std::chrono::steady_clock::time_point since;
    struct {
        u32 width{}, height{}, format{};
        bool fills{};
    } target;
};

class RenderPassCache;
class RescalingPushConstant;
class RenderAreaPushConstant;
class Scheduler;

class GraphicsPipeline {
    static constexpr size_t NUM_STAGES = Tegra::Engines::Maxwell3D::Regs::MaxShaderStage;

public:
    explicit GraphicsPipeline(
        Scheduler& scheduler, BufferCache& buffer_cache, TextureCache& texture_cache,
        vk::PipelineCache& pipeline_cache, VideoCore::ShaderNotify* shader_notify,
        const Device& device, DescriptorPool& descriptor_pool,
        GuestDescriptorQueue& guest_descriptor_queue,
        DescriptorBufferRing& descriptor_buffer_ring, PipelineWorkers* worker_thread,
        PipelineStatistics* pipeline_statistics, RenderPassCache& render_pass_cache,
        const GraphicsPipelineCacheKey& key, std::array<vk::ShaderModule, NUM_STAGES> stages,
        const std::array<const Shader::Info*, NUM_STAGES>& infos,
        GeometryStageEmulation geometry = {}, GeometryScratch* geometry_scratch = nullptr);

    bool HasDynamicVertexInput() const noexcept { return key.state.dynamic_vertex_input; }
    bool SupportsAlphaToCoverage() const noexcept {
        return fragment_has_color0_output;
    }

    bool SupportsAlphaToOne() const noexcept {
        return fragment_has_color0_output;
    }

    bool UsesExtendedDynamicState() const noexcept {
        return key.state.extended_dynamic_state != 0;
    }
    GraphicsPipeline& operator=(GraphicsPipeline&&) noexcept = delete;
    GraphicsPipeline(GraphicsPipeline&&) noexcept = delete;

    GraphicsPipeline& operator=(const GraphicsPipeline&) = delete;
    GraphicsPipeline(const GraphicsPipeline&) = delete;

    const GraphicsPipelineCacheKey& CacheKey() const noexcept { return key; }

    void AddTransition(GraphicsPipeline* transition, const GraphicsPipelineCacheKey& requested);

    bool Configure(bool is_indexed) {
        if (IsBuilt() && !IsBound()) return false;
        return configure_func(this, is_indexed);
    }

    [[nodiscard]] bool SelectsViewport() const noexcept {
        return selects_viewport;
    }

    /// True when a shader samples a texture whose handle arrives as a vertex attribute.
    [[nodiscard]] bool UsesAttributeHandle() const noexcept {
        return uses_attribute_handle;
    }

    /// Handle bound to those textures by the next Configure.
    void SetFirstInstance(u32 first) noexcept {
        first_instance = first;
    }

    void SetAttributeHandle(u32 handle) noexcept {
        attribute_handle = handle;
    }

    [[nodiscard]] GraphicsPipeline* Next(const GraphicsPipelineCacheKey& current_key) noexcept {
        if (key == current_key) {
            return this;
        }
        const auto it{std::find(transition_keys.begin(), transition_keys.end(), current_key)};
        return it != transition_keys.end() ? transitions[std::distance(transition_keys.begin(), it)]
                                           : nullptr;
    }

    [[nodiscard]] bool IsBound() const noexcept {
        return static_cast<bool>(pipeline);
    }

    [[nodiscard]] bool IsBuilt() const noexcept {
        return is_built.load(std::memory_order_acquire);
    }

    bool WaitUntilBuilt(std::chrono::nanoseconds limit) {
        std::unique_lock lock{build_mutex};
        return build_condvar.wait_for(lock, limit, [this] { return IsBuilt(); });
    }

    LeftOutDraws missed;

    void ReportMissed() noexcept;

    [[nodiscard]] bool WasMissed() const noexcept {
        return missed.total != 0;
    }

    [[nodiscard]] float MissedFor() const noexcept {
        return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - missed.since).count();
    }

    /// A stage writes memory (storage buffers, images, global memory)
    [[nodiscard]] bool HasSideEffects() const noexcept {
        return has_side_effects;
    }

    template <typename Spec>
    static auto MakeConfigureSpecFunc() {
        return [](GraphicsPipeline* pl, bool is_indexed) { return pl->ConfigureImpl<Spec>(is_indexed); };
    }

    void SetEngine(Tegra::Engines::Maxwell3D* maxwell3d_, Tegra::MemoryManager* gpu_memory_) {
        maxwell3d = maxwell3d_;
        gpu_memory = gpu_memory_;
    }

    [[nodiscard]] bool EmulatesGeometry() const noexcept {
        return geometry.mode != GeometryStageEmulation::Mode::None;
    }

    [[nodiscard]] bool EmitsGeometry() const noexcept {
        return geometry.mode == GeometryStageEmulation::Mode::Emit;
    }

    void SetGeometryInstances(u32 instances) noexcept {
        geometry_instances = instances;
    }

    void RecordGeometryStage(QueryCache& queries);

private:
    struct GeometryDraw {
        Shader::Backend::SPIRV::GeometryLayout layout{};
        std::array<u32, NUM_TEXTURE_AND_IMAGE_SCALING_WORDS> rescaling{};
        u32 instances{};
        u32 num_vertices{};
        u32 first{};
        u32 base_vertex{};
        u32 base_instance{};
        bool is_indexed{};
        GeometryScratch::Range records{};
        GeometryScratch::Range indices{};
        GeometryScratch::Range out_vertices{};
        GeometryScratch::Range out_indices{};
    };

    bool PrepareGeometryDraw(bool is_indexed);

    std::optional<std::pair<u32, u32>> IndexRange(u32 index_size);

    void RecordGeometryCompute();

    [[nodiscard]] PositionLimit CurrentPositionLimit(bool scaled) const;

    template <typename Spec>
    bool ConfigureImpl(bool is_indexed);

    bool ConfigureDraw(const RescalingPushConstant& rescaling,
                       const RenderAreaPushConstant& render_are);

    vk::Pipeline MakePipeline(VkRenderPass render_pass, bool capture = false);

    void Validate();

    const GraphicsPipelineCacheKey key;
    Tegra::Engines::Maxwell3D* maxwell3d;
    Tegra::MemoryManager* gpu_memory;
    const Device& device;
    TextureCache& texture_cache;
    BufferCache& buffer_cache;
    vk::PipelineCache& pipeline_cache;
    Scheduler& scheduler;
    GuestDescriptorQueue& guest_descriptor_queue;
    DescriptorBufferRing& descriptor_buffer_ring;

    bool (*configure_func)(GraphicsPipeline*, bool){};

    std::vector<GraphicsPipelineCacheKey> transition_keys;
    std::vector<GraphicsPipeline*> transitions;

    std::array<vk::ShaderModule, NUM_STAGES> spv_modules;

    std::array<Shader::Info, NUM_STAGES> stage_infos;
    std::array<u32, 5> enabled_uniform_buffer_masks{};
    VideoCommon::UniformBufferSizes uniform_buffer_sizes{};
    u32 num_descriptor_entries{};
    size_t num_image_elements{};
    u32 num_textures{};
    u32 first_instance{};
    u32 attribute_handle{};
    bool uses_attribute_handle{};
    bool fragment_has_color0_output{};
    bool selects_viewport{};

    vk::DescriptorSetLayout descriptor_set_layout;
    DescriptorAllocator descriptor_allocator;
    vk::PipelineLayout pipeline_layout;
    vk::DescriptorUpdateTemplate descriptor_update_template;
    vk::Pipeline pipeline;

    DescriptorBufferLayout descriptor_buffer_layout;
    std::vector<DescriptorUpdateEntry> last_descriptor_payload;
#ifdef NW_METAL_PRESENT
    u64 last_set_tick{};
#endif
    bool has_side_effects{false};
    bool writes_in_vertex_only{false};
    VkDeviceSize last_descriptor_buffer_offset{};
    u32 last_descriptor_buffer_chunk{};
    u64 last_descriptor_buffer_generation{};

    std::condition_variable build_condvar;
    std::mutex build_mutex;
    std::atomic_bool is_built{false};
    bool uses_push_descriptor{false};
    bool uses_descriptor_buffer{false};

    GeometryStageEmulation geometry;
    GeometryScratch* geometry_scratch{};
    GeometryDraw geometry_draw;
    u32 geometry_instances{};
    bool reported_geometry_draw{};
    bool reported_indirect{};
    std::vector<u8> geometry_index_bytes;
    vk::PipelineLayout geometry_layout;
    vk::Pipeline geometry_pipeline;
    vk::Pipeline capture_pipeline;
    VkDescriptorSet geometry_descriptor_set{};
};

} // namespace Vulkan
