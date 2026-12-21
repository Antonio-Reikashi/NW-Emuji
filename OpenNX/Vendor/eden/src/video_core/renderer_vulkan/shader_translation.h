// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <span>
#include <vector>

#include "common/common_types.h"
#include "shader_recompiler/frontend/ir/program.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"

namespace Shader {
class Environment;
struct HostTranslateInfo;
struct Profile;
}

namespace Vulkan {

class Device;
struct ComputePipelineCacheKey;
struct GraphicsPipelineCacheKey;
struct ShaderPools;

struct TranslatedGraphics {
    static constexpr size_t NumStages = Tegra::Engines::Maxwell3D::Regs::MaxShaderStage;

    std::array<Shader::IR::Program, Tegra::Engines::Maxwell3D::Regs::MaxShaderProgram> programs;
    std::array<const Shader::Info*, NumStages> infos{};
    std::array<std::vector<u32>, NumStages> code;

    GeometryStageEmulation geometry;
    std::vector<u32> geometry_compute;
    std::vector<u32> geometry_replay;
    bool emulates_layer{};
};

[[nodiscard]] bool TranslateGraphics(const Device& device, const Shader::Profile& profile,
                                     const Shader::HostTranslateInfo& host_info, ShaderPools& pools,
                                     const GraphicsPipelineCacheKey& key,
                                     std::span<Shader::Environment* const> envs,
                                     TranslatedGraphics& out);

[[nodiscard]] Shader::IR::Program TranslateCompute(const Device& device,
                                                   const Shader::Profile& profile,
                                                   const Shader::HostTranslateInfo& host_info,
                                                   ShaderPools& pools,
                                                   const ComputePipelineCacheKey& key,
                                                   Shader::Environment& env, std::vector<u32>& code);

[[nodiscard]] std::vector<u8> TranslationIdentity(const Device& device,
                                                  const Shader::Profile& profile,
                                                  const Shader::HostTranslateInfo& host_info);

}
