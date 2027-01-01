// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <type_traits>
#include "common/container/unordered_map.h"
#include <vector>
#include <unordered_set>

#include "common/common_types.h"
#include "common/thread_worker.h"
#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/value.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "shader_recompiler/host_translate_info.h"
#include "shader_recompiler/object_pool.h"
#include "shader_recompiler/profile.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/renderer_vulkan/recorded_programs.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_compute_pipeline.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_missed_draws.h"
#ifdef NW_METAL_PRESENT
#include "video_core/renderer_vulkan/vk_recorded_failures.h"
#endif
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/shader_cache.h"

namespace Shader::IR {
struct Program;
}

namespace VideoCore {
class ShaderNotify;
}

namespace Vulkan {

using Maxwell = Tegra::Engines::Maxwell3D::Regs;

struct ComputePipelineCacheKey {
    u64 unique_hash;
    u32 shared_memory_size;
    std::array<u32, 3> workgroup_size;

    size_t Hash() const noexcept;

    bool operator==(const ComputePipelineCacheKey& rhs) const noexcept;

    bool operator!=(const ComputePipelineCacheKey& rhs) const noexcept {
        return !operator==(rhs);
    }
};
static_assert(std::has_unique_object_representations_v<ComputePipelineCacheKey>);
static_assert(std::is_trivially_copyable_v<ComputePipelineCacheKey>);
static_assert(std::is_trivially_constructible_v<ComputePipelineCacheKey>);

} // namespace Vulkan

namespace std {

template <>
struct hash<Vulkan::ComputePipelineCacheKey> {
    size_t operator()(const Vulkan::ComputePipelineCacheKey& k) const noexcept {
        return k.Hash();
    }
};

} // namespace std

namespace Vulkan {

class ComputePipeline;
class DescriptorPool;
class MemoryAllocator;
class Device;
class PipelineStatistics;
class RenderPassCache;
class Scheduler;

using VideoCommon::ShaderInfo;

struct TranslatedGraphics;

struct ShaderPools {
    void ReleaseContents() {
        flow_block.ReleaseContents();
        block.ReleaseContents();
        inst.ReleaseContents();
    }

    Shader::ObjectPool<Shader::IR::Inst> inst{8192};
    Shader::ObjectPool<Shader::IR::Block> block{32};
    Shader::ObjectPool<Shader::Maxwell::Flow::Block> flow_block{32};
};

class PipelineCache : public VideoCommon::ShaderCache {
public:
    explicit PipelineCache(Tegra::MaxwellDeviceMemoryManager& device_memory_, const Device& device,
                           Scheduler& scheduler, DescriptorPool& descriptor_pool,
                           GuestDescriptorQueue& guest_descriptor_queue,
                           DescriptorBufferRing& descriptor_buffer_ring,
                           RenderPassCache& render_pass_cache, BufferCache& buffer_cache,
                           TextureCache& texture_cache, VideoCore::ShaderNotify& shader_notify_,
                           MemoryAllocator& memory_allocator);
    ~PipelineCache();

    [[nodiscard]] GraphicsPipeline* CurrentGraphicsPipeline();

    [[nodiscard]] bool HasUnfinishedCompiles() const;

    enum class MissingPipeline { None, Stages, Translation, Compiling };
    [[nodiscard]] MissingPipeline LastMissingPipeline() const noexcept {
        return last_missing;
    }
    [[nodiscard]] const GraphicsPipelineCacheKey& CurrentGraphicsKey() const noexcept {
        return graphics_key;
    }

    [[nodiscard]] ComputePipeline* CurrentComputePipeline();

    void FlushIdleDriverCache();

    void TickFrame() {
        ++frame;
        frame_wait = {};
        PublishTranslated();
        if (live.created != 0 || live.left_out != 0) {
            ReportLiveBuilds();
        }
    }
    void LoadDiskResources(u64 title_id, std::stop_token stop_loading,
                           const VideoCore::DiskResourceLoadCallback& callback);

private:
    [[nodiscard]] GraphicsPipeline* CurrentGraphicsPipelineSlowPath();

    [[nodiscard]] GraphicsPipeline* BuiltPipeline(GraphicsPipeline* pipeline) noexcept;

    [[nodiscard]] bool MustDraw(bool stores) const;

    struct LateTranslation;

    [[nodiscard]] bool TranslateLater();

    void PublishTranslated() {
        if (late_done.load(std::memory_order_relaxed) != 0) [[unlikely]] {
            PublishLate();
        }
    }
    void PublishLate();
    void Publish(LateTranslation& job);

    using GraphicsHandle = std::unique_ptr<GraphicsPipeline>;

    GraphicsHandle CreateGraphicsPipeline();

    GraphicsHandle CreateGraphicsPipeline(
        ShaderPools& pools, const GraphicsPipelineCacheKey& key,
        std::span<Shader::Environment* const> envs, PipelineStatistics* statistics,
        bool build_in_parallel, RecordedPrograms::Stages* translated = nullptr);

    GraphicsHandle BuildGraphicsPipeline(const GraphicsPipelineCacheKey& key, TranslatedGraphics& result,
                                         PipelineStatistics* statistics, bool build_in_parallel,
                                         RecordedPrograms::Stages* translated);

    void RecordPipeline(const GraphicsPipelineCacheKey& key, const GraphicsPipeline& pipeline,
                        GraphicsEnvironments& environments);

    GraphicsHandle CreateGraphicsPipeline(const GraphicsPipelineCacheKey& key,
                                          const RecordedPrograms::Stages& stages,
                                          PipelineStatistics* statistics);

    std::unique_ptr<ComputePipeline> CreateComputePipeline(const ComputePipelineCacheKey& key,
                                                           const RecordedPrograms::Stages& stages,
                                                           PipelineStatistics* statistics);

    std::unique_ptr<ComputePipeline> CreateComputePipeline(const ComputePipelineCacheKey& key,
                                                           const ShaderInfo* shader);

    std::unique_ptr<ComputePipeline> CreateComputePipeline(ShaderPools& pools,
                                                           const ComputePipelineCacheKey& key,
                                                           Shader::Environment& env,
                                                           PipelineStatistics* statistics,
                                                           bool build_in_parallel,
                                                           RecordedPrograms::Stages* translated = nullptr);

    void SerializeVulkanPipelineCache(const std::filesystem::path& filename,
                                      const vk::PipelineCache& pipeline_cache, u32 cache_version);

    vk::PipelineCache LoadVulkanPipelineCache(const std::filesystem::path& filename,
                                              u32 expected_cache_version);

    void QueueVulkanPipelineCacheFlush();

    const Device& device;
    Scheduler& scheduler;
    DescriptorPool& descriptor_pool;
    GuestDescriptorQueue& guest_descriptor_queue;
    DescriptorBufferRing& descriptor_buffer_ring;
    RenderPassCache& render_pass_cache;
    BufferCache& buffer_cache;
    TextureCache& texture_cache;
    VideoCore::ShaderNotify& shader_notify;
    bool use_vulkan_pipeline_cache{};
    GeometryScratch geometry_scratch;

    GraphicsPipelineCacheKey graphics_key{};
    GraphicsPipeline* current_pipeline{};
    MissingPipeline last_missing{};

    ::Common::unordered_map<ComputePipelineCacheKey, std::unique_ptr<ComputePipeline>> compute_cache;
    ::Common::unordered_map<GraphicsPipelineCacheKey, GraphicsHandle> graphics_cache;

    std::unordered_set<GraphicsPipelineCacheKey> predicted;
#ifdef NW_METAL_PRESENT
    RecordedFailures<GraphicsPipelineCacheKey> recorded_failures;
#endif
    ShaderPools main_pools;

    Shader::Profile profile;
    Shader::HostTranslateInfo host_info;

    std::filesystem::path pipeline_cache_filename;

    std::filesystem::path vulkan_pipeline_cache_filename;
    vk::PipelineCache vulkan_pipeline_cache;
    size_t pipelines_since_flush{};
    std::chrono::steady_clock::time_point last_pipeline{};
    void TryDriverCacheFlush();
    std::chrono::steady_clock::time_point last_flush{};
    std::atomic<size_t> last_cache_size{};
    std::atomic_bool flush_in_flight{};
    std::mutex vulkan_cache_file_mutex;

    void LimitCompilations(u32 count) const;

    struct LiveBuilds {
        std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
        u32 created{};
        u32 left_out{};
        std::chrono::nanoseconds translating{}, longest{};
        std::vector<float> missed;
    };
    void ReportLiveBuilds();

    LiveBuilds live;
    bool live_active{};
    u32 frame{1};
    SplitDepth split_depth;
    std::chrono::nanoseconds frame_wait{};
    PipelineWorkers workers;
    Common::ThreadWorker serialization_thread;
    mutable std::mutex abandoned_mutex;
    std::vector<std::unique_ptr<Common::ThreadWorker>> abandoned_preloads;
    DynamicFeatures dynamic_features;

    ::Common::unordered_map<GraphicsPipelineCacheKey, std::shared_ptr<LateTranslation>> late;
    std::atomic<u32> late_done{};
    Common::StatefulThreadWorker<ShaderPools> translators;
};

} // namespace Vulkan
