// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "video_core/renderer_vulkan/shader_translation.h"

#include <algorithm>
#include <bit>
#include <format>
#include <optional>
#include <string>
#include <type_traits>

#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/environment.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "shader_recompiler/frontend/maxwell/translate_program.h"
#include "shader_recompiler/host_translate_info.h"
#include "shader_recompiler/ir_opt/passes.h"
#include "shader_recompiler/profile.h"
#include "shader_recompiler/program_header.h"
#include "shader_recompiler/runtime_info.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/renderer_vulkan/fixed_pipeline_state.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/surface.h"
#include "video_core/transform_feedback.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {
namespace {
using Shader::Backend::SPIRV::EmitSPIRV;
using Shader::Maxwell::ConvertLegacyToGeneric;
using Shader::Maxwell::GenerateGeometryPassthrough;
using Shader::Maxwell::MergeDualVertexPrograms;
using Shader::Maxwell::TranslateProgram;

Shader::OutputTopology MaxwellToOutputTopology(Maxwell::PrimitiveTopology topology) {
    switch (topology) {
    case Maxwell::PrimitiveTopology::Points:
        return Shader::OutputTopology::PointList;
    case Maxwell::PrimitiveTopology::LineStrip:
        return Shader::OutputTopology::LineStrip;
    default:
        return Shader::OutputTopology::TriangleStrip;
    }
}

Shader::CompareFunction MaxwellToCompareFunction(Maxwell::ComparisonOp comparison) {
    switch (comparison) {
    case Maxwell::ComparisonOp::Never_D3D:
    case Maxwell::ComparisonOp::Never_GL:
        return Shader::CompareFunction::Never;
    case Maxwell::ComparisonOp::Less_D3D:
    case Maxwell::ComparisonOp::Less_GL:
        return Shader::CompareFunction::Less;
    case Maxwell::ComparisonOp::Equal_D3D:
    case Maxwell::ComparisonOp::Equal_GL:
        return Shader::CompareFunction::Equal;
    case Maxwell::ComparisonOp::LessEqual_D3D:
    case Maxwell::ComparisonOp::LessEqual_GL:
        return Shader::CompareFunction::LessThanEqual;
    case Maxwell::ComparisonOp::Greater_D3D:
    case Maxwell::ComparisonOp::Greater_GL:
        return Shader::CompareFunction::Greater;
    case Maxwell::ComparisonOp::NotEqual_D3D:
    case Maxwell::ComparisonOp::NotEqual_GL:
        return Shader::CompareFunction::NotEqual;
    case Maxwell::ComparisonOp::GreaterEqual_D3D:
    case Maxwell::ComparisonOp::GreaterEqual_GL:
        return Shader::CompareFunction::GreaterThanEqual;
    case Maxwell::ComparisonOp::Always_D3D:
    case Maxwell::ComparisonOp::Always_GL:
        return Shader::CompareFunction::Always;
    }
    UNIMPLEMENTED_MSG("Unimplemented comparison op={}", comparison);
    return {};
}

Shader::AttributeType CastAttributeType(const FixedPipelineState::VertexAttribute& attr) {
    if (attr.enabled == 0) {
        return Shader::AttributeType::Disabled;
    }
    switch (attr.Type()) {
    case Maxwell::VertexAttribute::Type::UnusedEnumDoNotUseBecauseItWillGoAway:
        ASSERT_MSG(false, "Invalid vertex attribute type!");
        return Shader::AttributeType::Disabled;
    case Maxwell::VertexAttribute::Type::SNorm:
    case Maxwell::VertexAttribute::Type::UNorm:
    case Maxwell::VertexAttribute::Type::Float:
        return Shader::AttributeType::Float;
    case Maxwell::VertexAttribute::Type::SInt:
        return Shader::AttributeType::SignedInt;
    case Maxwell::VertexAttribute::Type::UInt:
        return Shader::AttributeType::UnsignedInt;
    case Maxwell::VertexAttribute::Type::UScaled:
        return Shader::AttributeType::UnsignedScaled;
    case Maxwell::VertexAttribute::Type::SScaled:
        return Shader::AttributeType::SignedScaled;
    }
    return Shader::AttributeType::Float;
}

Shader::AttributeType AttributeType(const FixedPipelineState& state, size_t index) {
    switch (state.DynamicAttributeType(index)) {
    case 0:
        return Shader::AttributeType::Disabled;
    case 1:
        return Shader::AttributeType::Float;
    case 2:
        return Shader::AttributeType::SignedInt;
    case 3:
        return Shader::AttributeType::UnsignedInt;
    }
    return Shader::AttributeType::Disabled;
}

Shader::RuntimeInfo MakeRuntimeInfo(std::span<const Shader::IR::Program> programs,
                                    const GraphicsPipelineCacheKey& key,
                                    const Shader::IR::Program& program,
                                    const Shader::IR::Program* previous_program,
                                    const Vulkan::Device& device) {
    Shader::RuntimeInfo info;
    if (previous_program) {
        info.previous_stage_stores = previous_program->info.stores;
        info.previous_stage_legacy_stores_mapping = previous_program->info.legacy_stores_mapping;
        if (previous_program->is_geometry_passthrough) {
            info.previous_stage_stores.mask |= previous_program->info.passthrough.mask;
        }
    } else {
        info.previous_stage_stores.mask.set();
    }
    const Shader::Stage stage{program.stage};
    const bool has_geometry{key.unique_hashes[4] != 0 && !programs[4].is_geometry_passthrough};
    const bool gl_ndc{key.state.ndc_minus_one_to_one != 0};
    const float point_size{std::bit_cast<float>(key.state.point_size)};
    switch (stage) {
    case Shader::Stage::VertexB:
        if (!has_geometry) {
            if (key.state.topology == Maxwell::PrimitiveTopology::Points) {
                info.fixed_state_point_size = point_size;
            }
            if (key.state.xfb_enabled) {
                if (device.IsExtTransformFeedbackSupported()) {
                    auto [varyings, count] =
                        VideoCommon::MakeTransformFeedbackVaryings(key.state.xfb_state);
                    info.xfb_varyings = varyings;
                    info.xfb_count = count;
                } else {
                    LOG_WARNING(Render_Vulkan, "XFB requested in pipeline key but device lacks VK_EXT_transform_feedback; ignoring XFB decorations");
                }
            }
            info.convert_depth_mode = gl_ndc;
        }
        if (key.state.dynamic_vertex_input) {
            for (size_t index = 0; index < Maxwell::NumVertexAttributes; ++index) {
                info.generic_input_types[index] = AttributeType(key.state, index);
            }
        } else {
            std::ranges::transform(key.state.attributes, info.generic_input_types.begin(),
                                   &CastAttributeType);
        }
        break;
    case Shader::Stage::TessellationEval:
        info.tess_clockwise = key.state.tessellation_clockwise != 0;
        info.tess_primitive = [&key] {
            const u32 raw{key.state.tessellation_primitive.Value()};
            switch (static_cast<Maxwell::Tessellation::DomainType>(raw)) {
            case Maxwell::Tessellation::DomainType::Isolines:
                return Shader::TessPrimitive::Isolines;
            case Maxwell::Tessellation::DomainType::Triangles:
                return Shader::TessPrimitive::Triangles;
            case Maxwell::Tessellation::DomainType::Quads:
                return Shader::TessPrimitive::Quads;
            }
            ASSERT(false);
            return Shader::TessPrimitive::Triangles;
        }();
        info.tess_spacing = [&] {
            const u32 raw{key.state.tessellation_spacing};
            switch (static_cast<Maxwell::Tessellation::Spacing>(raw)) {
            case Maxwell::Tessellation::Spacing::Integer:
                return Shader::TessSpacing::Equal;
            case Maxwell::Tessellation::Spacing::FractionalOdd:
                return Shader::TessSpacing::FractionalOdd;
            case Maxwell::Tessellation::Spacing::FractionalEven:
                return Shader::TessSpacing::FractionalEven;
            }
            ASSERT(false);
            return Shader::TessSpacing::Equal;
        }();
        break;
    case Shader::Stage::Geometry:
        if (program.output_topology == Shader::OutputTopology::PointList) {
            info.fixed_state_point_size = point_size;
        }
        if (key.state.xfb_enabled != 0) {
            if (device.IsExtTransformFeedbackSupported()) {
                auto [varyings, count] =
                    VideoCommon::MakeTransformFeedbackVaryings(key.state.xfb_state);
                info.xfb_varyings = varyings;
                info.xfb_count = count;
            } else {
                LOG_WARNING(Render_Vulkan, "XFB requested in pipeline key but device lacks VK_EXT_transform_feedback; ignoring XFB decorations");
            }
        }
        info.convert_depth_mode = gl_ndc;
        break;
    case Shader::Stage::Fragment: {
        info.alpha_test_func = MaxwellToCompareFunction(
            key.state.UnpackComparisonOp(key.state.alpha_test_func.Value()));
        info.alpha_test_reference = std::bit_cast<float>(key.state.alpha_test_ref);

        info.dual_source_blend = key.state.attachment0_dual_source_blend != 0;

        if (key.state.depth_enabled != 0 && !device.SupportsD24DepthBuffer()) {
            switch (static_cast<Tegra::DepthFormat>(key.state.depth_format.Value())) {
            case Tegra::DepthFormat::Z24_UNORM_S8_UINT:
            case Tegra::DepthFormat::X8Z24_UNORM:
            case Tegra::DepthFormat::S8Z24_UNORM:
            case Tegra::DepthFormat::V8Z24_UNORM:
                info.round_depth_to_24_bits = true;
                break;
            default:
                break;
            }
        }

        if (device.IsMoltenVK()) {
            for (size_t i = 0; i < 8; ++i) {
                const auto format = static_cast<Tegra::RenderTargetFormat>(key.state.color_formats[i]);
                if (format == Tegra::RenderTargetFormat::NONE) {
                    info.color_output_types[i] = Shader::AttributeType::Float;
                    continue;
                }
                const auto pixel_format = VideoCore::Surface::PixelFormatFromRenderTargetFormat(format);
                if (VideoCore::Surface::IsPixelFormatInteger(pixel_format)) {
                    if (VideoCore::Surface::IsPixelFormatSignedInteger(pixel_format)) {
                        info.color_output_types[i] = Shader::AttributeType::SignedInt;
                    } else {
                        info.color_output_types[i] = Shader::AttributeType::UnsignedInt;
                    }
                } else {
                    info.color_output_types[i] = Shader::AttributeType::Float;
                }
            }
        }
        break;
    }
    default:
        break;
    }
    switch (key.state.topology) {
    case Maxwell::PrimitiveTopology::Points:
        info.input_topology = Shader::InputTopology::Points;
        break;
    case Maxwell::PrimitiveTopology::Lines:
    case Maxwell::PrimitiveTopology::LineLoop:
    case Maxwell::PrimitiveTopology::LineStrip:
        info.input_topology = Shader::InputTopology::Lines;
        break;
    case Maxwell::PrimitiveTopology::Triangles:
    case Maxwell::PrimitiveTopology::TriangleStrip:
    case Maxwell::PrimitiveTopology::TriangleFan:
    case Maxwell::PrimitiveTopology::Quads:
    case Maxwell::PrimitiveTopology::QuadStrip:
    case Maxwell::PrimitiveTopology::Polygon:
    case Maxwell::PrimitiveTopology::Patches:
        info.input_topology = Shader::InputTopology::Triangles;
        break;
    case Maxwell::PrimitiveTopology::LinesAdjacency:
    case Maxwell::PrimitiveTopology::LineStripAdjacency:
        info.input_topology = Shader::InputTopology::LinesAdjacency;
        break;
    case Maxwell::PrimitiveTopology::TrianglesAdjacency:
    case Maxwell::PrimitiveTopology::TriangleStripAdjacency:
        info.input_topology = Shader::InputTopology::TrianglesAdjacency;
        break;
    }
    info.force_early_z = key.state.early_z != 0;
    info.y_negate = key.state.y_negate != 0;
    return info;
}

std::optional<Shader::PrimitiveAssembly> GeometryAssembly(Maxwell::PrimitiveTopology topology) {
    switch (topology) {
    case Maxwell::PrimitiveTopology::Points:
    case Maxwell::PrimitiveTopology::Lines:
    case Maxwell::PrimitiveTopology::Triangles:
    case Maxwell::PrimitiveTopology::LinesAdjacency:
    case Maxwell::PrimitiveTopology::TrianglesAdjacency:
        return Shader::PrimitiveAssembly::List;
    case Maxwell::PrimitiveTopology::LineStrip:
    case Maxwell::PrimitiveTopology::TriangleStrip:
    case Maxwell::PrimitiveTopology::LineStripAdjacency:
        return Shader::PrimitiveAssembly::Strip;
    case Maxwell::PrimitiveTopology::TriangleFan:
        return Shader::PrimitiveAssembly::Fan;
    case Maxwell::PrimitiveTopology::LineLoop:
        return Shader::PrimitiveAssembly::Loop;
    default:
        return std::nullopt;
    }
}

u32 GenericMask(const Shader::VaryingState& state) {
    u32 mask{};
    for (u32 index = 0; index < Shader::IR::NUM_GENERICS; ++index) {
        if (state.Generic(index)) {
            mask |= 1U << index;
        }
    }
    return mask;
}

std::string GeometryComputeRefusal(const Shader::IR::Program& vertex,
                                   const Shader::IR::Program& geometry,
                                   Maxwell::PrimitiveTopology topology, bool emits) {
    if (!GeometryAssembly(topology)) {
        return std::format("its input topology {} is not assembled", static_cast<u32>(topology));
    }
    if (vertex.info.uses_render_area) {
        return "the vertex shader reads the render area";
    }
    if (!emits) {
        return {};
    }
    if (geometry.output_topology == Shader::OutputTopology::PointList) {
        return "it emits points";
    }
    const auto& stores{geometry.info.stores};
    if (stores[Shader::IR::Attribute::Layer] || stores[Shader::IR::Attribute::ViewportIndex] ||
        stores.ClipDistances() || stores[Shader::IR::Attribute::PointSize]) {
        return "it writes the layer, the viewport, clip distances or the point size";
    }
    return {};
}

}

bool TranslateGraphics(const Device& device, const Shader::Profile& profile,
                       const Shader::HostTranslateInfo& host_info, ShaderPools& pools,
                       const GraphicsPipelineCacheKey& key,
                       std::span<Shader::Environment* const> envs, TranslatedGraphics& out) {
    const u64 hash{key.Hash()};
    size_t env_index{0};
    auto& programs{out.programs};
    const bool uses_vertex_a{key.unique_hashes[0] != 0};
    const bool uses_vertex_b{key.unique_hashes[1] != 0};

    // Layer passthrough generation for devices without VK_EXT_shader_viewport_index_layer
    Shader::IR::Program* layer_source_program{};

    for (size_t index = 0; index < Maxwell::MaxShaderProgram; ++index) {
        const bool is_emulated_stage = layer_source_program != nullptr &&
                                       index == static_cast<u32>(Maxwell::ShaderType::Geometry);
        if (key.unique_hashes[index] == 0 && is_emulated_stage) {
            auto topology = MaxwellToOutputTopology(key.state.topology);
            programs[index] = GenerateGeometryPassthrough(pools.inst, pools.block, host_info,
                                                          *layer_source_program, topology);
            continue;
        }
        if (key.unique_hashes[index] == 0) {
            continue;
        }
        Shader::Environment& env{*envs[env_index]};
        ++env_index;

        const u32 cfg_offset{static_cast<u32>(env.StartAddress() + sizeof(Shader::ProgramHeader))};
        Shader::Maxwell::Flow::CFG cfg(env, pools.flow_block, cfg_offset, index == 0);
        if (!uses_vertex_a || index != 1) {
            Shader::HostTranslateInfo stage_host_info{host_info};
            if (index == static_cast<size_t>(Maxwell::ShaderType::Geometry) &&
                !device.IsGeometryShaderSupported()) {
                stage_host_info.single_lane_geometry_subgroups = false;
            }
            programs[index] = TranslateProgram(pools.inst, pools.block, env, cfg, stage_host_info);
        } else {
            // VertexB path when VertexA is present.
            auto& program_va{programs[0]};
            auto program_vb{TranslateProgram(pools.inst, pools.block, env, cfg, host_info)};
            programs[index] = MergeDualVertexPrograms(program_va, program_vb, env);
        }

        if (device.GetDriverID() != VK_DRIVER_ID_NVIDIA_PROPRIETARY && Shader::Optimization::HasBrokenPattern(programs[index])) {
            LOG_WARNING(Render_Vulkan, "0x{:016x}: Skipping shader with known issues", key.unique_hashes[index]);
            return false;
        }

        if (Settings::values.dump_guest_shaders) {
            env.Dump(hash, key.unique_hashes[index]);
        }

        if (programs[index].info.requires_layer_emulation) {
            layer_source_program = &programs[index];
        }
    }
    GraphicsPipelineCacheKey stage_key{key};
    GeometryStageEmulation& geometry_emulation{out.geometry};
    u32 record_generics{};
    constexpr size_t geometry_index{static_cast<size_t>(Maxwell::ShaderType::Geometry)};
    if (key.unique_hashes[geometry_index] != 0 && !device.IsGeometryShaderSupported() &&
        uses_vertex_b && key.unique_hashes[2] == 0 && key.unique_hashes[3] == 0 &&
        layer_source_program == nullptr) {
        Shader::IR::Program& geometry{programs[geometry_index]};
        const auto topology{key.state.topology.Value()};
        bool folded{};
        std::string left_out;
        std::string refused{"the host cannot write the layer outside a geometry stage"};
        if (device.IsExtShaderViewportIndexLayerSupported()) {
            const u32 input_vertices{topology == Maxwell::PrimitiveTopology::Triangles ||
                                             topology == Maxwell::PrimitiveTopology::TriangleStrip ||
                                             topology == Maxwell::PrimitiveTopology::TriangleFan
                                         ? 3U
                                         : 0U};
            refused = Shader::Optimization::FoldGeometryIntoVertex(programs[1], geometry,
                                                                   input_vertices, &left_out);
            folded = refused.empty();
        }
        using Mode = GeometryStageEmulation::Mode;
        Mode mode{Mode::None};
        if (folded) {
            stage_key.unique_hashes[geometry_index] = 0;
            mode = left_out.empty() ? Mode::None : Mode::Writes;
        } else if (!geometry.is_geometry_passthrough) {
            mode = Mode::Emit;
        }
        const std::string compute_refused{
            mode == Mode::None
                ? std::string{}
                : GeometryComputeRefusal(programs[1], geometry, topology, mode == Mode::Emit)};
        if (mode != Mode::None && compute_refused.empty()) {
            geometry_emulation.mode = mode;
            geometry_emulation.assembly = *GeometryAssembly(topology);
            geometry_emulation.input_vertices = Shader::InputTopologyVertices::vertices(
                MakeRuntimeInfo(programs, stage_key, geometry, &programs[1], device).input_topology);
            geometry_emulation.invocations = (std::max)(geometry.invocations, 1U);
            geometry_emulation.output_vertices = geometry.output_vertices;
            record_generics = GenericMask(programs[1].info.stores);
            if (!geometry.info.loads_indexed_attributes) {
                record_generics &= GenericMask(geometry.info.loads);
            }
            geometry_emulation.record_words = 4 * (1 + std::popcount(record_generics));
            geometry_emulation.emitted_record_words =
                4 * (1 + std::popcount(GenericMask(geometry.info.stores)));
            geometry_emulation.output_topology =
                geometry.output_topology == Shader::OutputTopology::LineStrip
                    ? VK_PRIMITIVE_TOPOLOGY_LINE_STRIP
                    : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
            LOG_INFO(Render_Vulkan, "Pipeline {:016X}: geometry stage runs as compute{}", hash,
                     mode == Mode::Writes ? " for its writes (" + left_out + ")"
                                          : ", its vertices are drawn afterwards");
        } else if (folded) {
            LOG_INFO(Render_Vulkan, "Pipeline {:016X}: geometry stage folded into the vertex shader{}{}{}",
                     hash, left_out.empty() ? "" : ", without its per-primitive ", left_out,
                     compute_refused.empty() ? "" : " (" + compute_refused + ")");
        } else {
            LOG_WARNING(Render_Vulkan,
                        "Pipeline {:016X}: geometry stage kept, {}{} (input topology {}, output "
                        "topology {}, {} output vertices, {} invocations)",
                        hash, refused, compute_refused.empty() ? "" : "; " + compute_refused,
                        static_cast<u32>(topology), static_cast<u32>(geometry.output_topology),
                        geometry.output_vertices, geometry.invocations);
        }
    }
    const bool emulates_geometry{geometry_emulation.mode != GeometryStageEmulation::Mode::None};
    out.emulates_layer = layer_source_program != nullptr;
    auto& infos{out.infos};

    const Shader::IR::Program* previous_stage{};
    Shader::Backend::Bindings binding;
    binding.unified = geometry_emulation.NumBindings();
    for (size_t index = uses_vertex_a && uses_vertex_b ? 1 : 0; index < Maxwell::MaxShaderProgram;
         ++index) {
        const bool is_emulated_stage = layer_source_program != nullptr &&
                                       index == static_cast<u32>(Maxwell::ShaderType::Geometry);
        const bool is_compute_geometry{emulates_geometry && index == geometry_index};
        if (stage_key.unique_hashes[index] == 0 && !is_emulated_stage && !is_compute_geometry) {
            continue;
        }
        UNIMPLEMENTED_IF(index == 0);

        Shader::IR::Program& program{programs[index]};
        const size_t stage_index{index - 1};
        infos[stage_index] = &program.info;

        auto runtime_info{MakeRuntimeInfo(programs, stage_key, program, previous_stage, device)};
        if (emulates_geometry && (index == 1 || is_compute_geometry)) {
            runtime_info.geometry_emulation = is_compute_geometry
                                                  ? Shader::GeometryEmulation::Compute
                                                  : Shader::GeometryEmulation::CaptureVertex;
            runtime_info.geometry_record_generics = record_generics;
            runtime_info.geometry_binding = 0;
            runtime_info.geometry_assembly = geometry_emulation.assembly;
            runtime_info.geometry_emits_vertices =
                geometry_emulation.mode == GeometryStageEmulation::Mode::Emit;
        }
        ConvertLegacyToGeneric(program, runtime_info);
        const auto emit = [&] {
            if (is_compute_geometry && (!profile.support_vote ||
                !device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_BALLOT_BIT) ||
                !device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_SHUFFLE_BIT))) {
                auto single = profile;
                single.supported_subgroup_stages &= ~(1u << static_cast<u32>(Shader::Stage::Compute));
                return EmitSPIRV(single, runtime_info, program, binding);
            }
            return EmitSPIRV(profile, runtime_info, program, binding);
        };
        if (is_compute_geometry) {
            out.geometry_compute = emit();
            if (geometry_emulation.mode == GeometryStageEmulation::Mode::Emit) {
                previous_stage = &program;
            }
            continue;
        }
        out.code[stage_index] = emit();
        previous_stage = &program;
    }
    if (geometry_emulation.mode == GeometryStageEmulation::Mode::Emit) {
        out.geometry_replay = Shader::Backend::SPIRV::EmitGeometryReplayVertex(
            profile, GenericMask(programs[geometry_index].info.stores), 2);
    }
    return true;
}

Shader::IR::Program TranslateCompute(const Device& device, const Shader::Profile& profile,
                                     const Shader::HostTranslateInfo& host_info, ShaderPools& pools,
                                     const ComputePipelineCacheKey& key, Shader::Environment& env,
                                     std::vector<u32>& code) {
    Shader::Maxwell::Flow::CFG cfg{env, pools.flow_block, env.StartAddress()};

    if (Settings::values.dump_guest_shaders) {
        env.Dump(key.Hash(), key.unique_hash);
    }

    auto program{TranslateProgram(pools.inst, pools.block, env, cfg, host_info)};
    const VkDriverIdKHR driver_id = device.GetDriverID();
    const bool needs_shared_mem_clamp =
        driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
        driver_id == VK_DRIVER_ID_ARM_PROPRIETARY;
    const u32 max_shared_memory = device.GetMaxComputeSharedMemorySize();
    if (program.shared_memory_size > max_shared_memory) {
        const u32 requested{program.shared_memory_size};
        const std::optional<u32> extent{
            Shader::Optimization::SharedMemoryExtent(program, key.workgroup_size)};
        if (Shader::Optimization::MoveInvocationSlotsToLocalMemory(program, key.workgroup_size)) {
            LOG_INFO(Render_Vulkan,
                     "Compute shader {:016X}: its {} bytes of shared memory are slots of single "
                     "invocations, kept in local memory",
                     key.unique_hash, requested);
        } else if (extent && *extent <= max_shared_memory) {
            LOG_INFO(Render_Vulkan,
                     "Compute shader {:016X}: reserves {} bytes of shared memory, reaches {}",
                     key.unique_hash, requested, *extent);
            program.shared_memory_size = *extent;
        } else if (needs_shared_mem_clamp) {
            LOG_WARNING(Render_Vulkan,
                        "Compute shader {:#016x} requests {}KB shared memory but device max is {}KB - clamping",
                        key.unique_hash, requested / 1024, max_shared_memory / 1024);
            program.shared_memory_size = max_shared_memory;
        } else {
            LOG_WARNING(Render_Vulkan,
                        "Compute shader {:016X} needs {} bytes of shared memory, the device has {}",
                        key.unique_hash, requested, max_shared_memory);
        }
    }
    code = EmitSPIRV(profile, program);
    return program;
}

std::vector<u8> TranslationIdentity(const Device& device, const Shader::Profile& profile,
                                    const Shader::HostTranslateInfo& host_info) {
    std::vector<u8> out;
    const auto put = [&out](const auto& value) {
        static_assert(std::is_trivially_copyable_v<std::remove_cvref_t<decltype(value)>>);
        const auto* bytes = reinterpret_cast<const u8*>(&value);
        out.insert(out.end(), bytes, bytes + sizeof(value));
    };
    put(profile);
    put(host_info);
    put(device.GetDriverID());
    put(device.GetMaxComputeSharedMemorySize());
    put(device.IsExtTransformFeedbackSupported());
    put(device.SupportsD24DepthBuffer());
    put(device.IsGeometryShaderSupported());
    put(device.IsExtShaderViewportIndexLayerSupported());
    put(device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_BALLOT_BIT));
    put(device.IsSubgroupFeatureSupported(VK_SUBGROUP_FEATURE_SHUFFLE_BIT));
    put(device.IsMoltenVK());
    const auto& scale = Settings::values.resolution_info;
    put(scale.up_scale);
    put(scale.down_shift);
    put(scale.up_factor);
    put(scale.down_factor);
    put(scale.active);
    put(Settings::values.renderer_debug.GetValue());
    put(Settings::values.disable_shader_loop_safety_checks.GetValue());
    return out;
}

}
