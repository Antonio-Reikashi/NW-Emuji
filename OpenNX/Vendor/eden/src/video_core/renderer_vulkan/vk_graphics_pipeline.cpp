// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <span>

#include <boost/container/small_vector.hpp>
#include <boost/container/static_vector.hpp>
#include <format>

#include "video_core/renderer_vulkan/pipeline_helper.h"

#include "common/alignment.h"
#include "common/bit_field.h"
#include "common/div_ceil.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/pipeline_statistics.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_render_pass_cache.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_texture_cache.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/shader_notify.h"
#include "video_core/texture_cache/texture_cache.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/gpu_logging/gpu_logging.h"
#include "common/settings.h"

#ifdef NDEBUG
#define LAMBDA_FORCEINLINE
#elif defined(_MSC_VER)
#define LAMBDA_FORCEINLINE [[msvc::forceinline]]
#elif defined(__GNUC__) || defined(__clang__)
#define LAMBDA_FORCEINLINE [[gnu::always_inline]]
#endif

namespace Vulkan {
namespace {
using boost::container::small_vector;
using boost::container::static_vector;
using Shader::ImageBufferDescriptor;
using Shader::Backend::SPIRV::RENDERAREA_LAYOUT_OFFSET;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_DOWN_FACTOR_OFFSET;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_POSITION_LIMIT_OFFSET;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_SCALE_PARAMS_OFFSET;
using Shader::Backend::SPIRV::RESCALING_LAYOUT_WORDS_OFFSET;
using Tegra::Texture::TexturePair;
using VideoCore::Surface::PixelFormat;
using VideoCore::Surface::PixelFormatFromDepthFormat;
using VideoCore::Surface::PixelFormatFromRenderTargetFormat;

constexpr size_t NUM_STAGES = Maxwell::MaxShaderStage;


DescriptorLayoutBuilder MakeBuilder(const Device& device, std::span<const Shader::Info> infos) {
    DescriptorLayoutBuilder builder{device};
    for (size_t index = 0; index < infos.size(); ++index) {
        static constexpr std::array stages{
            VK_SHADER_STAGE_VERTEX_BIT,
            VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
            VK_SHADER_STAGE_GEOMETRY_BIT,
            VK_SHADER_STAGE_FRAGMENT_BIT,
        };
        builder.Add(infos[index], stages.at(index));
    }
    return builder;
}

template <class StencilFace>
VkStencilOpState GetStencilFaceState(const StencilFace& face) {
    return {
        .failOp = MaxwellToVK::StencilOp(face.ActionStencilFail()),
        .passOp = MaxwellToVK::StencilOp(face.ActionDepthPass()),
        .depthFailOp = MaxwellToVK::StencilOp(face.ActionDepthFail()),
        .compareOp = MaxwellToVK::ComparisonOp(face.TestFunc()),
        .compareMask = 0,
        .writeMask = 0,
        .reference = 0,
    };
}

bool SupportsPrimitiveRestart(VkPrimitiveTopology topology) {
    static constexpr std::array unsupported_topologies{
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_PATCH_LIST,
        // VK_PRIMITIVE_TOPOLOGY_QUAD_LIST_EXT,
    };
    return std::ranges::find(unsupported_topologies, topology) == unsupported_topologies.end();
}

bool IsLine(VkPrimitiveTopology topology) {
    static constexpr std::array line_topologies{
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        // VK_PRIMITIVE_TOPOLOGY_LINE_LOOP_EXT,
    };
    return std::ranges::find(line_topologies, topology) != line_topologies.end();
}

VkViewportSwizzleNV UnpackViewportSwizzle(u16 swizzle) {
    union Swizzle {
        u32 raw;
        BitField<0, 3, Maxwell::ViewportSwizzle> x;
        BitField<4, 3, Maxwell::ViewportSwizzle> y;
        BitField<8, 3, Maxwell::ViewportSwizzle> z;
        BitField<12, 3, Maxwell::ViewportSwizzle> w;
    };
    const Swizzle unpacked{swizzle};
    return VkViewportSwizzleNV{
        .x = MaxwellToVK::ViewportSwizzle(unpacked.x),
        .y = MaxwellToVK::ViewportSwizzle(unpacked.y),
        .z = MaxwellToVK::ViewportSwizzle(unpacked.z),
        .w = MaxwellToVK::ViewportSwizzle(unpacked.w),
    };
}

PixelFormat DecodeFormat(u8 encoded_format) {
    const auto format{static_cast<Tegra::RenderTargetFormat>(encoded_format)};
    if (format == Tegra::RenderTargetFormat::NONE) {
        return PixelFormat::Invalid;
    }
    return PixelFormatFromRenderTargetFormat(format);
}

RenderPassKey MakeRenderPassKey(const FixedPipelineState& state, const Device& device) {
    RenderPassKey key{};
    std::ranges::transform(state.color_formats, key.color_formats.begin(), DecodeFormat);
    if (state.depth_enabled != 0) {
        const auto depth_format{static_cast<Tegra::DepthFormat>(state.depth_format.Value())};
        key.depth_format = PixelFormatFromDepthFormat(depth_format);
    } else {
        key.depth_format = PixelFormat::Invalid;
    }
    key.samples = MaxwellToVK::MsaaMode(state.msaa_mode);
    const bool has_color = std::ranges::any_of(key.color_formats, [](PixelFormat format) {
        return format != PixelFormat::Invalid;
    });
    key.resolve_color =
        key.samples != VK_SAMPLE_COUNT_1_BIT && has_color && device.IsTiler();
    return key;
}

size_t NumAttachments(const FixedPipelineState& state) {
    size_t num{};
    for (size_t index = 0; index < Maxwell::NumRenderTargets; ++index) {
        const auto format{static_cast<Tegra::RenderTargetFormat>(state.color_formats[index])};
        if (format != Tegra::RenderTargetFormat::NONE) {
            num = index + 1;
        }
    }
    return num;
}

template <typename Spec>
bool Passes(const std::array<vk::ShaderModule, NUM_STAGES>& modules,
            const std::array<Shader::Info, NUM_STAGES>& stage_infos) {
    for (size_t stage = 0; stage < NUM_STAGES; ++stage) {
        if (!Spec::enabled_stages[stage] && modules[stage]) {
            return false;
        }
        const auto& info{stage_infos[stage]};
        if constexpr (!Spec::has_storage_buffers) {
            if (!info.storage_buffers_descriptors.empty()) {
                return false;
            }
        }
        if constexpr (!Spec::has_texture_buffers) {
            if (!info.texture_buffer_descriptors.empty()) {
                return false;
            }
        }
        if constexpr (!Spec::has_image_buffers) {
            if (!info.image_buffer_descriptors.empty()) {
                return false;
            }
        }
        if constexpr (!Spec::has_images) {
            if (!info.image_descriptors.empty()) {
                return false;
            }
        }
    }
    return true;
}

using ConfigureFuncPtr = bool (*)(GraphicsPipeline*, bool);

template <typename Spec, typename... Specs>
ConfigureFuncPtr FindSpec(const std::array<vk::ShaderModule, NUM_STAGES>& modules,
                          const std::array<Shader::Info, NUM_STAGES>& stage_infos) {
    if constexpr (sizeof...(Specs) > 0) {
        if (!Passes<Spec>(modules, stage_infos)) {
            return FindSpec<Specs...>(modules, stage_infos);
        }
    }
    return GraphicsPipeline::MakeConfigureSpecFunc<Spec>();
}

struct SimpleVertexFragmentSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, true};
    static constexpr bool has_storage_buffers = false;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = false;
};

struct SimpleVertexSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, false};
    static constexpr bool has_storage_buffers = false;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = false;
};

struct SimpleStorageSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, true};
    static constexpr bool has_storage_buffers = true;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = false;
};

struct SimpleImageSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, false, false, false, true};
    static constexpr bool has_storage_buffers = false;
    static constexpr bool has_texture_buffers = false;
    static constexpr bool has_image_buffers = false;
    static constexpr bool has_images = true;
};

struct DefaultSpec {
    static constexpr std::array<bool, 5> enabled_stages{true, true, true, true, true};
    static constexpr bool has_storage_buffers = true;
    static constexpr bool has_texture_buffers = true;
    static constexpr bool has_image_buffers = true;
    static constexpr bool has_images = true;
};

ConfigureFuncPtr ConfigureFunc(const std::array<vk::ShaderModule, NUM_STAGES>& modules,
                               const std::array<Shader::Info, NUM_STAGES>& infos,
                               bool emulates_geometry) {
    if (emulates_geometry) {
        return GraphicsPipeline::MakeConfigureSpecFunc<DefaultSpec>();
    }
    return FindSpec<SimpleVertexSpec, SimpleVertexFragmentSpec, SimpleStorageSpec, SimpleImageSpec,
                    DefaultSpec>(modules, infos);
}

VideoCommon::DepthAspects DepthWrites(const Tegra::Engines::Maxwell3D::Regs& regs) {
    using VideoCommon::DepthAspects;
    return (regs.DrawsChangeDepth() ? DepthAspects::Depth : DepthAspects::None) |
           (regs.DrawsChangeStencil() ? DepthAspects::Stencil : DepthAspects::None);
}

} // Anonymous namespace

// TODO(crueter): This is the worst-formatted code I have EVER seen
GraphicsPipeline::GraphicsPipeline(
    Scheduler& scheduler_, BufferCache& buffer_cache_, TextureCache& texture_cache_,
    vk::PipelineCache& pipeline_cache_, VideoCore::ShaderNotify* shader_notify,
    const Device& device_, DescriptorPool& descriptor_pool,
    GuestDescriptorQueue& guest_descriptor_queue_, DescriptorBufferRing& descriptor_buffer_ring_,
    PipelineWorkers* worker_thread,
    PipelineStatistics* pipeline_statistics, RenderPassCache& render_pass_cache,
    const GraphicsPipelineCacheKey& key_, std::array<vk::ShaderModule, NUM_STAGES> stages,
    const std::array<const Shader::Info*, NUM_STAGES>& infos, GeometryStageEmulation geometry_,
    GeometryScratch* geometry_scratch_)
    : key{key_}, device{device_}, texture_cache{texture_cache_}, buffer_cache{buffer_cache_},
      pipeline_cache(pipeline_cache_), scheduler{scheduler_},
      guest_descriptor_queue{guest_descriptor_queue_},
      descriptor_buffer_ring{descriptor_buffer_ring_}, spv_modules{std::move(stages)},
      geometry{std::move(geometry_)}, geometry_scratch{geometry_scratch_} {
    if (shader_notify) {
        shader_notify->MarkShaderBuilding();
    }
    bool writes_beyond_vertex = false;
    for (size_t stage = 0; stage < NUM_STAGES; ++stage) {
        const Shader::Info* const info{infos[stage]};
        if (!info) {
            continue;
        }
        const bool writes = info->stores_global_memory ||
                            std::ranges::any_of(info->storage_buffers_descriptors,
                                                [](const auto& d) { return d.is_written; }) ||
                            std::ranges::any_of(info->image_buffer_descriptors,
                                                [](const auto& d) { return d.is_written; }) ||
                            std::ranges::any_of(info->image_descriptors,
                                                [](const auto& d) { return d.is_written; });
        has_side_effects |= writes;
        writes_beyond_vertex |= writes && stage != 0;
        stage_infos[stage] = *info;
        selects_viewport |= info->stores[Shader::IR::Attribute::ViewportIndex] ||
                            info->stores[Shader::IR::Attribute::ViewportMask];
        enabled_uniform_buffer_masks[stage] = info->constant_buffer_mask;
        std::ranges::copy(info->constant_buffer_used_sizes, uniform_buffer_sizes[stage].begin());
        num_image_elements += Shader::NumDescriptors(info->texture_buffer_descriptors);
        num_image_elements += Shader::NumDescriptors(info->image_buffer_descriptors);
        num_textures += Shader::NumDescriptors(info->texture_descriptors);
        num_image_elements += Shader::NumDescriptors(info->texture_descriptors);
        num_image_elements += Shader::NumDescriptors(info->image_descriptors);
        for (const auto& desc : info->texture_descriptors) {
            uses_attribute_handle |= desc.cbuf_index == Shader::ATTRIBUTE_HANDLE_CBUF_INDEX;
        }
        num_descriptor_entries += NumDescriptorEntries(*info);
    }
    writes_in_vertex_only =
        has_side_effects && !writes_beyond_vertex && !infos[1] && !infos[2] && !infos[3];
    fragment_has_color0_output = stage_infos[NUM_STAGES - 1].stores_frag_color[0];

    Shader::Info geometry_buffers;
    geometry_buffers.storage_buffers_descriptors.assign(
        geometry.NumBindings(), Shader::StorageBufferDescriptor{.count = 1, .is_written = true});
    num_descriptor_entries += geometry.NumBindings();
    DescriptorLayoutBuilder builder{device};
    if (EmulatesGeometry()) {
        builder.AddDescriptors(geometry_buffers,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT);
        for (size_t stage = 0; stage < NUM_STAGES; ++stage) {
            static constexpr std::array stages{
                VK_SHADER_STAGE_VERTEX_BIT,
                VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                VK_SHADER_STAGE_COMPUTE_BIT,
                VK_SHADER_STAGE_FRAGMENT_BIT,
            };
            builder.AddDescriptors(stage_infos[stage], stages[stage]);
        }
    } else {
        builder = MakeBuilder(device, stage_infos);
    }
    uses_push_descriptor = builder.CanUsePushDescriptor() && !EmulatesGeometry();
#ifdef NW_METAL_PRESENT
    if (scheduler.direct_bindings && !EmulatesGeometry() && !uses_attribute_handle &&
        !has_side_effects && builder.CanPushSimpleDraw()) {
        uses_push_descriptor = true;
    }
#endif
    uses_descriptor_buffer = builder.CanUseDescriptorBuffer() && descriptor_buffer_ring.IsValid() &&
                             !EmulatesGeometry();
    descriptor_set_layout =
        builder.CreateDescriptorSetLayout(uses_push_descriptor, uses_descriptor_buffer);
    if (uses_descriptor_buffer) {
        descriptor_buffer_layout = builder.MakeDescriptorBufferLayout(*descriptor_set_layout);
        if (!descriptor_buffer_ring.CanAllocate(descriptor_buffer_layout.size)) {
            LOG_WARNING(Render_Vulkan,
                        "Graphics pipeline {:016X} needs {} descriptor bytes per draw, falling back "
                        "to sets",
                        key.Hash(), descriptor_buffer_layout.size);
            uses_descriptor_buffer = false;
            descriptor_buffer_layout = {};
            descriptor_set_layout = builder.CreateDescriptorSetLayout(uses_push_descriptor);
        }
    }

    const VkDescriptorSetLayout set_layout{*descriptor_set_layout};
    using Shader::Backend::SPIRV::GEOMETRY_PUSH_CONSTANT_SIZE;
    pipeline_layout = builder.CreatePipelineLayout(
        set_layout, EmulatesGeometry() ? GEOMETRY_PUSH_CONSTANT_SIZE : 0);
    if (!uses_descriptor_buffer) {
        descriptor_update_template =
            builder.CreateTemplate(set_layout, *pipeline_layout, uses_push_descriptor);
        if (!uses_push_descriptor && !EmulatesGeometry()) {
            descriptor_allocator = descriptor_pool.Allocator(device, scheduler, set_layout, stage_infos);
        } else if (EmulatesGeometry()) {
            std::array<Shader::Info, NUM_STAGES + 1> bank_infos;
            std::ranges::copy(stage_infos, bank_infos.begin());
            bank_infos[NUM_STAGES] = geometry_buffers;
            descriptor_allocator =
                descriptor_pool.Allocator(device, scheduler, set_layout, bank_infos);
        }
    }
    if (EmulatesGeometry()) {
        const VkPushConstantRange range{
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
            .offset = 0,
            .size = GEOMETRY_PUSH_CONSTANT_SIZE,
        };
        geometry_layout = device.GetLogical().CreatePipelineLayout({
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = 1,
            .pSetLayouts = &set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &range,
        });
    }

#if defined(__APPLE__) && TARGET_OS_SIMULATOR
    const auto supported = [&] {
        const auto pass_key = MakeRenderPassKey(key.state, device);
        u32 storage = 0;
        for (const auto format : pass_key.color_formats) {
            if (format != PixelFormat::Invalid) {
                const bool wide = format == PixelFormat::A2B10G10R10_UNORM ||
                                  format == PixelFormat::B10G11R11_FLOAT;
                storage += wide ? 8u : VideoCore::Surface::BytesPerBlock(format);
            }
        }
        if (storage == 0 && pass_key.depth_format == PixelFormat::Invalid) {
            LOG_WARNING(Render_Vulkan, "NWGPU no_attachments pipeline={:016X}", key.Hash());
            return false;
        }
        storage *= static_cast<u32>(pass_key.samples);
        if (storage > 32) {
            LOG_WARNING(Render_Vulkan, "NWGPU tile pipeline={:016X} estimate={} limit=32",
                        key.Hash(), storage);
            return false;
        }
        return true;
    };
    if (!supported()) {
        is_built.store(true, std::memory_order_release);
        if (shader_notify) shader_notify->MarkShaderComplete();
        return;
    }
#endif
    const bool built_during_play = worker_thread != nullptr;
    auto func{[this, shader_notify, &render_pass_cache, pipeline_statistics, built_during_play,
               queued = std::chrono::steady_clock::now()] {
        const auto started = std::chrono::steady_clock::now();
        const auto pass_key = MakeRenderPassKey(key.state, device);
        Validate();
        try {
            const VkRenderPass render_pass{render_pass_cache.Get(pass_key)};
            const auto start = std::chrono::steady_clock::now();
            auto ready = MakePipeline(render_pass);
            if (EmitsGeometry()) {
                capture_pipeline = MakePipeline(render_pass, true);
            }
            if (EmulatesGeometry()) {
                geometry_pipeline = device.GetLogical().CreateComputePipeline(
                    {
                        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                        .pNext = nullptr,
                        .flags = 0,
                        .stage{
                            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                            .pNext = nullptr,
                            .flags = 0,
                            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                            .module = *geometry.compute,
                            .pName = "main",
                            .pSpecializationInfo = nullptr,
                        },
                        .layout = *geometry_layout,
                        .basePipelineHandle = 0,
                        .basePipelineIndex = 0,
                    },
                    *pipeline_cache);
            }
            pipeline = std::move(ready);
            if (built_during_play) {
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - start);
                LOG_INFO(Render_Vulkan, "NWGPU graphics queue_ms={:.3f} create_ms={:.3f}",
                         std::chrono::duration<double, std::milli>(started - queued).count(),
                         elapsed.count() / 1000.0);
            }
        } catch (const vk::Exception& exception) {
            LOG_CRITICAL(Render_Vulkan,
                         "Graphics pipeline {:016X} not built ({}, {} samplers in its set, {}): its "
                         "draws are skipped",
                         key.Hash(), exception.what(), num_textures,
                         uses_push_descriptor ? "pushed" : "descriptor set");
            std::scoped_lock lock{build_mutex};
            is_built = true;
            build_condvar.notify_all();
            if (shader_notify) {
                shader_notify->MarkShaderComplete();
            }
            return;
        }
        if (pipeline_statistics) {
            pipeline_statistics->Collect(device, *pipeline);
        }

        std::scoped_lock lock{build_mutex};
        is_built = true;
        build_condvar.notify_all();
        if (shader_notify) {
            shader_notify->MarkShaderComplete();
        }
    }};
    if (worker_thread) {
        worker_thread->Hold(this, std::move(func), &missed.latest);
    } else {
        func();
    }
    configure_func = ConfigureFunc(spv_modules, stage_infos, EmulatesGeometry());
}

void LeftOutDraws::Count(u32 frame, const Tegra::Engines::Maxwell3D::Regs& regs, bool fills) noexcept {
    if (total++ == 0) {
        since = std::chrono::steady_clock::now();
        const bool has_color = regs.rt_control.count != 0;
        const auto& rt = regs.rt[regs.rt_control.Map(0)];
        target = {has_color ? rt.width : regs.zeta_size.width, has_color ? rt.height : regs.zeta_size.height,
                  has_color ? static_cast<u32>(rt.format) : static_cast<u32>(regs.zeta.format), fills};
    }
    latest.Count(frame);
}

void LeftOutDraws::Continue(const LeftOutDraws& earlier) noexcept {
    if (earlier.total == 0) {
        return;
    }
    if (total == 0) {
        since = earlier.since;
        target = earlier.target;
        latest.Continue(earlier.latest);
    }
    total += earlier.total;
}

void GraphicsPipeline::ReportMissed() noexcept {
    const u32 draws = std::exchange(missed.total, 0);
    if (std::getenv("NWVK_REPORT_FIRST_USE") == nullptr) {
        return;
    }
    const u32 limit = missed.target.fills ? 19 : 13;
    static std::chrono::steady_clock::time_point minute;
    static u32 lines = 0, held_back = 0;
    const auto now = std::chrono::steady_clock::now();
    if (now - minute >= std::chrono::minutes{1}) {
        minute = now;
        lines = 0;
        if (held_back != 0) {
            LOG_INFO(Render_Vulkan, "NWGPU missed lines held back={}", std::exchange(held_back, 0));
        }
    }
    if (lines >= limit) {
        ++held_back;
        return;
    }
    ++lines;
    LOG_INFO(Render_Vulkan, "NWGPU missed pipeline={:016X} draws={} ms={:.1f} fills={} target={}x{} format={:02x} fragment={:016x}",
             key.Hash(), draws, std::chrono::duration<double, std::milli>(now - missed.since).count(), missed.target.fills,
             missed.target.width, missed.target.height, missed.target.format, key.unique_hashes[5]);
}

void GraphicsPipeline::AddTransition(GraphicsPipeline* transition, const GraphicsPipelineCacheKey& requested) {
    transition_keys.push_back(requested);
    transitions.push_back(transition);
}

template <typename Spec>
bool GraphicsPipeline::ConfigureImpl(bool is_indexed) {
    boost::container::small_vector<VideoCommon::ImageViewInOut, 64> views;
    boost::container::small_vector<VideoCommon::SamplerId, 64> samplers;
    views.reserve(num_image_elements);
    samplers.reserve(num_textures);

    texture_cache.SynchronizeDescriptors(false);

    buffer_cache.SetUniformBuffersState(enabled_uniform_buffer_masks, &uniform_buffer_sizes);

    const auto& regs{maxwell3d->regs};
    const bool via_header_index{regs.sampler_binding == Maxwell::SamplerBinding::ViaHeaderBinding};
    const auto config_stage{[&](size_t stage) LAMBDA_FORCEINLINE {
        const Shader::Info& info{stage_infos[stage]};
        buffer_cache.UnbindGraphicsStorageBuffers(stage);
        if constexpr (Spec::has_storage_buffers) {
            size_t ssbo_index{};
            for (const auto& desc : info.storage_buffers_descriptors) {
                ASSERT(desc.count == 1);
                buffer_cache.BindGraphicsStorageBuffer(stage, ssbo_index, desc.cbuf_index,
                                                       desc.cbuf_offset, desc.is_written);
                ++ssbo_index;
            }
        }
        const auto& cbufs{maxwell3d->state.shader_stages[stage].const_buffers};
        const auto read_cbuf{[&](u32 cbuf_index, u32 cbuf_offset) -> u32 {
            if (u64{cbuf_offset} + sizeof(u32) > cbufs[cbuf_index].size) {
                return 0;
            }
            return gpu_memory->Read<u32>(cbufs[cbuf_index].address + cbuf_offset);
        }};
        const auto read_handle{[&](const auto& desc, u32 index) {
            if (desc.cbuf_index == Shader::ATTRIBUTE_HANDLE_CBUF_INDEX) {
                return TexturePair(attribute_handle, via_header_index);
            }
            ASSERT(cbufs[desc.cbuf_index].enabled);
            const u32 index_offset{index << desc.size_shift};
            u32 offset{desc.cbuf_offset + index_offset};
            if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&>) {
                if (desc.has_index_cbuf) {
                    ASSERT(cbufs[desc.index_cbuf_index].enabled);
                    offset += read_cbuf(desc.index_cbuf_index, desc.index_cbuf_offset)
                              << desc.index_shift;
                }
            }
            if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                          std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
                if (desc.has_secondary) {
                    ASSERT(cbufs[desc.secondary_cbuf_index].enabled);
                    const u32 second_offset{desc.secondary_cbuf_offset};
                    const u32 lhs_raw{(read_cbuf(desc.cbuf_index, offset) << desc.shift_left) & desc.mask};
                    const u32 rhs_raw{(read_cbuf(desc.secondary_cbuf_index, second_offset)
                                       << desc.secondary_shift_left) &
                                      desc.secondary_mask};
                    const u32 raw{lhs_raw | rhs_raw};
                    return TexturePair(raw, via_header_index);
                }
            }
            u32 raw{read_cbuf(desc.cbuf_index, offset)};
            if constexpr (std::is_same_v<decltype(desc), const Shader::TextureDescriptor&> ||
                          std::is_same_v<decltype(desc), const Shader::TextureBufferDescriptor&>) {
                raw &= desc.mask;
            }
            return TexturePair(raw, via_header_index);
        }};
        const auto add_image{[&](const auto& desc, bool blacklist) LAMBDA_FORCEINLINE {
            for (u32 index = 0; index < desc.count; ++index) {
                const auto handle{read_handle(desc, index)};
                views.push_back({
                    .index = handle.first,
                    .blacklist = blacklist,
                    .id = {}
                });
            }
        }};
        if constexpr (Spec::has_texture_buffers) {
            for (const auto& desc : info.texture_buffer_descriptors) {
                add_image(desc, false);
            }
        }
        if constexpr (Spec::has_image_buffers) {
            for (const auto& desc : info.image_buffer_descriptors) {
                add_image(desc, false);
            }
        }
        for (const auto& desc : info.texture_descriptors) {
            for (u32 index = 0; index < desc.count; ++index) {
                const auto handle{read_handle(desc, index)};
                views.push_back({handle.first});

                VideoCommon::SamplerId sampler{texture_cache.GetSamplerId(handle.second, false)};
                samplers.push_back(sampler);
            }
        }
        if constexpr (Spec::has_images) {
            for (const auto& desc : info.image_descriptors) {
                add_image(desc, desc.is_written);
            }
        }

        return true;
    }};
    if constexpr (Spec::enabled_stages[0]) {
        config_stage(0);
    }
    if constexpr (Spec::enabled_stages[1]) {
        config_stage(1);
    }
    if constexpr (Spec::enabled_stages[2]) {
        config_stage(2);
    }
    if constexpr (Spec::enabled_stages[3]) {
        config_stage(3);
    }
    if constexpr (Spec::enabled_stages[4]) {
        config_stage(4);
    }
    ASSERT(views.size() == num_image_elements);
    ASSERT(samplers.size() == num_textures);
    texture_cache.FillImageViews(std::span(views.data(), views.size()), false, Spec::has_images);

    VideoCommon::ImageViewInOut* texture_buffer_it{views.data()};
    const auto bind_stage_info{[&](size_t stage) LAMBDA_FORCEINLINE {
        size_t index{};
        const auto add_buffer{[&](const auto& desc) {
            constexpr bool is_image = std::is_same_v<decltype(desc), const ImageBufferDescriptor&>;
            for (u32 i = 0; i < desc.count; ++i) {
                bool is_written{false};
                if constexpr (is_image) {
                    is_written = desc.is_written;
                }
                ImageView& image_view{texture_cache.GetImageView(texture_buffer_it->id)};
                PixelFormat format{image_view.format};
                if constexpr (is_image) {
                    if (const auto explicit_format{PixelFormatFromImageFormat(desc.format)}) {
                        format = *explicit_format;
                    }
                }
                buffer_cache.BindGraphicsTextureBuffer(stage, index, image_view.GpuAddr(),
                                                       image_view.BufferSize(), format,
                                                       is_written, is_image);
                ++index;
                ++texture_buffer_it;
            }
        }};
        buffer_cache.UnbindGraphicsTextureBuffers(stage);

        const Shader::Info& info{stage_infos[stage]};
        if constexpr (Spec::has_texture_buffers) {
            for (const auto& desc : info.texture_buffer_descriptors) {
                add_buffer(desc);
            }
        }
        if constexpr (Spec::has_image_buffers) {
            for (const auto& desc : info.image_buffer_descriptors) {
                add_buffer(desc);
            }
        }
        texture_buffer_it += Shader::NumDescriptors(info.texture_descriptors);
        if constexpr (Spec::has_images) {
            texture_buffer_it += Shader::NumDescriptors(info.image_descriptors);
        }
    }};
    if constexpr (Spec::enabled_stages[0]) {
        bind_stage_info(0);
    }
    if constexpr (Spec::enabled_stages[1]) {
        bind_stage_info(1);
    }
    if constexpr (Spec::enabled_stages[2]) {
        bind_stage_info(2);
    }
    if constexpr (Spec::enabled_stages[3]) {
        bind_stage_info(3);
    }
    if constexpr (Spec::enabled_stages[4]) {
        bind_stage_info(4);
    }

    if (regs.transform_feedback_enabled != 0) {
        scheduler.RequestOutsideRenderPassOperationContext();
    }

    buffer_cache.UpdateGraphicsBuffers(is_indexed);
    buffer_cache.BindHostGeometryBuffers(is_indexed);
    if (EmulatesGeometry() && !PrepareGeometryDraw(is_indexed)) {
        return false;
    }

    guest_descriptor_queue.Acquire(scheduler, num_descriptor_entries, uses_descriptor_buffer);
    if (EmulatesGeometry()) {
        const auto add_range = [this](const GeometryScratch::Range& range) {
            guest_descriptor_queue.AddBuffer(range.buffer, range.offset, range.size);
        };
        add_range(geometry_draw.records);
        add_range(geometry_draw.indices);
        if (EmitsGeometry()) {
            add_range(geometry_draw.out_vertices);
            add_range(geometry_draw.out_indices);
        }
    }

    RescalingPushConstant rescaling;
    RenderAreaPushConstant render_area;
    const VideoCommon::SamplerId* samplers_it{samplers.data()};
    const VideoCommon::ImageViewInOut* views_it{views.data()};
    const auto prepare_stage{[&](size_t stage) LAMBDA_FORCEINLINE {
        buffer_cache.BindHostStageBuffers(stage);
        PushImageDescriptors(texture_cache, guest_descriptor_queue, stage_infos[stage], rescaling,
                             samplers_it, views_it);
        const auto& info{stage_infos[stage]};
        if (info.uses_render_area) {
            render_area.uses_render_area = true;
            render_area.words = {static_cast<float>(regs.surface_clip.width),
                                 static_cast<float>(regs.surface_clip.height)};
        }
    }};
    if constexpr (Spec::enabled_stages[0]) {
        prepare_stage(0);
    }
    if constexpr (Spec::enabled_stages[1]) {
        prepare_stage(1);
    }
    if constexpr (Spec::enabled_stages[2]) {
        prepare_stage(2);
    }
    if constexpr (Spec::enabled_stages[3]) {
        prepare_stage(3);
    }
    if constexpr (Spec::enabled_stages[4]) {
        prepare_stage(4);
    }
    buffer_cache.any_buffer_uploaded = false;
    texture_cache.UpdateRenderTargets(false);
    texture_cache.CheckFeedbackLoop(std::span<const VideoCommon::ImageViewInOut>{views.data(),
                                                                                 views.size()});
    if (scheduler.IsBarrierDeferred() &&
        texture_cache.SamplesRenderTarget(std::span<const VideoCommon::ImageViewInOut>{
            views.data(), views.size()})) {
        scheduler.RequestOutsideRenderPassOperationContext();
    }
    if (IsBuilt() && !pipeline) {
        return false;
    }
    return ConfigureDraw(rescaling, render_area);
}


bool GraphicsPipeline::ConfigureDraw(const RescalingPushConstant& rescaling,
                                     const RenderAreaPushConstant& render_area) {
    const void* const descriptor_data{guest_descriptor_queue.UpdateData()};
    if (EmulatesGeometry()) {
        geometry_draw.rescaling = rescaling.Data();
    }

    VkDeviceSize descriptor_buffer_offset{};
    u32 descriptor_buffer_chunk{};
    if (descriptor_set_layout && uses_descriptor_buffer) {
        const auto* const entries = static_cast<const DescriptorUpdateEntry*>(descriptor_data);
        const bool reuse_allocation =
            last_descriptor_buffer_generation == descriptor_buffer_ring.CurrentGeneration() &&
            last_descriptor_payload.size() == num_descriptor_entries &&
            std::memcmp(last_descriptor_payload.data(), entries,
                        num_descriptor_entries * sizeof(DescriptorUpdateEntry)) == 0;
        if (reuse_allocation) {
            descriptor_buffer_offset = last_descriptor_buffer_offset;
            descriptor_buffer_chunk = last_descriptor_buffer_chunk;
            descriptor_buffer_ring.TouchFrame(scheduler);
        } else {
            const DescriptorBufferRing::Allocation alloc{
                descriptor_buffer_ring.Allocate(scheduler, descriptor_buffer_layout.size)};
            if (!alloc.host) {
                LOG_DEBUG(Render_Vulkan, "Failed to reserve descriptor memory, skipping draw");
                return false;
            }
            WriteDescriptorBuffer(device, descriptor_buffer_layout, entries, alloc.host);
            descriptor_buffer_offset = alloc.offset;
            descriptor_buffer_chunk = alloc.chunk;
            last_descriptor_buffer_offset = alloc.offset;
            last_descriptor_buffer_chunk = alloc.chunk;
            last_descriptor_buffer_generation = alloc.generation;
            last_descriptor_payload.assign(entries, entries + num_descriptor_entries);
        }
    }

    scheduler.RequestRenderpass(texture_cache.GetFramebuffer(), DepthWrites(maxwell3d->regs));
    if (has_side_effects) {
        if (writes_in_vertex_only) {
            scheduler.NoteVertexWrites();
        } else {
            scheduler.NoteShaderWrites();
        }
    }
    if (!is_built.load(std::memory_order_acquire)) {
        // Wait for the pipeline to be built
        scheduler.Record([this](vk::CommandBuffer) {
#ifdef NW_METAL_PRESENT
            const auto begin = std::chrono::steady_clock::now();
#endif
            std::unique_lock lock{build_mutex};
            build_condvar.wait(lock, [this] { return is_built.load(std::memory_order::relaxed); });
#ifdef NW_METAL_PRESENT
            lock.unlock();
            const auto ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - begin).count();
            if (ms > 2.0) {
                LOG_INFO(Render_Vulkan, "NWGPU required graphics pipeline wait {:.3f} ms", ms);
            }
#endif
        });
    }
    const bool is_rescaling{texture_cache.IsRescaling()};
    const bool update_rescaling{scheduler.UpdateRescaling(is_rescaling)};
    const bool bind_pipeline{scheduler.UpdateGraphicsPipeline(this)};
    const bool bind_descriptor_buffer{
        descriptor_set_layout && uses_descriptor_buffer &&
        scheduler.UpdateDescriptorBufferChunk(descriptor_buffer_chunk)};

    // Log graphics pipeline binding
    if (bind_pipeline && GPU::Logging::IsActive() &&
        Settings::values.gpu_log_vulkan_calls.GetValue()) {
        const std::string pipeline_info = std::format("hash={:#016x}", key.Hash());
        GPU::Logging::GPULogger::GetInstance().LogPipelineBind(false, pipeline_info);
    }

    bool update_descriptors = true;
    bool reuse_set = false;
    const auto scale_params = RescalingScaleParams();
    const auto position_limit = CurrentPositionLimit(is_rescaling);
    bool packed = false;
    bool push = true;
#ifdef NW_METAL_PRESENT
    auto& count = scheduler.draw_constants;
    packed = device.IsMoltenVK() && !render_area.uses_render_area && !EmulatesGeometry();
    if (packed) {
        static_assert(RESCALING_LAYOUT_WORDS_OFFSET == 0 &&
                      RESCALING_LAYOUT_DOWN_FACTOR_OFFSET == 24 &&
                      Shader::Backend::SPIRV::BASE_INSTANCE_OFFSET == 28 &&
                      RESCALING_LAYOUT_SCALE_PARAMS_OFFSET == 32 &&
                      RESCALING_LAYOUT_POSITION_LIMIT_OFFSET == 48 &&
                      sizeof(DrawConstants::Block) == sizeof(Shader::Backend::SPIRV::RescalingLayout));
        const auto block = DrawConstants::Pack(rescaling.Data(), scale_params, is_rescaling,
                                               device.PushBaseInstance() ? first_instance : 0,
                                               position_limit);
        push = count.Update(block, bind_pipeline || update_rescaling);
    } else {
        count.Invalidate();
    }
#endif
    if (descriptor_set_layout && !uses_descriptor_buffer && (!uses_push_descriptor || packed)) {
        const auto* const entries = static_cast<const DescriptorUpdateEntry*>(descriptor_data);
        const bool same = last_descriptor_payload.size() == num_descriptor_entries &&
            std::memcmp(last_descriptor_payload.data(), entries,
                        num_descriptor_entries * sizeof(DescriptorUpdateEntry)) == 0;
        update_descriptors = bind_pipeline || !same;
#ifdef NW_METAL_PRESENT
        if (packed) {
            const auto tick = scheduler.CurrentTick();
            const auto action = DrawConstants::Binding(same, bind_pipeline, uses_push_descriptor,
                                                       last_set_tick, tick);
            reuse_set = action == DrawConstants::Action::Rebind;
            update_descriptors = action != DrawConstants::Action::Keep;
            last_set_tick = tick;
        }
        if (packed && update_descriptors) {
            if (uses_push_descriptor) ++count.pushed;
            else if (reuse_set) ++count.rebound;
            else ++count.written;
        }
#endif
        if (!same) {
            last_descriptor_payload.assign(entries, entries + num_descriptor_entries);
        }
    }
#ifdef NW_METAL_PRESENT
    if (packed && !bind_pipeline && !push && !uses_descriptor_buffer &&
        (!descriptor_set_layout || !update_descriptors)) {
        ++count.skipped;
        return true;
    }
#endif
    scheduler.Record([this, descriptor_data, bind_pipeline, update_descriptors, packed, push, reuse_set,
                      descriptor_buffer_offset, descriptor_buffer_chunk, bind_descriptor_buffer,
                      rescaling_data = rescaling.Data(), is_rescaling, update_rescaling,
                      first = first_instance, scale_params, position_limit,
                      uses_position_limit = stage_infos.back().uses_position_limit,
                      uses_render_area = render_area.uses_render_area,
                      render_area_data = render_area.words,
                      emulates_geometry = EmulatesGeometry(),
                      geometry_layout_data = geometry_draw.layout](vk::CommandBuffer cmdbuf) {
        if (!pipeline) return;
        if (bind_descriptor_buffer) {
            const VkDescriptorBufferBindingInfoEXT binding_info{
                descriptor_buffer_ring.BindingInfo(descriptor_buffer_chunk)};
            cmdbuf.BindDescriptorBuffersEXT(binding_info);
        }
        if (bind_pipeline) {
            cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline);
        }
#ifdef NW_METAL_PRESENT
        if (packed) {
            if (push) {
                const auto block = DrawConstants::Pack(rescaling_data, scale_params, is_rescaling,
                                                       device.PushBaseInstance() ? first : 0,
                                                       position_limit);
                cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS, block);
            }
        } else
#endif
        {
            cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                 RESCALING_LAYOUT_WORDS_OFFSET, sizeof(rescaling_data),
                                 rescaling_data.data());
            cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                 RESCALING_LAYOUT_SCALE_PARAMS_OFFSET, sizeof(scale_params),
                                 scale_params.data());
            if (uses_position_limit) {
                cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                     RESCALING_LAYOUT_POSITION_LIMIT_OFFSET,
                                     sizeof(position_limit), position_limit.data());
            }
            if (device.PushBaseInstance()) {
                cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                     Shader::Backend::SPIRV::BASE_INSTANCE_OFFSET, sizeof(first), &first);
            }
            if (update_rescaling) {
                const f32 config_down_factor{std::bit_cast<f32>(scale_params[3])};
                const f32 scale_down_factor{is_rescaling ? config_down_factor : 1.0f};
                cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                     RESCALING_LAYOUT_DOWN_FACTOR_OFFSET, sizeof(scale_down_factor),
                                     &scale_down_factor);
            }
            if (uses_render_area) {
                cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                     RENDERAREA_LAYOUT_OFFSET, sizeof(render_area_data),
                                     &render_area_data);
            }
            if (emulates_geometry) {
                cmdbuf.PushConstants(*pipeline_layout, VK_SHADER_STAGE_ALL_GRAPHICS,
                                     Shader::Backend::SPIRV::GEOMETRY_LAYOUT_OFFSET,
                                     sizeof(geometry_layout_data), &geometry_layout_data);
            }
        }
        if (!descriptor_set_layout) {
            return;
        }
        if (uses_descriptor_buffer) {
            const u32 buffer_index{};
            cmdbuf.SetDescriptorBufferOffsetsEXT(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout,
                                                 0, buffer_index, descriptor_buffer_offset);
        } else if (uses_push_descriptor) {
            if (!update_descriptors) return;
            cmdbuf.PushDescriptorSetWithTemplateKHR(*descriptor_update_template, *pipeline_layout,
                                                    0, descriptor_data);
        } else if (reuse_set && geometry_descriptor_set) {
            cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout, 0,
                                      geometry_descriptor_set, nullptr);
        } else if (update_descriptors) {
            const VkDescriptorSet descriptor_set{descriptor_allocator.Commit()};
            const vk::Device& dev{device.GetLogical()};
            dev.UpdateDescriptorSet(descriptor_set, *descriptor_update_template, descriptor_data);
            cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline_layout, 0,
                                      descriptor_set, nullptr);
            geometry_descriptor_set = descriptor_set;
        }
    });
    return true;
}

vk::Pipeline GraphicsPipeline::MakePipeline(VkRenderPass render_pass, bool capture) {
    const bool replay{EmitsGeometry() && !capture};
    FixedPipelineState::DynamicState dynamic{};
    if (!key.state.extended_dynamic_state) {
        dynamic = key.state.dynamic_state;
    } else {
        dynamic.raw1 = key.state.dynamic_state.raw1;
    }
    static_vector<VkVertexInputBindingDescription, 32> vertex_bindings;
    static_vector<VkVertexInputBindingDivisorDescriptionEXT, 32> vertex_binding_divisors;
    static_vector<VkVertexInputAttributeDescription, 32> vertex_attributes;
    if (!key.state.dynamic_vertex_input && !replay) {
        const size_t num_vertex_arrays = (std::min)(
            Maxwell::NumVertexArrays, static_cast<size_t>(device.GetMaxVertexInputBindings()));
        for (size_t index = 0; index < num_vertex_arrays; ++index) {
            const bool instanced = key.state.binding_divisors[index] != 0;
            const auto rate =
                instanced ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
            vertex_bindings.push_back({
                .binding = static_cast<u32>(index),
                .stride = device.HostVertexStride(key.state.vertex_strides[index],
                                                  key.state.VertexStreamExtent(index)),
                .inputRate = rate,
            });
            if (instanced) {
                vertex_binding_divisors.push_back({
                    .binding = static_cast<u32>(index),
                    .divisor = key.state.binding_divisors[index],
                });
            }
        }
        for (size_t index = 0; index < key.state.attributes.size(); ++index) {
            const auto& attribute = key.state.attributes[index];
            if (!attribute.enabled || !stage_infos[0].loads.Generic(index)) {
                continue;
            }
            vertex_attributes.push_back({
                .location = static_cast<u32>(index),
                .binding = attribute.buffer,
                .format = MaxwellToVK::VertexFormat(device, attribute.Type(), attribute.Size()),
                .offset = attribute.offset,
            });
        }
    }
    ASSERT(vertex_attributes.size() <= device.GetMaxVertexInputAttributes());

    VkPipelineVertexInputStateCreateInfo vertex_input_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .vertexBindingDescriptionCount = static_cast<u32>(vertex_bindings.size()),
        .pVertexBindingDescriptions = vertex_bindings.data(),
        .vertexAttributeDescriptionCount = static_cast<u32>(vertex_attributes.size()),
        .pVertexAttributeDescriptions = vertex_attributes.data(),
    };
    const VkPipelineVertexInputDivisorStateCreateInfoEXT input_divisor_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .vertexBindingDivisorCount = static_cast<u32>(vertex_binding_divisors.size()),
        .pVertexBindingDivisors = vertex_binding_divisors.data(),
    };
    if (!vertex_binding_divisors.empty()) {
        vertex_input_ci.pNext = &input_divisor_ci;
    }
    const bool has_tess_stages = spv_modules[1] || spv_modules[2];
    auto input_assembly_topology = replay ? geometry.output_topology
                                          : MaxwellToVK::PrimitiveTopology(device, key.state.topology);
    if (input_assembly_topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST) {
        if (!has_tess_stages) {
            LOG_WARNING(Render_Vulkan, "Patch topology used without tessellation, using points");
            input_assembly_topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        }
    } else {
        if (has_tess_stages) {
            // The Vulkan spec requires patch list IA topology be used with tessellation
            // shader stages. Forcing it fixes a crash on some drivers
            LOG_WARNING(Render_Vulkan,
                        "Patch topology not used with tessellation, using patch list");
            input_assembly_topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
        }
    }
    const VkPipelineInputAssemblyStateCreateInfo input_assembly_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .topology = input_assembly_topology,
        .primitiveRestartEnable =
        // MoltenVK/Metal always has primitive restart enabled and cannot disable it
        device.IsMoltenVK() || replay ? VK_TRUE :
        (dynamic.primitive_restart_enable != 0 &&
                ((input_assembly_topology != VK_PRIMITIVE_TOPOLOGY_PATCH_LIST &&
                  device.IsTopologyListPrimitiveRestartSupported()) ||
                 SupportsPrimitiveRestart(input_assembly_topology) ||
                 (input_assembly_topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST &&
                  device.IsPatchListPrimitiveRestartSupported()))
            ? VK_TRUE
            : VK_FALSE),
    };
    const VkPipelineTessellationStateCreateInfo tessellation_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .patchControlPoints = key.state.patch_control_points_minus_one.Value() + 1,
    };
    std::array<VkViewportSwizzleNV, Maxwell::NumViewports> swizzles;
    std::ranges::transform(key.state.viewport_swizzles, swizzles.begin(), UnpackViewportSwizzle);
    VkPipelineViewportSwizzleStateCreateInfoNV swizzle_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_SWIZZLE_STATE_CREATE_INFO_NV,
        .pNext = nullptr,
        .flags = 0,
        .viewportCount = Maxwell::NumViewports,
        .pViewportSwizzles = swizzles.data(),
    };
    VkPipelineViewportDepthClipControlCreateInfoEXT ndc_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT,
        .pNext = nullptr,
        .negativeOneToOne = key.state.ndc_minus_one_to_one.Value() != 0 ? VK_TRUE : VK_FALSE,
    };
    const u32 num_viewports = std::min<u32>(device.GetMaxViewports(), Maxwell::NumViewports);
    VkPipelineViewportStateCreateInfo viewport_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .viewportCount = num_viewports,
        .pViewports = nullptr,
        .scissorCount = num_viewports,
        .pScissors = nullptr,
    };
    if (device.IsNvViewportSwizzleSupported()) {
        swizzle_ci.pNext = std::exchange(viewport_ci.pNext, &swizzle_ci);
    }
    if (device.IsExtDepthClipControlSupported()) {
        ndc_info.pNext = std::exchange(viewport_ci.pNext, &ndc_info);
    }
    VkPipelineRasterizationStateCreateInfo rasterization_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .depthClampEnable =
        static_cast<VkBool32>(dynamic.depth_clamp_disabled == 0 ? VK_TRUE : VK_FALSE),
#if defined(__APPLE__) && TARGET_OS_SIMULATOR
        .rasterizerDiscardEnable = VK_FALSE,
#else
        .rasterizerDiscardEnable =
            static_cast<VkBool32>(dynamic.rasterize_enable == 0 || capture ? VK_TRUE : VK_FALSE),
#endif
        .polygonMode =
        MaxwellToVK::PolygonMode(FixedPipelineState::UnpackPolygonMode(key.state.polygon_mode)),
        .cullMode = static_cast<VkCullModeFlags>(
            dynamic.cull_enable ? MaxwellToVK::CullFace(dynamic.CullFace()) : VK_CULL_MODE_NONE),
        .frontFace = MaxwellToVK::FrontFace(dynamic.FrontFace()),
        .depthBiasEnable = (dynamic.depth_bias_enable != 0 ? VK_TRUE : VK_FALSE),
        .depthBiasConstantFactor = 0.0f,
        .depthBiasClamp = 0.0f,
        .depthBiasSlopeFactor = 0.0f,
        .lineWidth = 1.0f,
        // TODO(alekpop): Transfer from regs
    };
    const bool smooth_lines_supported =
        device.IsExtLineRasterizationSupported() && device.SupportsSmoothLines();
    const bool stippled_lines_supported =
        device.IsExtLineRasterizationSupported() && device.SupportsStippledRectangularLines();
    VkPipelineRasterizationLineStateCreateInfoEXT line_state{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .lineRasterizationMode = key.state.smooth_lines != 0 && smooth_lines_supported
                                     ? VK_LINE_RASTERIZATION_MODE_RECTANGULAR_SMOOTH_EXT
                                     : VK_LINE_RASTERIZATION_MODE_RECTANGULAR_EXT,
        .stippledLineEnable =
            (dynamic.line_stipple_enable && stippled_lines_supported) ? VK_TRUE : VK_FALSE,
        .lineStippleFactor = key.state.line_stipple_factor,
        .lineStipplePattern = static_cast<uint16_t>(key.state.line_stipple_pattern),
    };
    VkPipelineRasterizationConservativeStateCreateInfoEXT conservative_raster{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
        .conservativeRasterizationMode = key.state.conservative_raster_enable != 0
                                             ? VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT
                                             : VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT,
        .extraPrimitiveOverestimationSize = 0.0f,
    };
    const bool supports_provoking_first_mode = device.SupportsProvokingVertexFirstMode();
    const bool supports_provoking_last_mode = device.SupportsProvokingVertexLastMode();
    const bool requested_provoking_last_mode = key.state.provoking_vertex_last != 0;
    const VkProvokingVertexModeEXT provoking_vertex_mode =
        requested_provoking_last_mode
            ? (supports_provoking_last_mode ? VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT
                                            : VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT)
            : (supports_provoking_first_mode ? VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT
                                             : VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT provoking_vertex{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .provokingVertexMode = provoking_vertex_mode,
    };

    if (IsLine(input_assembly_topology) && device.IsExtLineRasterizationSupported()) {
        line_state.pNext = std::exchange(rasterization_ci.pNext, &line_state);
    }
    if (device.IsExtConservativeRasterizationSupported()) {
        conservative_raster.pNext = std::exchange(rasterization_ci.pNext, &conservative_raster);
    }
    if (device.IsExtProvokingVertexSupported()) {
        provoking_vertex.pNext = std::exchange(rasterization_ci.pNext, &provoking_vertex);
    }
    VkPipelineRasterizationDepthClipStateCreateInfoEXT depth_clip{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
        .depthClipEnable =
            static_cast<VkBool32>(dynamic.depth_clip_disabled == 0 ? VK_TRUE : VK_FALSE),
    };
    if (device.IsExtDepthClipEnableSupported()) {
        depth_clip.pNext = std::exchange(rasterization_ci.pNext, &depth_clip);
    }

    const bool supports_alpha_output = fragment_has_color0_output;
    const bool alpha_to_one_supported = device.SupportsAlphaToOne();
    const VkPipelineMultisampleStateCreateInfo multisample_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .rasterizationSamples = MaxwellToVK::MsaaMode(key.state.msaa_mode),
        .sampleShadingEnable = Settings::values.sample_shading.GetValue() > 0 ? VK_TRUE : VK_FALSE,
        .minSampleShading = f32(Settings::values.sample_shading.GetValue()) / 100.0f,
        .pSampleMask = nullptr,
        .alphaToCoverageEnable =
            supports_alpha_output && key.state.alpha_to_coverage_enabled != 0 ? VK_TRUE : VK_FALSE,
        .alphaToOneEnable = supports_alpha_output && alpha_to_one_supported &&
                           key.state.alpha_to_one_enabled != 0 ? VK_TRUE : VK_FALSE,
    };
    const VkPipelineDepthStencilStateCreateInfo depth_stencil_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .depthTestEnable = dynamic.depth_test_enable,
        .depthWriteEnable = !capture && dynamic.depth_write_enable,
        .depthCompareOp = dynamic.depth_test_enable
                              ? MaxwellToVK::ComparisonOp(dynamic.DepthTestFunc())
                              : VK_COMPARE_OP_ALWAYS,
        .depthBoundsTestEnable = dynamic.depth_bounds_enable && device.IsDepthBoundsSupported(),
        .stencilTestEnable = !capture && dynamic.stencil_enable,
        .front = GetStencilFaceState(dynamic.front),
        .back = GetStencilFaceState(dynamic.back),
        .minDepthBounds = f32(key.state.depth_bounds_min),
        .maxDepthBounds = f32(key.state.depth_bounds_max),
    };
    if (dynamic.depth_bounds_enable && !device.IsDepthBoundsSupported()) {
        LOG_WARNING(Render_Vulkan, "Depth bounds is enabled but not supported");
    }
    static_vector<VkPipelineColorBlendAttachmentState, Maxwell::NumRenderTargets> cb_attachments;
    const size_t num_attachments{NumAttachments(key.state)};
    for (size_t index = 0; index < num_attachments; ++index) {
        static constexpr std::array mask_table{
            VK_COLOR_COMPONENT_R_BIT,
            VK_COLOR_COMPONENT_G_BIT,
            VK_COLOR_COMPONENT_B_BIT,
            VK_COLOR_COMPONENT_A_BIT,
        };
        const auto& blend{key.state.attachments[index]};
        const std::array mask{blend.Mask()};
        VkColorComponentFlags write_mask{};
        for (size_t i = 0; i < mask_table.size(); ++i) {
            write_mask |= mask[i] ? mask_table[i] : 0;
        }
        cb_attachments.push_back({
            .blendEnable = blend.enable != 0,
            .srcColorBlendFactor = MaxwellToVK::BlendFactor(blend.SourceRGBFactor()),
            .dstColorBlendFactor = MaxwellToVK::BlendFactor(blend.DestRGBFactor()),
            .colorBlendOp = MaxwellToVK::BlendEquation(blend.EquationRGB()),
            .srcAlphaBlendFactor = MaxwellToVK::BlendFactor(blend.SourceAlphaFactor()),
            .dstAlphaBlendFactor = MaxwellToVK::BlendFactor(blend.DestAlphaFactor()),
            .alphaBlendOp = MaxwellToVK::BlendEquation(blend.EquationAlpha()),
            .colorWriteMask = capture ? 0U : write_mask,
        });
    }
    const VkPipelineColorBlendStateCreateInfo color_blend_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .logicOpEnable = dynamic.logic_op_enable != 0,
        .logicOp = static_cast<VkLogicOp>(dynamic.logic_op.Value()),
        .attachmentCount = static_cast<u32>(cb_attachments.size()),
        .pAttachments = cb_attachments.data(),
        .blendConstants = {}
    };
    static_vector<VkDynamicState, 34> dynamic_states{
        VK_DYNAMIC_STATE_VIEWPORT,           VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_DEPTH_BIAS,         VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_DEPTH_BOUNDS,       VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
        VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_LINE_WIDTH,
    };
    if (key.state.extended_dynamic_state) {
        static constexpr std::array extended{
            VK_DYNAMIC_STATE_CULL_MODE_EXT,
            VK_DYNAMIC_STATE_FRONT_FACE_EXT,
            VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE_EXT,
            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT,
            VK_DYNAMIC_STATE_DEPTH_COMPARE_OP_EXT,
            VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE_EXT,
            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE_EXT,
            VK_DYNAMIC_STATE_STENCIL_OP_EXT,
            VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended.begin(), extended.end());

        // VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE_EXT
        if (!key.state.dynamic_vertex_input) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE_EXT);
        }
    }

    // VK_DYNAMIC_STATE_VERTEX_INPUT_EXT
    if (key.state.dynamic_vertex_input) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_VERTEX_INPUT_EXT);
    }

    // EDS2 - Core (3 states)
    if (key.state.extended_dynamic_state_2) {
        static constexpr std::array extended2{
            VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE_EXT,
            VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE_EXT,
            VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE_EXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended2.begin(), extended2.end());
    }

    // EDS2 - LogicOp (granular)
    if (key.state.extended_dynamic_state_2_logic_op) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_LOGIC_OP_EXT);
    }

    // EDS3 - Blending (composite: 3 states)
    if (key.state.extended_dynamic_state_3_blend) {
        static constexpr std::array extended3{
            VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT,
            VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT,
            VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended3.begin(), extended3.end());
    }

    // VK_EXT_color_write_enable fallback for fully on/off render targets when EDS3 blending is not available.
    if (!key.state.extended_dynamic_state_3_blend && key.state.color_write_enable_dynamic) {
        dynamic_states.push_back(VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT);
    }

    // EDS3 - Enables (composite: per-feature)
    if (key.state.extended_dynamic_state_3_enables) {
        if (device.SupportsDynamicState3DepthClampEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3LogicOpEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3LineRasterizationMode()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_LINE_RASTERIZATION_MODE_EXT);
        }
        if (device.SupportsDynamicState3ConservativeRasterizationMode()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_CONSERVATIVE_RASTERIZATION_MODE_EXT);
        }
        if (device.SupportsDynamicState3LineStippleEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_LINE_STIPPLE_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3AlphaToCoverageEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT);
        }
        if (device.SupportsDynamicState3AlphaToOneEnable()) {
            dynamic_states.push_back(VK_DYNAMIC_STATE_ALPHA_TO_ONE_ENABLE_EXT);
        }
    }

    const VkPipelineDynamicStateCreateInfo dynamic_state_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };
    [[maybe_unused]] const VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT subgroup_size_ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .requiredSubgroupSize = GuestWarpSize,
    };
    static_vector<VkPipelineShaderStageCreateInfo, 5> shader_stages;
    for (size_t stage = 0; stage < Maxwell::MaxShaderStage; ++stage) {
        if (!spv_modules[stage] || (capture && stage != 0)) {
            continue;
        }
        const VkShaderModule module{replay && stage == 0 ? *geometry.replay_vertex
                                                         : *spv_modules[stage]};
        [[maybe_unused]] auto& stage_ci =
            shader_stages.emplace_back(VkPipelineShaderStageCreateInfo{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = MaxwellToVK::ShaderStage(Shader::StageFromIndex(stage)),
                .module = module,
                .pName = "main",
                .pSpecializationInfo = nullptr,
            });
    }
    VkPipelineCreateFlags flags{};
    if (device.IsKhrPipelineExecutablePropertiesEnabled() && Settings::values.renderer_debug.GetValue()) {
        flags |= VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR;
    }
    if (uses_descriptor_buffer) {
        flags |= VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
    }

    vk::Pipeline built = device.GetLogical().CreateGraphicsPipeline({
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = nullptr,
        .flags = flags,
        .stageCount = static_cast<u32>(shader_stages.size()),
        .pStages = shader_stages.data(),
        .pVertexInputState = &vertex_input_ci,
        .pInputAssemblyState = &input_assembly_ci,
        .pTessellationState = &tessellation_ci,
        .pViewportState = &viewport_ci,
        .pRasterizationState = &rasterization_ci,
        .pMultisampleState = &multisample_ci,
        .pDepthStencilState = &depth_stencil_ci,
        .pColorBlendState = &color_blend_ci,
        .pDynamicState = &dynamic_state_ci,
        .layout = *pipeline_layout,
        .renderPass = render_pass,
        .subpass = 0,
        .basePipelineHandle = nullptr,
        .basePipelineIndex = 0,
    }, *pipeline_cache);

    // Log graphics pipeline creation
    if (GPU::Logging::IsActive()) {
        const std::string pipeline_info = std::format(
            "GraphicsPipeline created: stages={}, attachments={}",
            shader_stages.size(),
            color_blend_ci.attachmentCount
        );
        GPU::Logging::GPULogger::GetInstance().LogPipelineStateChange(pipeline_info);
    }
    return built;
}

std::optional<std::pair<u32, u32>> GraphicsPipeline::IndexRange(u32 index_size) {
    const auto& draw_state{maxwell3d->draw_manager.draw_state};
    const auto& index_buffer{draw_state.index_buffer};
    const u32 count{index_buffer.count};
    const size_t bytes{size_t{count} * index_size};
    const u8* data{};
    if (!draw_state.inline_index_draw_indexes.empty()) {
        const size_t begin{size_t{index_buffer.first} * index_size};
        if (begin + bytes > draw_state.inline_index_draw_indexes.size()) {
            return std::nullopt;
        }
        data = draw_state.inline_index_draw_indexes.data() + begin;
    } else {
        const GPUVAddr address{index_buffer.IndexStart()};
        const std::optional<DAddr> device_addr{gpu_memory->GpuToCpuAddress(address)};
        if (!device_addr) {
            return std::nullopt;
        }
        if (buffer_cache.IsRegionGpuModified(*device_addr, bytes)) {
            const u32 highest{index_size == 4 ? (1U << 20) - 1 : (1U << (index_size * 8)) - 1};
            return std::make_pair(0U, highest);
        }
        data = gpu_memory->GetSpan(address, bytes);
        if (!data) {
            geometry_index_bytes.resize(bytes);
            gpu_memory->ReadBlockUnsafe(address, geometry_index_bytes.data(), bytes);
            data = geometry_index_bytes.data();
        }
    }
    const auto& restart{maxwell3d->regs.primitive_restart};
    const bool has_restart{restart.enabled != 0};
    u32 lowest{~0U};
    u32 highest{0};
    for (u32 position = 0; position < count; ++position) {
        u32 index{};
        switch (index_size) {
        case 1:
            index = data[position];
            break;
        case 2: {
            u16 value;
            std::memcpy(&value, data + size_t{position} * 2, sizeof(value));
            index = value;
            break;
        }
        default:
            std::memcpy(&index, data + size_t{position} * 4, sizeof(index));
            break;
        }
        if (has_restart && index == restart.index) {
            continue;
        }
        lowest = (std::min)(lowest, index);
        highest = (std::max)(highest, index);
    }
    if (lowest > highest) {
        return std::nullopt;
    }
    return std::make_pair(lowest, highest);
}

bool GraphicsPipeline::PrepareGeometryDraw(bool is_indexed) {
    using Shader::PrimitiveAssembly;
    const auto& draw_state{maxwell3d->draw_manager.draw_state};
    GeometryDraw& draw{geometry_draw};
    draw.is_indexed = is_indexed;
    draw.instances = geometry_instances;
    if (draw.instances == 0) {
        if (!reported_indirect) {
            LOG_WARNING(Render_Vulkan, "NWGPU indirect geometry counts unavailable for {:016X}",
                        key.Hash());
            reported_indirect = true;
        }
        if (EmitsGeometry()) {
            return false;
        }
        draw.layout = {};
        draw.records = geometry_scratch->Allocate(16);
        draw.indices = draw.records;
        return true;
    }
    draw.num_vertices = is_indexed ? draw_state.index_buffer.count : draw_state.vertex_buffer.count;
    draw.first = is_indexed ? draw_state.index_buffer.first : draw_state.vertex_buffer.first;
    draw.base_vertex = is_indexed ? draw_state.base_index : draw_state.vertex_buffer.first;
    draw.base_instance = draw_state.base_instance;

    const u32 count{draw.num_vertices};
    const u32 per_primitive{geometry.input_vertices};
    const auto limits = device.GetMaxComputeWorkGroupCount();
    const u64 max_range = (std::min<u64>)(device.GetMaxStorageBufferRange(), 0xffffff00ULL);
    if (!per_primitive || !count || !geometry.invocations ||
        draw.instances > limits[1] || !geometry.record_words ||
        (EmitsGeometry() && (!geometry.output_vertices || !geometry.emitted_record_words))) {
        return false;
    }
    u32 primitives{};
    switch (geometry.assembly) {
    case PrimitiveAssembly::List:
        primitives = count / per_primitive;
        break;
    case PrimitiveAssembly::Strip:
        primitives = count >= per_primitive ? count - per_primitive + 1 : 0;
        break;
    case PrimitiveAssembly::Fan:
        primitives = count >= 3 ? count - 2 : 0;
        break;
    case PrimitiveAssembly::Loop:
        primitives = count >= 2 ? count : 0;
        break;
    }
    const u64 threads = u64{primitives} * geometry.invocations;
    if (!threads || threads > (std::min<u64>)(0xffffffffULL, u64{limits[0]} *
                                Shader::Backend::SPIRV::GEOMETRY_WORKGROUP_SIZE)) {
        return false;
    }
    u32 vertex_base{draw.base_vertex};
    u32 capacity{count};
    u32 index_size{};
    if (is_indexed) {
        index_size = static_cast<u32>(draw_state.index_buffer.FormatSizeInBytes());
        if (!index_size || u64{count} * index_size > max_range) {
            return false;
        }
        const std::optional<std::pair<u32, u32>> range{IndexRange(index_size)};
        if (range) {
            vertex_base += range->first;
            capacity = range->second - range->first + 1;
        } else {
            primitives = 0;
            capacity = 0;
        }
    }
    if (!capacity || !primitives ||
        u64{capacity} * draw.instances > max_range / sizeof(u32) / geometry.record_words) {
        return false;
    }
    if (EmitsGeometry() && threads * draw.instances >
            max_range / sizeof(u32) / geometry.emitted_record_words / geometry.output_vertices) {
        return false;
    }
    const auto& restart{maxwell3d->regs.primitive_restart};
    draw.layout = Shader::Backend::SPIRV::GeometryLayout{
        .vertex_base = vertex_base,
#if defined(__APPLE__) && TARGET_OS_SIMULATOR
        .instance_base = device.PushBaseInstance() ? 0u : draw.base_instance,
#else
        .instance_base = draw.base_instance,
#endif
        .capacity = capacity,
        .primitive_count = primitives,
        .first_index = draw.first,
        .base_vertex = draw.base_vertex,
        .restart_index = restart.enabled != 0 ? restart.index : ~0U,
        .index_size = index_size,
    };
    const u32 instances{draw.instances};
    draw.records = geometry_scratch->Allocate(VkDeviceSize{capacity} * instances *
                                              geometry.record_words * sizeof(u32));
    draw.indices = draw.records;
    if (is_indexed && primitives != 0) {
        const auto [buffer, offset, size] = buffer_cache.GetIndexBufferRange();
        if (buffer) {
            const u32 alignment{(std::max)(4U, static_cast<u32>(device.GetStorageBufferAlignment()))};
            const u32 aligned{offset / alignment * alignment};
            const u32 skip{offset - aligned};
            const u64 range_size = Common::AlignUp(u64{size} + skip, 4);
            if (skip % index_size != 0 || range_size > max_range ||
                range_size + aligned > buffer->SizeBytes() ||
                (u64{draw.first} + count) * index_size > size) {
                return false;
            }
            draw.layout.first_index += skip / index_size;
            draw.first -= buffer_cache.GeometryIndexRebase();
#if defined(__APPLE__) && TARGET_OS_SIMULATOR
            if (buffer_cache.GeometryBaseRebased()) {
                draw.base_vertex = 0;
            }
#endif

            draw.indices = GeometryScratch::Range{
                .buffer = buffer->Handle(),
                .offset = aligned,
                .size = range_size,
            };
        } else {
            return false;
        }
    }
    if (EmitsGeometry()) {
        const VkDeviceSize outputs{VkDeviceSize{instances} * (std::max)(primitives, 1U) *
                                   geometry.invocations * geometry.output_vertices};
        draw.out_vertices =
            geometry_scratch->Allocate(outputs * geometry.emitted_record_words * sizeof(u32));
        draw.out_indices = geometry_scratch->Allocate(outputs * 2 * sizeof(u32));
    }
    return true;
}

void GraphicsPipeline::RecordGeometryCompute() {
    const GeometryDraw& draw{geometry_draw};
    scheduler.RequestOutsideRenderPassOperationContext();
    const u32 threads{draw.layout.primitive_count * geometry.invocations};
    const u32 groups{Common::DivCeil(threads, Shader::Backend::SPIRV::GEOMETRY_WORKGROUP_SIZE)};
    std::array<u8, Shader::Backend::SPIRV::GEOMETRY_PUSH_CONSTANT_SIZE> constants{};
    std::memcpy(constants.data() + RESCALING_LAYOUT_WORDS_OFFSET, draw.rescaling.data(),
                sizeof(draw.rescaling));
    const std::array<u32, 4> scale_params{RescalingScaleParams()};
    std::memcpy(constants.data() + RESCALING_LAYOUT_SCALE_PARAMS_OFFSET, scale_params.data(),
                sizeof(scale_params));
    std::memcpy(constants.data() + Shader::Backend::SPIRV::BASE_INSTANCE_OFFSET, &draw.base_instance,
                sizeof(draw.base_instance));
    std::memcpy(constants.data() + Shader::Backend::SPIRV::GEOMETRY_LAYOUT_OFFSET, &draw.layout,
                sizeof(draw.layout));
    scheduler.Record([this, constants, groups, instances = draw.instances](vk::CommandBuffer cmdbuf) {
        if (!geometry_pipeline || geometry_descriptor_set == VK_NULL_HANDLE) {
            return;
        }
        static constexpr VkMemoryBarrier BEFORE{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        };
        static constexpr VkMemoryBarrier AFTER{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        };
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, BEFORE);
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_COMPUTE, *geometry_pipeline);
        cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_COMPUTE, *geometry_layout, 0,
                                  geometry_descriptor_set, nullptr);
        cmdbuf.PushConstants(*geometry_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                             static_cast<u32>(constants.size()), constants.data());
        cmdbuf.Dispatch(groups, instances, 1);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, 0, AFTER);
    });
}

void GraphicsPipeline::RecordGeometryStage(QueryCache& queries) {
    const GeometryDraw& draw{geometry_draw};
    const bool runs{draw.layout.primitive_count != 0 && draw.instances != 0};
    if (runs && !reported_geometry_draw) {
        LOG_INFO(Render_Vulkan, "NWGPU geometry recorded pipeline={:016X} mode={} primitives={} instances={} indexed={}",
                 key.Hash(), EmitsGeometry() ? "emit" : "writes", draw.layout.primitive_count,
                 draw.instances, draw.is_indexed);
        reported_geometry_draw = true;
    }
    if (!EmitsGeometry()) {
        if (runs) {
            RecordGeometryCompute();
        }
        return;
    }
    if (!runs) {
        return;
    }
    const bool dynamic_topology{key.state.extended_dynamic_state != 0};
    const bool dynamic_discard{key.state.extended_dynamic_state_2 != 0};
    scheduler.Record([this, draw, dynamic_discard](vk::CommandBuffer cmdbuf) {
        if (!capture_pipeline) {
            return;
        }
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, *capture_pipeline);
        if (dynamic_discard) {
            cmdbuf.SetRasterizerDiscardEnableEXT(true);
        }
        if (draw.is_indexed) {
            cmdbuf.DrawIndexed(draw.num_vertices, draw.instances, draw.first, draw.base_vertex,
                               draw.layout.instance_base);
        } else {
            cmdbuf.Draw(draw.num_vertices, draw.instances, draw.first, draw.layout.instance_base);
        }
    });
    RecordGeometryCompute();
    scheduler.RequestRenderpass(texture_cache.GetFramebuffer(), DepthWrites(maxwell3d->regs));
    const auto& regs{maxwell3d->regs};
    queries.NotifySegment(true);
    queries.CounterEnable(VideoCommon::QueryType::ZPassPixelCount64, regs.zpass_pixel_count_enable);
    const u32 index_count{draw.instances * draw.layout.primitive_count * geometry.invocations *
                          geometry.output_vertices * 2};
    const VkPrimitiveTopology guest_topology{
        MaxwellToVK::PrimitiveTopology(device, maxwell3d->draw_manager.draw_state.topology)};
    const bool guest_restart{device.IsMoltenVK() ||
                             (regs.primitive_restart.enabled != 0 &&
                              SupportsPrimitiveRestart(guest_topology))};
    scheduler.Record([this, out_indices = draw.out_indices, index_count, dynamic_topology,
                      dynamic_discard, guest_topology, guest_restart,
                      discard = regs.rasterize_enable == 0](vk::CommandBuffer cmdbuf) {
        if (!pipeline) {
            return;
        }
        cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline);
        if (dynamic_topology) {
            cmdbuf.SetPrimitiveTopologyEXT(geometry.output_topology);
        }
        if (dynamic_discard) {
            cmdbuf.SetRasterizerDiscardEnableEXT(discard);
            cmdbuf.SetPrimitiveRestartEnableEXT(true);
        }
        cmdbuf.BindIndexBuffer(out_indices.buffer, out_indices.offset, VK_INDEX_TYPE_UINT32);
        cmdbuf.DrawIndexed(index_count, 1, 0, 0, 0);
        if (dynamic_topology) {
            cmdbuf.SetPrimitiveTopologyEXT(guest_topology);
        }
        if (dynamic_discard) {
            cmdbuf.SetPrimitiveRestartEnableEXT(guest_restart);
        }
    });
}

void GraphicsPipeline::Validate() {
    size_t num_images{};
    for (const auto& info : stage_infos) {
        num_images += Shader::NumDescriptors(info.texture_buffer_descriptors);
        num_images += Shader::NumDescriptors(info.image_buffer_descriptors);
        num_images += Shader::NumDescriptors(info.texture_descriptors);
        num_images += Shader::NumDescriptors(info.image_descriptors);
    }
    ASSERT(num_images == num_image_elements);
}

} // namespace Vulkan
