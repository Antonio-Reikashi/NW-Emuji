// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <chrono>

#include "common/settings.h"
#include "video_core/engines/maxwell_3d.h"

namespace Vulkan {

inline constexpr std::chrono::milliseconds MaxFrameWait{25};

inline constexpr std::chrono::milliseconds UntilBuilt = std::chrono::milliseconds::max();

[[nodiscard]] inline bool FillsTargets(const Tegra::Engines::Maxwell3D::Regs& regs,
                                       const Tegra::Engines::Maxwell3D::DrawManager::State& draw) {
    using Regs = Tegra::Engines::Maxwell3D::Regs;
    constexpr u32 MAX_VERTICES = 6;
    if ((draw.draw_indexed ? draw.index_buffer.count : draw.vertex_buffer.count) > MAX_VERTICES) {
        return false;
    }
    const auto rejects = [](Regs::ComparisonOp func) {
        return func != Regs::ComparisonOp::Always_D3D && func != Regs::ComparisonOp::Always_GL;
    };
    if (regs.zeta_enable != 0 &&
        ((regs.depth_test_enable != 0 && rejects(regs.depth_test_func)) ||
         (regs.stencil_enable != 0 &&
          (rejects(regs.stencil_front_op.func) ||
           (regs.stencil_two_side_enable != 0 && rejects(regs.stencil_back_op.func)))))) {
        return false;
    }
    const u32 targets = regs.rt_control.count;
    for (u32 i = 0; i < targets; ++i) {
        const u32 target = regs.rt_control.Map(i);
        const u32 mask = regs.color_mask[regs.color_mask_common != 0 ? 0 : target].raw;
        if (mask != 0 && regs.blend.enable[target] == 0) {
            return true;
        }
    }
    return targets == 0;
}

class SplitDepth {
    using Regs = Tegra::Engines::Maxwell3D::Regs;

public:
    void Note(const Regs& regs, u32 frame) noexcept {
        if (!TestsEqual(regs) || (regs.zeta.Address() == latest.address && frame == latest.frame) ||
            !ReplacesColor(regs)) {
            return;
        }
        latest = {regs.zeta.Address(), frame};
        const auto known = std::ranges::find(buffers, latest.address, &Buffer::address);
        *(known != buffers.end() ? known : std::ranges::min_element(buffers, {}, &Buffer::frame)) =
            latest;
    }

    [[nodiscard]] bool NeedsBoth(const Regs& regs, u32 frame) const noexcept {
        if (TestsEqual(regs)) {
            return ReplacesColor(regs);
        }
        if (regs.zeta_enable == 0 || regs.depth_test_enable == 0 || regs.depth_write_enabled == 0) {
            return false;
        }
        if (regs.rt_control.count > 1 || (regs.rt_control.count == 1 && !ReplacesColor(regs))) {
            return false;
        }
        const auto known = std::ranges::find(buffers, regs.zeta.Address(), &Buffer::address);
        return known != buffers.end() && known->frame + MaxAge >= frame;
    }

private:
    static constexpr u32 MaxAge = 120;

    struct Buffer {
        GPUVAddr address;
        u32 frame;
    };

    static bool TestsEqual(const Regs& regs) noexcept {
        return (regs.depth_test_func == Regs::ComparisonOp::Equal_D3D ||
                regs.depth_test_func == Regs::ComparisonOp::Equal_GL) &&
               regs.depth_test_enable != 0 && regs.zeta_enable != 0;
    }

    static bool ReplacesColor(const Regs& regs) noexcept {
        for (u32 i = 0; i < regs.rt_control.count; ++i) {
            const u32 target = regs.rt_control.Map(i);
            if (regs.color_mask[regs.color_mask_common != 0 ? 0 : target].raw != 0 &&
                regs.blend.enable[target] == 0) {
                return true;
            }
        }
        return false;
    }

    std::array<Buffer, 8> buffers{};
    Buffer latest{};
};

[[nodiscard]] inline std::chrono::milliseconds WaitForMissedDraw(
    const Tegra::Engines::Maxwell3D::Regs& regs, const Tegra::Engines::Maxwell3D::DrawManager::State& draw,
    const SplitDepth& split_depth, u32 frame) {
    if (Settings::values.wait_for_filling_draws.GetValue() &&
        (FillsTargets(regs, draw) || split_depth.NeedsBoth(regs, frame))) {
        return UntilBuilt;
    }
    return {};
}

}
