// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <thread>
#include <unordered_set>
#include <vector>
#include <bit>
#include <optional>
#include <numeric>
#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/scope_exit.h"
#include "common/thread_worker.h"
#include "shader_recompiler/environment.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "shader_recompiler/program_header.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/memory_manager.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/pipeline_helper.h"
#include "video_core/renderer_vulkan/pipeline_statistics.h"
#include "video_core/renderer_vulkan/shader_translation.h"
#include "video_core/renderer_vulkan/vk_compute_pipeline.h"
#include "video_core/renderer_vulkan/vk_descriptor_pool.h"
#include "video_core/renderer_vulkan/vk_missed_draws.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_raster_forecast.h"
#ifdef NW_METAL_PRESENT
#include "nx_core/nw_shader_iostore.h"
#include "nx_core/nw_thermal.h"
#endif
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/shader_cache.h"
#include "video_core/shader_environment.h"
#include "video_core/shader_notify.h"
#include "video_core/surface.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/gpu_logging/gpu_logging.h"

#ifdef __ANDROID__
#include "../../android/app/src/main/jni/android_settings.h"
#endif

namespace Vulkan {

namespace {
using VideoCommon::ComputeEnvironment;
using VideoCommon::FileEnvironment;
using VideoCommon::GenericEnvironment;
using VideoCommon::GraphicsEnvironment;

constexpr u32 CACHE_VERSION = 19;
constexpr size_t VULKAN_CACHE_FLUSH_PIPELINES = 128;
constexpr size_t VULKAN_CACHE_FLUSH_MIN_SECONDS = 30;
constexpr std::array<char, 8> VULKAN_CACHE_MAGIC_NUMBER{'y', 'u', 'z', 'u', 'v', 'k', 'c', 'h'};

template <typename Container>
auto MakeSpan(Container& container) {
    return std::span(container.data(), container.size());
}

bool FastPreparation() {
#ifdef NW_METAL_PRESENT
    return NX::Thermal::Level() < 2;
#else
    return false;
#endif
}

void PlacePreparation() {
#ifdef NW_METAL_PRESENT
    thread_local bool awaited = false;
    if (const bool cool = FastPreparation(); cool != awaited) {
        awaited = cool;
        if (cool) {
            Common::SetCurrentThreadToAwaitedWork();
        } else {
            Common::SetCurrentThreadPriority(Common::ThreadPriority::Low);
        }
    }
#endif
}

class PreparationClock {
public:
    struct Totals {
        std::atomic<u64> elapsed{};
        std::atomic<u64> worked{};
    };
    explicit PreparationClock(Totals& totals_) : totals{totals_} {}
    ~PreparationClock() {
        totals.elapsed += static_cast<u64>((std::chrono::steady_clock::now() - start).count());
        totals.worked += ThreadTime() - cpu;
    }

private:
    static u64 ThreadTime() {
#ifdef _WIN32
        return 0;
#else
        timespec time{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time);
        return static_cast<u64>(time.tv_sec) * 1'000'000'000 + static_cast<u64>(time.tv_nsec);
#endif
    }
    Totals& totals;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    u64 cpu = ThreadTime();
};

bool ReserveComputeWorker() {
#ifdef NW_METAL_PRESENT
    return NX::ShaderInventory::reserve_compute.load();
#else
    return false;
#endif
}

size_t GetTotalPipelineWorkers() {
    const size_t max_core_threads =
        std::max<size_t>(static_cast<size_t>(std::thread::hardware_concurrency()), 2ULL) - 1ULL;
#ifdef __ANDROID__
    const int configured = AndroidSettings::values.pipeline_worker_count.GetValue();
    const int clamped = std::clamp(configured, 2, 8);
    const size_t desired = static_cast<size_t>(clamped);
    if (desired == 0) {
        return 1ULL;
    }
    return std::min(max_core_threads, desired);
#else
    return max_core_threads;
#endif
}

size_t GetLivePipelineWorkers(const Device& device) {
    constexpr size_t WaitingBuilds = 16;
    if (device.HasBrokenParallelShaderCompiling()) {
        return 1;
    }
    return device.IsMetalDriver() ? WaitingBuilds + 1 : GetTotalPipelineWorkers();
}

constexpr u32 LiveCompilations = 4;

constexpr size_t LiveTranslators = 2;
constexpr size_t MaxLateTranslations = 64;

} // Anonymous namespace

struct PipelineCache::LateTranslation {
    enum class State : u8 {
        Waiting,
        Running,
        Done,
        Failed,
    };

    GraphicsPipelineCacheKey key;
    GraphicsEnvironments environments;
    std::optional<VideoCommon::GraphicsSnapshot> snapshot;
    TranslatedGraphics translated;
    std::atomic<State> state{State::Waiting};
    LeftOutDraws missed;
    std::chrono::nanoseconds keeping{}, translating{};

    [[nodiscard]] bool Take() noexcept {
        auto expected = State::Waiting;
        return state.compare_exchange_strong(expected, State::Running, std::memory_order_acq_rel);
    }
    void Finish(bool done) noexcept {
        state.store(done ? State::Done : State::Failed, std::memory_order_release);
        state.notify_all();
    }
};

size_t ComputePipelineCacheKey::Hash() const noexcept {
    const u64 hash = Common::CityHash64(reinterpret_cast<const char*>(this), sizeof *this);
    return static_cast<size_t>(hash);
}

bool ComputePipelineCacheKey::operator==(const ComputePipelineCacheKey& rhs) const noexcept {
    return std::memcmp(&rhs, this, sizeof *this) == 0;
}

size_t GraphicsPipelineCacheKey::Hash() const noexcept {
    const u64 hash = Common::CityHash64(reinterpret_cast<const char*>(this), Size());
    return static_cast<size_t>(hash);
}

bool GraphicsPipelineCacheKey::operator==(const GraphicsPipelineCacheKey& rhs) const noexcept {
    return std::memcmp(&rhs, this, Size()) == 0;
}

PipelineCache::PipelineCache(Tegra::MaxwellDeviceMemoryManager& device_memory_,
                             const Device& device_, Scheduler& scheduler_,
                             DescriptorPool& descriptor_pool_,
                             GuestDescriptorQueue& guest_descriptor_queue_,
                             DescriptorBufferRing& descriptor_buffer_ring_,
                             RenderPassCache& render_pass_cache_, BufferCache& buffer_cache_,
                             TextureCache& texture_cache_, VideoCore::ShaderNotify& shader_notify_,
                             MemoryAllocator& memory_allocator)
    : VideoCommon::ShaderCache{device_memory_}, device{device_}, scheduler{scheduler_},
      descriptor_pool{descriptor_pool_}, guest_descriptor_queue{guest_descriptor_queue_},
      descriptor_buffer_ring{descriptor_buffer_ring_},
      render_pass_cache{render_pass_cache_}, buffer_cache{buffer_cache_},
      texture_cache{texture_cache_}, shader_notify{shader_notify_},
      use_vulkan_pipeline_cache{Settings::values.use_vulkan_driver_pipeline_cache.GetValue()},
      geometry_scratch{memory_allocator, scheduler_},
      workers(GetLivePipelineWorkers(device), device.IsMoltenVK(), ReserveComputeWorker(),
              FastPreparation),
      serialization_thread(1, "VkPipelineSerialization", {},
                           Common::ThreadPlacement::Background),
      translators(LiveTranslators, "VkLateTranslation", [] { return ShaderPools{}; }) {
    if (device.IsMoltenVK()) {
        LOG_INFO(Render_Vulkan, "NWGPU compute_reserved={} live_workers={}",
                 workers.HasComputeWorker(), GetLivePipelineWorkers(device));
    }
    LimitCompilations(LiveCompilations);
    const auto& float_control{device.FloatControlProperties()};
    const VkDriverId driver_id{device.GetDriverID()};
    const VkShaderStageFlags subgroup_stages{device.GetSubgroupSupportedStages()};
    const auto subgroup_stage_bit{[subgroup_stages](VkShaderStageFlags flag, Shader::Stage stage) {
        return (subgroup_stages & flag) != 0 ? (1u << static_cast<u32>(stage)) : 0u;
    }};
    u32 supported_subgroup_stages{
        subgroup_stage_bit(VK_SHADER_STAGE_VERTEX_BIT, Shader::Stage::VertexA) |
        subgroup_stage_bit(VK_SHADER_STAGE_VERTEX_BIT, Shader::Stage::VertexB) |
        subgroup_stage_bit(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                           Shader::Stage::TessellationControl) |
        subgroup_stage_bit(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                           Shader::Stage::TessellationEval) |
        subgroup_stage_bit(VK_SHADER_STAGE_GEOMETRY_BIT, Shader::Stage::Geometry) |
        subgroup_stage_bit(VK_SHADER_STAGE_FRAGMENT_BIT, Shader::Stage::Fragment) |
        subgroup_stage_bit(VK_SHADER_STAGE_COMPUTE_BIT, Shader::Stage::Compute)};
    if (driver_id == VK_DRIVER_ID_MESA_TURNIP) {
        supported_subgroup_stages &= ~(1u << static_cast<u32>(Shader::Stage::Geometry));
    }
    profile = Shader::Profile{
        .supported_spirv = device.SupportedSpirvVersion(),
        .unified_descriptor_binding = true,
        .support_descriptor_aliasing = device.IsDescriptorAliasingSupported(),
        .support_int8 = device.IsInt8Supported(),
        .support_uniform_and_storage_buffer_8bit =
            device.IsUniformAndStorageBuffer8BitAccessSupported(),
        .support_storage_buffer_8bit = device.IsStorageBuffer8BitAccessSupported(),
        .support_int16 = device.IsShaderInt16Supported(),
        .support_uniform_and_storage_buffer_16bit =
            device.IsUniformAndStorageBuffer16BitAccessSupported(),
        .support_storage_buffer_16bit = device.IsStorageBuffer16BitAccessSupported(),
        .support_int64 = device.IsShaderInt64Supported(),
        .support_vertex_instance_id = false,
        .push_base_instance = device.PushBaseInstance(),
        .support_float_controls = device.IsKhrShaderFloatControlsSupported(),
        .support_separate_denorm_behavior =
            float_control.denormBehaviorIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL,
        .support_separate_rounding_mode =
            float_control.roundingModeIndependence == VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_ALL,
        .support_fp16_denorm_preserve = float_control.shaderDenormPreserveFloat16 != VK_FALSE,
        .support_fp32_denorm_preserve = float_control.shaderDenormPreserveFloat32 != VK_FALSE,
        .support_fp16_denorm_flush = float_control.shaderDenormFlushToZeroFloat16 != VK_FALSE,
        .support_fp32_denorm_flush = float_control.shaderDenormFlushToZeroFloat32 != VK_FALSE,
        .support_fp16_signed_zero_nan_preserve =
            float_control.shaderSignedZeroInfNanPreserveFloat16 != VK_FALSE,
        .support_fp32_signed_zero_nan_preserve =
            float_control.shaderSignedZeroInfNanPreserveFloat32 != VK_FALSE,
        .support_fp64_signed_zero_nan_preserve =
            float_control.shaderSignedZeroInfNanPreserveFloat64 != VK_FALSE,
        .support_explicit_workgroup_layout = device.IsKhrWorkgroupMemoryExplicitLayoutSupported(),
        .support_workgroup_layout_8bit_access =
            device.IsWorkgroupMemoryExplicitLayout8BitAccessSupported(),
        .support_workgroup_layout_16bit_access =
            device.IsWorkgroupMemoryExplicitLayout16BitAccessSupported(),
        .support_shader_quad_control = device.IsKhrShaderQuadControlSupported(),
        .support_quad_shuffles = device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_QUAD_BIT),
        .support_vote = device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_VOTE_BIT),
        .support_shuffle_relative =
            device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT),
        .supported_subgroup_stages = supported_subgroup_stages,
        .support_viewport_index_layer_non_geometry =
            device.IsExtShaderViewportIndexLayerSupported(),
        .support_viewport_mask = device.IsNvViewportArray2Supported(),
        .support_typeless_image_loads = device.IsFormatlessImageLoadSupported(),
        .support_demote_to_helper_invocation =
            device.IsExtShaderDemoteToHelperInvocationSupported(),
        .support_int64_atomics = device.IsExtShaderAtomicInt64Supported(),
        .support_shared_int64_atomics = device.IsSharedInt64AtomicsSupported(),
        .support_derivative_control = true,
        .support_geometry_shader_passthrough = device.IsNvGeometryShaderPassthroughSupported(),
        .support_native_ndc = device.IsExtDepthClipControlSupported(),
        .support_scaled_attributes = !device.MustEmulateScaledFormats(),
        .support_multi_viewport = device.SupportsMultiViewport(),
        .support_geometry_streams = device.AreTransformFeedbackGeometryStreamsSupported(),
        .support_sampled_image_array_nonuniform_indexing =
            device.IsSampledImageArrayNonUniformIndexingSupported(),
        .support_storage_image_array_nonuniform_indexing =
            device.IsStorageImageArrayNonUniformIndexingSupported(),
        .support_uniform_texel_buffer_array_nonuniform_indexing =
            device.IsUniformTexelBufferArrayNonUniformIndexingSupported(),
        .support_storage_texel_buffer_array_nonuniform_indexing =
            device.IsStorageTexelBufferArrayNonUniformIndexingSupported(),

        .warp_size_potentially_larger_than_guest = device.IsWarpSizePotentiallyBiggerThanGuest(),

        .lower_left_origin_mode = false,
        .need_declared_frag_colors = false,
        .need_gather_subpixel_offset = driver_id == VK_DRIVER_ID_AMD_PROPRIETARY ||
                                       driver_id == VK_DRIVER_ID_AMD_OPEN_SOURCE ||
                                       driver_id == VK_DRIVER_ID_MESA_RADV ||
                                       driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS ||
                                       driver_id == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA ||
                                       driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
                                       driver_id == VK_DRIVER_ID_MESA_TURNIP,

        .has_broken_spirv_clamp = driver_id == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS,
        .has_broken_spirv_position_input = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY,
        .has_broken_unsigned_image_offsets = false,
        .has_broken_signed_operations = false,
        .has_broken_fp16_float_controls = driver_id == VK_DRIVER_ID_NVIDIA_PROPRIETARY,
        .has_broken_fp32_denorm_flush = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY,
        .ignore_nan_fp_comparisons = false,
        .has_broken_spirv_subgroup_mask_vector_extract_dynamic =
            driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY &&
            device.GetDriverVersion() < VK_MAKE_VERSION(512, 672, 0),
        .has_broken_spirv_subgroup_shuffle = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY,
        .max_subgroup_size = device.GetMaxSubgroupSize(),
        .has_broken_robust =
            device.IsNvidia() && device.GetNvidiaArch() <= NvidiaArchitecture::Arch_Pascal,
        .min_ssbo_alignment = device.GetStorageBufferAlignment(),
        .max_user_clip_distances = device.GetMaxUserClipDistances()
    };

    host_info = Shader::HostTranslateInfo{
        .min_ssbo_alignment = device.GetStorageBufferAlignment(),
        .max_per_stage_descriptor_sampled_images = device.GetMaxPerStageDescriptorSampledImages(),
        .max_per_stage_resources = device.GetMaxPerStageResources(),
        .max_descriptor_set_samplers = device.GetMaxDescriptorSetSamplers(),
        .max_descriptor_set_uniform_buffers = device.GetMaxDescriptorSetUniformBuffers(),
        .max_descriptor_set_uniform_buffers_dynamic = device.GetMaxDescriptorSetUniformBuffersDynamic(),
        .max_descriptor_set_storage_buffers = device.GetMaxDescriptorSetStorageBuffers(),
        .max_descriptor_set_storage_buffers_dynamic = device.GetMaxDescriptorSetStorageBuffersDynamic(),
        .max_descriptor_set_sampled_images = device.GetMaxDescriptorSetSampledImages(),
        .max_descriptor_set_storage_images = device.GetMaxDescriptorSetStorageImages(),
        .max_descriptor_set_input_attachements = device.GetMaxDescriptorSetInputAttachments(),
        .support_float64 = device.IsFloat64Supported(),
        .support_float16 = device.IsFloat16Supported(),
        .support_int64 = device.IsShaderInt64Supported(),
        .needs_demote_reorder = driver_id == VK_DRIVER_ID_AMD_PROPRIETARY ||
                                driver_id == VK_DRIVER_ID_AMD_OPEN_SOURCE ||
                                driver_id == VK_DRIVER_ID_SAMSUNG_PROPRIETARY,
        .support_snorm_render_buffer = true,
        .support_viewport_index_layer = device.IsExtShaderViewportIndexLayerSupported(),
        .support_viewport_mask = device.IsNvViewportArray2Supported(),
        .support_geometry_shader_passthrough = device.IsNvGeometryShaderPassthroughSupported(),
        .support_conditional_barrier = device.SupportsConditionalBarriers(),
        .single_lane_geometry_subgroups = !profile.SupportsSubgroupStage(Shader::Stage::Geometry),
        .support_attribute_texture_handle = true,
        .keep_geometry_passthrough_body = !device.IsGeometryShaderSupported() &&
                                          device.IsExtShaderViewportIndexLayerSupported(),
        .dynamic_rescaling = true,
    };
    host_info.ApplyDescriptorLimitPolicy();

    if (device.GetMaxVertexInputAttributes() < Maxwell::NumVertexAttributes) {
        LOG_WARNING(Render_Vulkan, "maxVertexInputAttributes is too low: {} < {}",
                    device.GetMaxVertexInputAttributes(), Maxwell::NumVertexAttributes);
    }
    if (device.GetMaxVertexInputBindings() < Maxwell::NumVertexArrays) {
        LOG_WARNING(Render_Vulkan, "maxVertexInputBindings is too low: {} < {}",
                    device.GetMaxVertexInputBindings(), Maxwell::NumVertexArrays);
    }

    LOG_INFO(Render_Vulkan, "DynamicState setting value: {}", u32(Settings::values.dyna_state.GetValue()));

    dynamic_features = {};
    dynamic_features.driver_id = device.GetDriverID();
    dynamic_features.driver_version = device.GetDriverVersion();

    // User granularity enforced in vulkan_device.cpp switch statement:
    //   Level 0: Core Dynamic States only
    //   Level 1: Core + EDS1
    //   Level 2: Core + EDS1 + EDS2 (accumulative)
    //   Level 3: Core + EDS1 + EDS2 + EDS3 (accumulative)
    // Here we only verify if extensions were successfully loaded by the device

    dynamic_features.has_extended_dynamic_state =
        device.IsExtExtendedDynamicStateSupported();

    dynamic_features.has_extended_dynamic_state_2 =
        device.IsExtExtendedDynamicState2Supported();
    dynamic_features.has_extended_dynamic_state_2_logic_op =
        device.IsExtExtendedDynamicState2ExtrasSupported();
    dynamic_features.has_extended_dynamic_state_2_patch_control_points = false;

    dynamic_features.has_extended_dynamic_state_3_blend =
        device.IsExtExtendedDynamicState3BlendingSupported();
    dynamic_features.has_extended_dynamic_state_3_enables =
        device.IsExtExtendedDynamicState3EnablesSupported();
    dynamic_features.has_color_write_enable =
        device.IsExtColorWriteEnableSupported();
    dynamic_features.has_dynamic_state3_depth_clamp_enable =
        dynamic_features.has_extended_dynamic_state_3_enables &&
        device.SupportsDynamicState3DepthClampEnable();
    dynamic_features.has_depth_clip_enable = device.IsExtDepthClipEnableSupported();
    dynamic_features.has_dynamic_state3_logic_op_enable =
        dynamic_features.has_extended_dynamic_state_3_enables &&
        device.SupportsDynamicState3LogicOpEnable();
    dynamic_features.has_dynamic_state3_line_stipple_enable =
        dynamic_features.has_extended_dynamic_state_3_enables &&
        device.SupportsDynamicState3LineStippleEnable();

    // VIDS: Independent toggle (not affected by dyna_state levels)
    dynamic_features.has_dynamic_vertex_input =
        device.IsExtVertexInputDynamicStateSupported() &&
        Settings::values.vertex_input_dynamic_state.GetValue();

    dynamic_features.has_provoking_vertex = device.IsExtProvokingVertexSupported();
    dynamic_features.has_provoking_vertex_first_mode =
        device.SupportsProvokingVertexFirstMode();
    dynamic_features.has_provoking_vertex_last_mode =
        device.SupportsProvokingVertexLastMode();
    dynamic_features.has_provoking_vertex_tf_preserve =
        device.SupportsTransformFeedbackProvokingVertexPreservation();
}

PipelineCache::~PipelineCache() {
    translators.Cancel();
    workers.Cancel();
    for (auto& pool : abandoned_preloads) {
        pool->Cancel();
    }
    if (use_vulkan_pipeline_cache && !vulkan_pipeline_cache_filename.empty()) {
        SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename, vulkan_pipeline_cache,
                                     CACHE_VERSION);
    }
}

bool PipelineCache::HasUnfinishedCompiles() const {
    std::scoped_lock lock{abandoned_mutex};
    return std::ranges::any_of(abandoned_preloads, [](const auto& pool) { return pool->Busy(); });
}

GraphicsPipeline* PipelineCache::CurrentGraphicsPipeline() {

    last_missing = MissingPipeline::None;
    if (!RefreshStages(graphics_key.unique_hashes)) {
        current_pipeline = nullptr;
        last_missing = MissingPipeline::Stages;
        return nullptr;
    }
    graphics_key.state.Refresh(*maxwell3d, dynamic_features);
    split_depth.Note(maxwell3d->regs, frame);
    PublishTranslated();

    if (current_pipeline) {
        GraphicsPipeline* const next{current_pipeline->Next(graphics_key)};
        if (next) {
            current_pipeline = next;
            GraphicsPipeline* const built{BuiltPipeline(current_pipeline)};
            if (!built) {
                last_missing = MissingPipeline::Compiling;
                ++live.left_out;
            }
            return built;
        }
    }
    return CurrentGraphicsPipelineSlowPath();
}

ComputePipeline* PipelineCache::CurrentComputePipeline() {

    const ShaderInfo* const shader{ComputeShader()};
    if (!shader) {
        return nullptr;
    }
    const auto& qmd{kepler_compute->launch_description};
    const ComputePipelineCacheKey key{
        .unique_hash = shader->unique_hash,
        .shared_memory_size = qmd.shared_alloc,
        .workgroup_size{qmd.block_dim_x, qmd.block_dim_y, qmd.block_dim_z},
    };
    const auto [pair, is_new]{compute_cache.try_emplace(key)};
    auto& pipeline{pair->second};
    if (!is_new) {
        return pipeline.get();
    }
    pipeline = CreateComputePipeline(key, shader);
    return pipeline.get();
}

void PipelineCache::LoadDiskResources(u64 title_id, std::stop_token stop_loading,
                                      const VideoCore::DiskResourceLoadCallback& callback) {
    if (title_id == 0) {
        return;
    }
    if (!pipeline_cache_filename.empty()) {
        serialization_thread.WaitForRequests();
        if (use_vulkan_pipeline_cache && !vulkan_pipeline_cache_filename.empty()) {
            SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename, vulkan_pipeline_cache,
                                         CACHE_VERSION);
        }
    }

    const auto shader_dir{Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir)};
    const auto base_dir{shader_dir / std::format("{:016x}", title_id)};
    if (!Common::FS::CreateDir(shader_dir) || !Common::FS::CreateDir(base_dir)) {
        LOG_ERROR(Common_Filesystem, "Failed to create pipeline cache directories");
        return;
    }
    pipeline_cache_filename = base_dir / "vulkan.bin";
#ifdef NW_METAL_PRESENT
    recorded_failures.Reset();
#endif

    if (use_vulkan_pipeline_cache) {
#ifdef NW_METAL_PRESENT
        vulkan_pipeline_cache_filename = base_dir /
            (scheduler.direct_bindings ? "vulkan_pipelines_direct.bin" : "vulkan_pipelines.bin");
#else
        vulkan_pipeline_cache_filename = base_dir / "vulkan_pipelines.bin";
#endif
        vulkan_pipeline_cache =
            LoadVulkanPipelineCache(vulkan_pipeline_cache_filename, CACHE_VERSION);
    }

    struct Recipe {
        GraphicsPipelineCacheKey key;
        std::vector<FileEnvironment> environments;
    };
    struct LoadState {
        std::vector<Recipe> recipes;
        bool collect{};
        std::mutex mutex;
        size_t total{};
        size_t built{};
        size_t failed_compute{};
        size_t failed_graphics{};
        size_t skipped{};
        size_t adapted{};
        size_t duplicates{};
        std::unordered_set<ComputePipelineCacheKey> compute_seen;
        std::unordered_set<GraphicsPipelineCacheKey> graphics_seen;
        u32 skip_reasons{};
        bool has_loaded{};
        bool abandoned{};
        std::unique_ptr<RecordedPrograms> programs;
        std::vector<u8> list;
        size_t next_record{};
        std::atomic<size_t> stored{};
        PreparationClock::Totals time;

        u128 TakeRecord(std::ifstream& file) {
            const auto end = static_cast<size_t>(file.tellg());
            const auto begin = std::exchange(next_record, end);
            if (end > list.size() || begin >= end) {
                return {};
            }
            return RecordedPrograms::Key(std::span{list}.subspan(begin, end - begin));
        }
        std::unique_ptr<PipelineStatistics> statistics;
        VideoCore::DiskResourceLoadCallback callback;
    };
    const auto state = std::make_shared<LoadState>();
    state->callback = callback;
#ifdef NW_METAL_PRESENT
    std::error_code file_error;
    const auto bytes = std::filesystem::file_size(pipeline_cache_filename, file_error);
    state->collect = !file_error && bytes <= (24ULL << 20) && device.IsMoltenVK() &&
                     !dynamic_features.has_extended_dynamic_state &&
                     !dynamic_features.has_dynamic_vertex_input;
    if (state->collect && !NX::Thermal::AllowForecast()) {
        state->collect = false;
        LOG_INFO(Render_Vulkan, "NWGPU forecast deferred thermal={}", NX::Thermal::Level());
    }
#endif
    constexpr size_t WaitingBuilds = 48;
    const size_t workers_used = device.HasBrokenParallelShaderCompiling() ? 1ULL
                                : !FastPreparation()                      ? GetTotalPipelineWorkers()
                                : device.IsMetalDriver()                  ? WaitingBuilds
                                                                          : GetTotalPipelineWorkers() + 1ULL;
    std::unique_ptr<Common::ThreadWorker> preload{new Common::ThreadWorker(
        workers_used, "VkPipelinePreload", {}, Common::ThreadPlacement::Background)};

    if (device.IsKhrPipelineExecutablePropertiesEnabled()) {
        state->statistics = std::make_unique<PipelineStatistics>(device);
    }
    {
        std::ifstream file(pipeline_cache_filename, std::ios::binary | std::ios::ate);
        if (file.is_open()) {
            state->list.resize(static_cast<size_t>(file.tellg()));
            file.seekg(0);
            file.read(reinterpret_cast<char*>(state->list.data()),
                      static_cast<std::streamsize>(state->list.size()));
            state->next_record = 12;
            const auto& scale = Settings::values.resolution_info;
            state->programs = std::make_unique<RecordedPrograms>(
                base_dir / std::format("programs-{}-{}.bin", scale.up_scale, scale.down_shift),
                TranslationIdentity(device, profile, host_info));
        }
    }
    const auto load_compute{[&](std::ifstream& file, FileEnvironment env) {
        ComputePipelineCacheKey key;
        file.read(reinterpret_cast<char*>(&key), sizeof(key));
        const u128 record = state->TakeRecord(file);
        if (!state->compute_seen.insert(key).second) {
            ++state->duplicates;
            return;
        }

        preload->QueueWork([this, key, record, env_ = std::move(env), state]() mutable {
            PlacePreparation();
            const PreparationClock clock{state->time};
            std::unique_ptr<ComputePipeline> pipeline;
            if (const auto stages = state->programs->Find(record)) {
                pipeline = CreateComputePipeline(key, *stages, state->statistics.get());
                state->stored += pipeline != nullptr;
            }
            if (!pipeline) {
                ShaderPools pools;
                RecordedPrograms::Stages translated;
                pipeline = CreateComputePipeline(pools, key, env_, state->statistics.get(), false,
                                                 &translated);
                if (pipeline) {
                    state->programs->Keep(record, translated);
                }
            }
            std::scoped_lock lock{state->mutex};
            if (state->abandoned) {
                return;
            }
            if (!pipeline || !pipeline->IsBound()) {
                ++state->failed_compute;
            } else {
                compute_cache.emplace(key, std::move(pipeline));
            }
            ++state->built;
            if (state->has_loaded) {
                state->callback(VideoCore::LoadCallbackStage::Build, state->built, state->total);
            }
        });
        ++state->total;
    }};
    const auto load_graphics{[&](std::ifstream& file, std::vector<FileEnvironment> envs) {
        GraphicsPipelineCacheKey key;
        file.read(reinterpret_cast<char*>(&key), sizeof(key));
        const u128 record = state->TakeRecord(file);

        const auto skip = [&](u32 reason) {
            std::scoped_lock lock{state->mutex};
            ++state->skipped;
            state->skip_reasons |= reason;
        };
        u32 mismatch = 0;
        mismatch |= ((key.state.extended_dynamic_state != 0) !=
                     dynamic_features.has_extended_dynamic_state) ? 1u << 0 : 0u;
        mismatch |= ((key.state.extended_dynamic_state_2 != 0) !=
                     dynamic_features.has_extended_dynamic_state_2) ? 1u << 1 : 0u;
        mismatch |= ((key.state.extended_dynamic_state_2_logic_op != 0) !=
                     dynamic_features.has_extended_dynamic_state_2_logic_op) ? 1u << 2 : 0u;
        mismatch |= ((key.state.extended_dynamic_state_3_blend != 0) !=
                     dynamic_features.has_extended_dynamic_state_3_blend) ? 1u << 3 : 0u;
        mismatch |= ((key.state.extended_dynamic_state_3_enables != 0) !=
                     dynamic_features.has_extended_dynamic_state_3_enables) ? 1u << 4 : 0u;
        mismatch |= ((key.state.color_write_enable_dynamic != 0) !=
                     dynamic_features.has_color_write_enable) ? 1u << 5 : 0u;
        mismatch |= ((key.state.dynamic_vertex_input != 0) !=
                     dynamic_features.has_dynamic_vertex_input) ? 1u << 6 : 0u;
        if (mismatch != 0) {
            skip(mismatch);
            return;
        }

        if (key.state.provoking_vertex_last != 0) {
            bool last = false;
            if (dynamic_features.has_provoking_vertex &&
                (dynamic_features.has_provoking_vertex_first_mode ||
                 dynamic_features.has_provoking_vertex_last_mode)) {
                last = true;
                if (key.state.xfb_enabled != 0 && !dynamic_features.has_provoking_vertex_tf_preserve) {
                    last = false;
                }
                if (last && !dynamic_features.has_provoking_vertex_last_mode) {
                    last = false;
                } else if (!last && !dynamic_features.has_provoking_vertex_first_mode) {
                    last = true;
                }
            }
            if (!last) {
                key.state.provoking_vertex_last.Assign(0);
                std::scoped_lock lock{state->mutex};
                ++state->adapted;
            }
        }
        key.state.ClearUnused();
        if (!state->graphics_seen.insert(key).second) {
            ++state->duplicates;
            return;
        }

        preload->QueueWork([this, key, record, envs_ = std::move(envs), state]() mutable {
            PlacePreparation();
            const PreparationClock clock{state->time};
            GraphicsHandle pipeline;
            if (const auto stages = state->programs->Find(record)) {
                pipeline = CreateGraphicsPipeline(key, *stages, state->statistics.get());
                state->stored += pipeline != nullptr;
            }
            if (!pipeline) {
                ShaderPools pools;
                boost::container::static_vector<Shader::Environment*, 5> env_ptrs;
                for (auto& env : envs_) {
                    env_ptrs.push_back(&env);
                }
                RecordedPrograms::Stages translated;
                pipeline = CreateGraphicsPipeline(pools, key, MakeSpan(env_ptrs),
                                                  state->statistics.get(), false, &translated);
                if (pipeline) {
                    state->programs->Keep(record, translated);
                }
            }

            std::scoped_lock lock{state->mutex};
            if (state->abandoned) {
                return;
            }
            if (!pipeline || !pipeline->IsBound()) {
                ++state->failed_graphics;
#ifdef NW_METAL_PRESENT
                if (pipeline && pipeline->IsBuilt()) {
                    recorded_failures.Record(key);
                }
#endif
            } else {
                const auto& shaders = key.unique_hashes;
#ifdef NW_METAL_PRESENT
                if (state->collect && !NX::Thermal::AllowForecast()) {
                    state->collect = false;
                    LOG_INFO(Render_Vulkan, "NWGPU forecast deferred thermal={}", NX::Thermal::Level());
                }
#endif
                if (state->collect && state->recipes.size() < 2048 &&
                    !key.state.xfb_enabled && !shaders[0] && shaders[1] && !shaders[2] &&
                    !shaders[3] && !shaders[4] && shaders[5] && envs_.size() == 2) {
                    state->recipes.push_back({key, std::move(envs_)});
                }
                graphics_cache.emplace(key, std::move(pipeline));
            }
            ++state->built;
            if (state->has_loaded) {
                state->callback(VideoCore::LoadCallbackStage::Build, state->built, state->total);
            }
        });
        ++state->total;
    }};
    LimitCompilations(0);
    SCOPE_EXIT {
        LimitCompilations(LiveCompilations);
    };
    const auto build_start = std::chrono::steady_clock::now();
    VideoCommon::LoadPipelines(stop_loading, pipeline_cache_filename, CACHE_VERSION, load_compute,
                               load_graphics);

    LOG_INFO(Render_Vulkan, "Total Pipeline Count: {}", state->total);
    if (state->skipped != 0) {
        LOG_INFO(Render_Vulkan,
                 "Skipped {} recorded pipelines whose dynamic state does not match this device "
                 "(mismatch mask {:#x})",
                 state->skipped, state->skip_reasons);
    }
    if (state->duplicates != 0) {
        LOG_INFO(Render_Vulkan, "{} recorded pipelines were listed twice", state->duplicates);
    }
    if (state->adapted != 0) {
        LOG_INFO(Render_Vulkan, "{} recorded pipelines use the first vertex as provoking vertex here",
                 state->adapted);
    }

    std::unique_lock lock{state->mutex};
    callback(VideoCore::LoadCallbackStage::Build, 0, state->total);
    state->has_loaded = true;
    lock.unlock();

    bool finished;
    {
        std::stop_callback drop(stop_loading, [&preload] { preload->ClearPending(); });
        finished = preload->WaitForRequestsUnless(stop_loading);
#ifdef NW_METAL_PRESENT
        if (finished && !stop_loading.stop_requested() && state->collect && !state->recipes.empty()) {
            preload->QueueWork([this, state, stop_loading] {
                const auto begin = std::chrono::steady_clock::now();
                if (stop_loading.stop_requested() || !NX::Thermal::AllowForecast()) return;
                auto& sources = state->recipes;
                std::sort(sources.begin(), sources.end(), [](const Recipe& a, const Recipe& b) {
                    return a.key.Hash() < b.key.Hash();
                });
                std::vector<RasterForecast::Sample> examples;
                examples.reserve(sources.size());
                for (const auto& source : sources) {
                    auto family = source.key;
                    const auto raster = family.state.dynamic_state;
                    family.state.dynamic_state = {};
                    examples.push_back({family.Hash(), (u64{raster.raw2} << 32) | raster.raw1});
                }
                if (stop_loading.stop_requested() || !NX::Thermal::AllowForecast()) return;
                const auto plan = RasterForecast::Predict(examples);
                size_t attempted = 0, accepted = 0;
                for (const auto& candidate : plan) {
                    if (stop_loading.stop_requested() || !NX::Thermal::AllowForecast() ||
                        std::chrono::steady_clock::now() - begin > std::chrono::milliseconds(200)) break;
                    auto& source = sources[candidate.source];
                    auto key = source.key;
                    key.state.dynamic_state.raw1 = static_cast<u32>(candidate.raster);
                    key.state.dynamic_state.raw2 = static_cast<u32>(candidate.raster >> 32);
                    key.state.ClearUnused();
                    if (state->graphics_seen.contains(key)) continue;
                    ++attempted;
                    ShaderPools pools;
                    std::array<Shader::Environment*, 2> envs{
                        &source.environments[0], &source.environments[1]};
                    auto pipeline = CreateGraphicsPipeline(pools, key, MakeSpan(envs), nullptr, false);
                    if (!pipeline || !pipeline->IsBound()) continue;
                    std::scoped_lock guard{state->mutex};
                    if (state->abandoned || stop_loading.stop_requested()) return;
                    if (graphics_cache.emplace(key, std::move(pipeline)).second) {
                        predicted.insert(key);
                        ++accepted;
                    }
                }
                const auto duration = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - begin).count();
                LOG_INFO(Render_Vulkan, "NWGPU forecast samples={} candidates={} attempted={} ready={} ms={:.2f}",
                         examples.size(), plan.size(), attempted, accepted, duration);
            });
            finished = preload->WaitForRequestsUnless(stop_loading);
        }
#endif
    }
    if (!finished) {
        preload->ClearPending();
        std::scoped_lock lock{state->mutex};
        state->abandoned = true;
    }
    if (preload->Busy()) {
        LOG_WARNING(Render_Vulkan, "Preparation cut short with pipelines still compiling");
        std::scoped_lock lock{abandoned_mutex};
        abandoned_preloads.push_back(std::move(preload));
    } else {
        preload.reset();
    }
#ifdef NW_METAL_PRESENT
    std::error_code cache_error;
    if (!std::filesystem::is_regular_file(pipeline_cache_filename, cache_error)) {
        recorded_failures.Reset();
    }
#endif
    LOG_INFO(Render_Vulkan, "NWGPU preload total={} finished={} compute_failed={} graphics_failed={} skipped={} stored={}",
             state->total, state->built, state->failed_compute, state->failed_graphics, state->skipped,
             state->stored.load());
    LOG_INFO(Render_Vulkan, "NWGPU preload workers={} working_ms={} waiting_for_compiler_ms={}", workers_used,
             state->time.worked / 1'000'000, (state->time.elapsed - state->time.worked) / 1'000'000);
    LOG_INFO(Render_Vulkan, "Built {} pipelines from the disk cache in {} ms",
             state->built - state->failed_compute - state->failed_graphics,
             std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::steady_clock::now() - build_start)
                 .count());

    if (use_vulkan_pipeline_cache && finished && !stop_loading.stop_requested()) {
        SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename, vulkan_pipeline_cache,
                                     CACHE_VERSION);
        size_t size = 0;
        vulkan_pipeline_cache.Read(&size, nullptr);
        last_cache_size.store(size, std::memory_order_relaxed);
        last_flush = std::chrono::steady_clock::now();
    }

    if (state->programs && finished && !stop_loading.stop_requested()) {
        serialization_thread.QueueWork([state] {
            state->list = {};
            state->programs->Save();
            state->programs.reset();
        });
    }

    if (state->statistics && finished) {
        state->statistics->Report();
    }
}

void PipelineCache::QueueVulkanPipelineCacheFlush() {
    if (!use_vulkan_pipeline_cache || vulkan_pipeline_cache_filename.empty()) {
        return;
    }
    ++pipelines_since_flush;
    if (device.IsMoltenVK()) {
        last_pipeline = std::chrono::steady_clock::now();
    } else if (pipelines_since_flush >= VULKAN_CACHE_FLUSH_PIPELINES) {
        TryDriverCacheFlush();
    }
}

void PipelineCache::FlushIdleDriverCache() {
    if (pipelines_since_flush < VULKAN_CACHE_FLUSH_PIPELINES || !device.IsMoltenVK() ||
        workers.Busy() || std::chrono::steady_clock::now() - last_pipeline < std::chrono::seconds(2)) {
        return;
    }
    TryDriverCacheFlush();
}

void PipelineCache::TryDriverCacheFlush() {
    const auto now = std::chrono::steady_clock::now();
    const auto megabytes = last_cache_size.load(std::memory_order_relaxed) / (1024 * 1024);
    auto seconds = std::max<size_t>(VULKAN_CACHE_FLUSH_MIN_SECONDS, megabytes);
#ifdef NW_METAL_PRESENT
    if (device.IsMoltenVK()) seconds = NX::Thermal::SnapshotInterval(seconds);
#endif
    const std::chrono::seconds interval{seconds};
    if (last_flush.time_since_epoch().count() != 0 && now - last_flush < interval) {
        return;
    }
    if (flush_in_flight.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    pipelines_since_flush = 0;
    last_flush = now;
    serialization_thread.QueueWork([this] {
        SerializeVulkanPipelineCache(vulkan_pipeline_cache_filename, vulkan_pipeline_cache,
                                     CACHE_VERSION);
        size_t size = 0;
        vulkan_pipeline_cache.Read(&size, nullptr);
        last_cache_size.store(size, std::memory_order_relaxed);
        flush_in_flight.store(false, std::memory_order_release);
    });
}

GraphicsPipeline* PipelineCache::CurrentGraphicsPipelineSlowPath() {
    if (!graphics_cache.contains(graphics_key) && TranslateLater()) {
        last_missing = MissingPipeline::Compiling;
        ++live.left_out;
        return nullptr;
    }
    const auto [pair, is_new]{graphics_cache.try_emplace(graphics_key)};
    auto& pipeline{pair->second};
    if (!is_new && !predicted.empty() && predicted.erase(graphics_key)) {
        LOG_INFO(Render_Vulkan, "NWGPU forecast hit unused={}", predicted.size());
    }
    if (is_new) {
        const auto start = std::chrono::steady_clock::now();
        ++live.created;
        pipeline = CreateGraphicsPipeline();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        live.translating += elapsed;
        live.longest = std::max<std::chrono::nanoseconds>(live.longest, elapsed);
        LOG_INFO(Render_Vulkan, "Graphics pipeline {:016X} translated during play in {:.2f} ms", graphics_key.Hash(),
                 std::chrono::duration<double, std::milli>(elapsed).count());
    }
    if (!pipeline) {
        last_missing = MissingPipeline::Translation;
        return nullptr;
    }
    if (current_pipeline) {
        current_pipeline->AddTransition(pipeline.get(), graphics_key);
    }
    current_pipeline = pipeline.get();
    GraphicsPipeline* const built{BuiltPipeline(current_pipeline)};
    if (is_new) {
        workers.Start(current_pipeline);
    }
    if (!built) {
        last_missing = MissingPipeline::Compiling;
        ++live.left_out;
    }
    return built;
}

bool PipelineCache::TranslateLater() {
    using State = LateTranslation::State;
    const auto must_draw = [this](bool stores) {
        return MustDraw(stores) ||
               WaitForMissedDraw(maxwell3d->regs, maxwell3d->draw_manager.draw_state, split_depth, frame) >
                   std::chrono::milliseconds{0};
    };
    const auto leave_out = [this](LateTranslation& job) {
        job.missed.Count(frame, maxwell3d->regs, FillsTargets(maxwell3d->regs, maxwell3d->draw_manager.draw_state));
        return true;
    };
    if (const auto it = late.find(graphics_key); it != late.end()) {
        const auto job = it->second;
        if (job->state.load(std::memory_order_acquire) != State::Failed && !must_draw(false)) {
            return leave_out(*job);
        }
        if (!job->Take()) {
            const auto start = std::chrono::steady_clock::now();
            job->state.wait(State::Running, std::memory_order_acquire);
            const std::chrono::nanoseconds waited = std::chrono::steady_clock::now() - start;
            live.translating += waited;
            live.longest = std::max(live.longest, waited);
            if (job->state.load(std::memory_order_acquire) == State::Done) {
                late_done.fetch_sub(1, std::memory_order_relaxed);
                Publish(*job);
            }
        }
        late.erase(graphics_key);
        return false;
    }
    if (late.size() >= MaxLateTranslations || must_draw(false) || graphics_key.unique_hashes[4] != 0) {
        return false;
    }
    const auto start = std::chrono::steady_clock::now();
    const auto job = std::make_shared<LateTranslation>();
    job->key = graphics_key;
    GetGraphicsEnvironments(job->environments, graphics_key.unique_hashes);
    u32 stages{};
    for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
        if (graphics_key.unique_hashes[index] == 0) {
            continue;
        }
        if (job->environments.envs[index].StoresMemory()) {
            return false;
        }
        stages |= 1U << (index == 0 ? 0 : index - 1);
    }
    job->snapshot.emplace(*maxwell3d, *gpu_memory, stages);
    for (auto& env : job->environments.envs) {
        env.ReadFrom(*job->snapshot);
    }
    job->keeping = std::chrono::steady_clock::now() - start;
    live.translating += job->keeping;
    live.longest = std::max(live.longest, job->keeping);
    ++live.created;
    late.emplace(graphics_key, job);
    translators.QueueWork([this, job](ShaderPools* pools) {
        if (!job->Take()) {
            return;
        }
        const auto begin = std::chrono::steady_clock::now();
        bool done{};
        try {
            done = TranslateGraphics(device, profile, host_info, *pools, job->key, job->environments.Span(),
                                     job->translated);
        } catch (...) {
        }
        pools->ReleaseContents();
        job->snapshot.reset();
        job->translating = std::chrono::steady_clock::now() - begin;
        if (done) {
            late_done.fetch_add(1, std::memory_order_relaxed);
        }
        job->Finish(done);
    });
    return leave_out(*job);
}

void PipelineCache::PublishLate() {
    for (auto it = late.begin(); it != late.end();) {
        if (it->second->state.load(std::memory_order_acquire) != LateTranslation::State::Done) {
            ++it;
            continue;
        }
        const auto job = it->second;
        it = late.erase(it);
        late_done.fetch_sub(1, std::memory_order_relaxed);
        Publish(*job);
    }
}

void PipelineCache::Publish(LateTranslation& job) {
    const auto start = std::chrono::steady_clock::now();
    auto pipeline = BuildGraphicsPipeline(job.key, job.translated, nullptr, true, nullptr);
    RecordPipeline(job.key, *pipeline, job.environments);
    pipeline->missed.Continue(job.missed);
    workers.Start(pipeline.get());
    graphics_cache.insert_or_assign(job.key, std::move(pipeline));
    const std::chrono::nanoseconds publishing = std::chrono::steady_clock::now() - start;
    live.translating += publishing;
    live.longest = std::max(live.longest, publishing);
    const auto ms = [](std::chrono::nanoseconds time) {
        return std::chrono::duration<double, std::milli>(time).count();
    };
    LOG_INFO(Render_Vulkan, "Graphics pipeline {:016X} translated beside play in {:.2f} ms, after {:.2f} + {:.2f} ms of it",
             job.key.Hash(), ms(job.translating), ms(job.keeping), ms(publishing));
}

void PipelineCache::ReportLiveBuilds() {
    const auto now = std::chrono::steady_clock::now();
    if (!live_active) {
        live_active = true;
        live.since = now;
        return;
    }
    if (now - live.since < std::chrono::seconds{10}) {
        return;
    }
    auto& waits = live.missed;
    std::ranges::sort(waits);
    LOG_WARNING(Render_Vulkan,
                "Pipelines during play, last {:.0f} s: {} new, {} missed by the picture (drawn again after {:.0f} ms "
                "median, {:.0f} ms worst), {} draws left out, drawing thread held up {:.0f} ms ({:.0f} ms worst)",
                std::chrono::duration<double>(now - live.since).count(), live.created, waits.size(),
                waits.empty() ? 0.0f : waits[waits.size() / 2], waits.empty() ? 0.0f : waits.back(), live.left_out,
                std::chrono::duration<double, std::milli>(live.translating).count(),
                std::chrono::duration<double, std::milli>(live.longest).count());
    live = {};
    live_active = false;
}

void PipelineCache::LimitCompilations(u32 count) const {
    if (!device.IsMetalDriver()) {
        return;
    }
    using Limit = void(VKAPI_PTR*)(VkDevice, uint32_t);
    if (const auto limit = reinterpret_cast<Limit>(
            device.GetDispatchLoader().vkGetDeviceProcAddr(*device.GetLogical(), "vkLimitCompilationsNW"))) {
        limit(*device.GetLogical(), count);
    }
}

bool PipelineCache::MustDraw(bool stores) const {
    if (!Settings::values.use_asynchronous_shaders.GetValue()) {
        return true;
    }
    const auto& regs = maxwell3d->regs;
    const auto& rt0 = regs.rt[0];
    const u64 area = u64{rt0.width} * u64{rt0.height};
    if (rt0.width != 0 && area < u64{640} * 360) {
        return true;
    }
    // A draw that writes memory (vertex data computed in a vertex shader, transform feedback, a
    // draw with the rasterizer off) is used by later draws: skipping it breaks them for the
    if (stores || regs.transform_feedback_enabled != 0 || regs.rasterize_enable == 0) {
        return true;
    }
    const auto& draw_state = maxwell3d->draw_manager.draw_state;
    return !regs.zeta_enable && (draw_state.index_buffer.count <= 6 || draw_state.vertex_buffer.count <= 6);
}

GraphicsPipeline* PipelineCache::BuiltPipeline(GraphicsPipeline* pipeline) noexcept {
    if (pipeline->IsBuilt()) {
        if (pipeline->WasMissed()) [[unlikely]] {
            live.missed.push_back(pipeline->MissedFor());
            pipeline->ReportMissed();
        }
        return pipeline;
    }
    const auto required = [&] {
        workers.Prioritize(pipeline);
        return pipeline;
    };
    if (MustDraw(pipeline->HasSideEffects()) || pipeline->EmulatesGeometry()) {
        return required();
    }
    const auto& regs = maxwell3d->regs;
    const auto wait = WaitForMissedDraw(regs, maxwell3d->draw_manager.draw_state, split_depth, frame);
    if (wait == UntilBuilt) {
        return required();
    }
    if (wait.count() > 0 && frame_wait < MaxFrameWait) {
        workers.Prioritize(pipeline);
        const auto start = std::chrono::steady_clock::now();
        const bool built = pipeline->WaitUntilBuilt(std::min<std::chrono::nanoseconds>(wait, MaxFrameWait - frame_wait));
        frame_wait += std::chrono::steady_clock::now() - start;
        if (built) {
            return pipeline;
        }
    }
    pipeline->missed.Count(frame, regs, FillsTargets(regs, maxwell3d->draw_manager.draw_state));
    return nullptr;
}

PipelineCache::GraphicsHandle PipelineCache::CreateGraphicsPipeline(
    ShaderPools& pools, const GraphicsPipelineCacheKey& key,
    std::span<Shader::Environment* const> envs, PipelineStatistics* statistics,
    bool build_in_parallel, RecordedPrograms::Stages* translated) try {
    auto hash = key.Hash();
    LOG_DEBUG(Render_Vulkan, "{:#016x}", hash);
    TranslatedGraphics result;
    if (!TranslateGraphics(device, profile, host_info, pools, key, envs, result)) {
        return nullptr;
    }
    return BuildGraphicsPipeline(key, result, statistics, build_in_parallel, translated);

} catch (const Shader::Exception& exception) {
    auto hash = key.Hash();
    size_t env_index{0};
    for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
        if (key.unique_hashes[index] == 0) {
            continue;
        }
        Shader::Environment& env{*envs[env_index]};
        ++env_index;

        const u32 cfg_offset{static_cast<u32>(env.StartAddress() + sizeof(Shader::ProgramHeader))};
        Shader::Maxwell::Flow::CFG cfg(env, pools.flow_block, cfg_offset, index == 0);
        env.Dump(hash, key.unique_hashes[index]);
    }
    LOG_ERROR(Render_Vulkan, "{}", exception.what());
    return nullptr;
}

PipelineCache::GraphicsHandle PipelineCache::BuildGraphicsPipeline(
    const GraphicsPipelineCacheKey& key, TranslatedGraphics& result, PipelineStatistics* statistics,
    bool build_in_parallel, RecordedPrograms::Stages* translated) {
    const auto& infos{result.infos};
    GeometryStageEmulation& geometry_emulation{result.geometry};
    const bool emulates_geometry{geometry_emulation.mode != GeometryStageEmulation::Mode::None};
    std::array<vk::ShaderModule, Maxwell::MaxShaderStage> modules;

    for (size_t stage_index = 0; stage_index < Maxwell::MaxShaderStage; ++stage_index) {
        auto& code{result.code[stage_index]};
        if (code.empty()) {
            continue;
        }
        const size_t index{stage_index + 1};
        device.SaveShader(code);
        modules[stage_index] = BuildShader(device, code);
        if (translated && !emulates_geometry && !result.emulates_layer) {
            translated->push_back(
                {.index = static_cast<u32>(stage_index), .info = *infos[stage_index], .code = code});
        }

        // Text log + .spv dump. Text log is gated by gpu_log_level != Off; .spv dump
        // is independent and gated only by gpu_log_shader_dumps.
        const bool should_log = GPU::Logging::IsActive();
        const bool should_dump = Settings::values.gpu_log_shader_dumps.GetValue();
        if (should_log || should_dump) {
            static constexpr std::array stage_names{"vertex", "tess_control", "tess_eval", "geometry", "fragment"};
            const std::string shader_name = std::format("shader_{:016x}_{}", key.unique_hashes[index], stage_names[stage_index]);
            if (should_log) {
                const std::string shader_info = std::format("SPIR-V size: {} bytes, hash: {:016x}",
                    code.size() * sizeof(u32), key.unique_hashes[index]);
                GPU::Logging::GPULogger::GetInstance().LogShaderCompilation(shader_name, shader_info);
            }
            if (should_dump) {
                GPU::Logging::DumpSpirvShader(key.unique_hashes[index],
                                              std::span<const u32>(code.data(), code.size()));
            }
        }

        if (device.HasDebuggingToolAttached()) {
            const std::string name{std::format("Shader {:016x}", key.unique_hashes[index])};
            modules[stage_index].SetObjectNameEXT(name.c_str());
        }
    }
    if (const auto& code{result.geometry_compute}; !code.empty()) {
        device.SaveShader(code);
        if (Settings::values.gpu_log_shader_dumps.GetValue()) {
            GPU::Logging::DumpSpirvShader(key.unique_hashes[4],
                                          std::span<const u32>(code.data(), code.size()));
        }
        geometry_emulation.compute = BuildShader(device, code);
    }
    if (!result.geometry_replay.empty()) {
        geometry_emulation.replay_vertex = BuildShader(device, result.geometry_replay);
    }
    PipelineWorkers* const thread_worker{build_in_parallel ? &workers : nullptr};
    auto pipeline = std::make_unique<GraphicsPipeline>(
        scheduler, buffer_cache, texture_cache, vulkan_pipeline_cache, &shader_notify, device,
        descriptor_pool, guest_descriptor_queue, descriptor_buffer_ring, thread_worker, statistics,
        render_pass_cache, key, std::move(modules), infos, std::move(geometry_emulation),
        &geometry_scratch);
    return pipeline;
}

PipelineCache::GraphicsHandle PipelineCache::CreateGraphicsPipeline(
    const GraphicsPipelineCacheKey& key, const RecordedPrograms::Stages& stages,
    PipelineStatistics* statistics) {
    std::array<const Shader::Info*, Maxwell::MaxShaderStage> infos{};
    std::array<vk::ShaderModule, Maxwell::MaxShaderStage> modules;
    for (const auto& stage : stages) {
        if (stage.index >= infos.size() || infos[stage.index]) {
            return nullptr;
        }
        infos[stage.index] = &stage.info;
        modules[stage.index] = BuildShader(device, stage.code);
    }
    return std::make_unique<GraphicsPipeline>(
        scheduler, buffer_cache, texture_cache, vulkan_pipeline_cache, &shader_notify, device,
        descriptor_pool, guest_descriptor_queue, descriptor_buffer_ring, nullptr, statistics,
        render_pass_cache, key, std::move(modules), infos, GeometryStageEmulation{},
        &geometry_scratch);
}

std::unique_ptr<ComputePipeline> PipelineCache::CreateComputePipeline(
    const ComputePipelineCacheKey& key, const RecordedPrograms::Stages& stages,
    PipelineStatistics* statistics) {
    if (device.HasBrokenCompute() || stages.size() != 1) {
        return nullptr;
    }
    return std::make_unique<ComputePipeline>(
        device, scheduler, vulkan_pipeline_cache, descriptor_pool, guest_descriptor_queue,
        descriptor_buffer_ring, nullptr, statistics, &shader_notify, stages.front().info,
        BuildShader(device, stages.front().code), key.unique_hash);
}

PipelineCache::GraphicsHandle PipelineCache::CreateGraphicsPipeline() {
    GraphicsEnvironments environments;
    GetGraphicsEnvironments(environments, graphics_key.unique_hashes);

    main_pools.ReleaseContents();
    auto pipeline{
        CreateGraphicsPipeline(main_pools, graphics_key, environments.Span(), nullptr, true)};
    if (pipeline) {
        RecordPipeline(graphics_key, *pipeline, environments);
    }
    return pipeline;
}

void PipelineCache::RecordPipeline(const GraphicsPipelineCacheKey& pipeline_key, const GraphicsPipeline& pipeline,
                                   GraphicsEnvironments& environments) {
    if (pipeline_cache_filename.empty()) {
        return;
    }
#ifdef NW_METAL_PRESENT
    if (recorded_failures.Repeated(pipeline_key, pipeline)) {
        QueueVulkanPipelineCacheFlush();
        return;
    }
#endif
    serialization_thread.QueueWork([this, key = pipeline_key, envs = std::move(environments.envs)] {
        boost::container::static_vector<const GenericEnvironment*, Maxwell::MaxShaderProgram>
            env_ptrs;
        for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
            if (key.unique_hashes[index] != 0) {
                env_ptrs.push_back(&envs[index]);
            }
        }
        SerializePipeline(key, env_ptrs, pipeline_cache_filename, CACHE_VERSION);
    });
    QueueVulkanPipelineCacheFlush();
}

std::unique_ptr<ComputePipeline> PipelineCache::CreateComputePipeline(
    const ComputePipelineCacheKey& key, const ShaderInfo* shader) {
    const GPUVAddr program_base{kepler_compute->regs.code_loc.Address()};
    const auto& qmd{kepler_compute->launch_description};
    ComputeEnvironment env{*kepler_compute, *gpu_memory, program_base, qmd.program_start};
    env.SetCachedSize(shader->size_bytes);

    main_pools.ReleaseContents();
    auto pipeline{CreateComputePipeline(main_pools, key, env, nullptr, true)};
    if (!pipeline || pipeline_cache_filename.empty()) {
        return pipeline;
    }
    serialization_thread.QueueWork([this, key, env_ = std::move(env)] {
        SerializePipeline(key, std::array<const GenericEnvironment*, 1>{&env_},
                          pipeline_cache_filename, CACHE_VERSION);
    });
    QueueVulkanPipelineCacheFlush();
    return pipeline;
}

std::unique_ptr<ComputePipeline> PipelineCache::CreateComputePipeline(
    ShaderPools& pools, const ComputePipelineCacheKey& key, Shader::Environment& env,
    PipelineStatistics* statistics, bool build_in_parallel,
    RecordedPrograms::Stages* translated) try {
    auto hash = key.Hash();
    if (device.HasBrokenCompute()) {
        LOG_ERROR(Render_Vulkan, "Skipping {:#016x}", hash);
        return nullptr;
    }

    LOG_DEBUG(Render_Vulkan, "{:#016x}", hash);

    std::vector<u32> code;
    const Shader::IR::Program program{
        TranslateCompute(device, profile, host_info, pools, key, env, code)};
    device.SaveShader(code);
    vk::ShaderModule spv_module{BuildShader(device, code)};
    if (translated) {
        translated->push_back({.index = 0, .info = program.info, .code = code});
    }

    // Text log + .spv dump. Same split as the graphics path.
    const bool should_log = GPU::Logging::IsActive();
    const bool should_dump = Settings::values.gpu_log_shader_dumps.GetValue();
    if (should_log || should_dump) {
        const std::string shader_name = std::format("shader_{:016x}_compute", key.unique_hash);
        if (should_log) {
            const std::string shader_info = std::format("SPIR-V size: {} bytes, hash: {:016x}",
                code.size() * sizeof(u32), key.unique_hash);
            GPU::Logging::GPULogger::GetInstance().LogShaderCompilation(shader_name, shader_info);
        }
        if (should_dump) {
            GPU::Logging::DumpSpirvShader(key.unique_hash,
                                          std::span<const u32>(code.data(), code.size()));
        }
    }

    if (device.HasDebuggingToolAttached()) {
        const auto name{std::format("Shader {:016x}", key.unique_hash)};
        spv_module.SetObjectNameEXT(name.c_str());
    }
    PipelineWorkers* const thread_worker{build_in_parallel ? &workers : nullptr};
    return std::make_unique<ComputePipeline>(device, scheduler, vulkan_pipeline_cache, descriptor_pool,
                                             guest_descriptor_queue, descriptor_buffer_ring,
                                             thread_worker, statistics,
                                             &shader_notify, program.info, std::move(spv_module),
                                             key.unique_hash);

} catch (const Shader::Exception& exception) {
    LOG_ERROR(Render_Vulkan, "{}", exception.what());
    return nullptr;
}

void PipelineCache::SerializeVulkanPipelineCache(const std::filesystem::path& filename,
                                                 const vk::PipelineCache& pipeline_cache,
                                                 u32 cache_version) try {
    std::scoped_lock lock{vulkan_cache_file_mutex};
    std::vector<char> cache_data;
    size_t cache_size = 0;
    if (pipeline_cache) {
        constexpr int MAX_ATTEMPTS = 4;
        VkResult result = VK_INCOMPLETE;
        for (int attempt = 0; attempt < MAX_ATTEMPTS && result == VK_INCOMPLETE; ++attempt) {
            cache_size = 0;
            if (pipeline_cache.Read(&cache_size, nullptr) != VK_SUCCESS) {
                break;
            }
            cache_data.resize(cache_size);
            result = pipeline_cache.Read(&cache_size, cache_data.data());
        }
        if (result != VK_SUCCESS) {
            LOG_WARNING(Render_Vulkan, "Vulkan driver pipelines not saved this time ({})",
                        static_cast<int>(result));
            return;
        }
    }
    std::filesystem::path temp_filename{filename};
    temp_filename += ".tmp";
    {
        std::ofstream file(temp_filename, std::ios::binary);
        file.exceptions(std::ifstream::failbit);
        if (!file.is_open()) {
            LOG_ERROR(Common_Filesystem, "Failed to open Vulkan driver pipeline cache file {}",
                      Common::FS::PathToUTF8String(temp_filename));
            return;
        }
        file.write(VULKAN_CACHE_MAGIC_NUMBER.data(), VULKAN_CACHE_MAGIC_NUMBER.size())
            .write(reinterpret_cast<const char*>(&cache_version), sizeof(cache_version))
            .write(cache_data.data(), cache_size);
        file.flush();
    }
    std::error_code ec;
    std::filesystem::rename(temp_filename, filename, ec);
    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to replace Vulkan driver pipeline cache file {}: {}",
                  Common::FS::PathToUTF8String(filename), ec.message());
        std::filesystem::remove(temp_filename, ec);
        return;
    }
    LOG_INFO(Render_Vulkan, "Vulkan driver pipelines cached at: {}",
             Common::FS::PathToUTF8String(filename));

} catch (const std::ios_base::failure& e) {
    LOG_ERROR(Common_Filesystem, "{}", e.what());
    std::filesystem::path temp_filename{filename};
    temp_filename += ".tmp";
    std::error_code ec;
    std::filesystem::remove(temp_filename, ec);
}

vk::PipelineCache PipelineCache::LoadVulkanPipelineCache(const std::filesystem::path& filename,
                                                         u32 expected_cache_version) {
    const auto create_pipeline_cache = [this](size_t data_size, const void* data) {
        VkPipelineCacheCreateInfo pipeline_cache_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .initialDataSize = data_size,
            .pInitialData = data};
        return device.GetLogical().CreatePipelineCache(pipeline_cache_ci);
    };
    try {
        std::ifstream file(filename, std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            return create_pipeline_cache(0, nullptr);
        }
        file.exceptions(std::ifstream::failbit);
        const auto end{file.tellg()};
        file.seekg(0, std::ios::beg);

        std::array<char, 8> magic_number;
        u32 cache_version;
        file.read(magic_number.data(), magic_number.size())
            .read(reinterpret_cast<char*>(&cache_version), sizeof(cache_version));
        if (magic_number != VULKAN_CACHE_MAGIC_NUMBER || cache_version != expected_cache_version) {
            file.close();
            if (Common::FS::RemoveFile(filename)) {
                if (magic_number != VULKAN_CACHE_MAGIC_NUMBER) {
                    LOG_ERROR(Common_Filesystem, "Invalid Vulkan driver pipeline cache file");
                }
                if (cache_version != expected_cache_version) {
                    LOG_INFO(Common_Filesystem, "Deleting old Vulkan driver pipeline cache");
                }
            } else {
                LOG_ERROR(Common_Filesystem,
                          "Invalid Vulkan pipeline cache file and failed to delete it in \"{}\"",
                          Common::FS::PathToUTF8String(filename));
            }
            return create_pipeline_cache(0, nullptr);
        }

        static constexpr size_t header_size = magic_number.size() + sizeof(cache_version);
        const size_t cache_size = static_cast<size_t>(end) - header_size;
        std::vector<char> cache_data(cache_size);
        file.read(cache_data.data(), cache_size);

        LOG_INFO(Render_Vulkan,
                 "Loaded Vulkan driver pipeline cache: ", Common::FS::PathToUTF8String(filename));

        try {
            return create_pipeline_cache(cache_size, cache_data.data());
        } catch (const vk::Exception& exception) {
            LOG_WARNING(Render_Vulkan, "Driver pipeline cache not usable ({}), starting a new one",
                        exception.what());
            Common::FS::RemoveFile(filename);
            return create_pipeline_cache(0, nullptr);
        }

    } catch (const std::ios_base::failure& e) {
        LOG_ERROR(Common_Filesystem, "{}", e.what());
        if (!Common::FS::RemoveFile(filename)) {
            LOG_ERROR(Common_Filesystem, "Failed to delete Vulkan driver pipeline cache file {}",
                      Common::FS::PathToUTF8String(filename));
        }

        return create_pipeline_cache(0, nullptr);
    }
}

} // namespace Vulkan
