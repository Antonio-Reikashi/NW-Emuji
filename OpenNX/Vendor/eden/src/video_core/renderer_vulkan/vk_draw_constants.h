// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

namespace Vulkan {
struct DrawConstants {
    using Word = std::uint32_t;
    using Block = std::array<Word, 16>;

    static Block Pack(const std::array<Word, 6>& masks, const std::array<Word, 4>& scale,
                      bool scaled, Word first, const std::array<float, 4>& position_limit) {
        Block block{};
        std::copy(masks.begin(), masks.end(), block.begin());
        block[6] = scaled ? scale[3] : std::bit_cast<Word>(1.0f);
        block[7] = first;
        std::copy(scale.begin(), scale.end(), block.begin() + 8);
        std::transform(position_limit.begin(), position_limit.end(), block.begin() + 12,
                       [](float value) { return std::bit_cast<Word>(value); });
        return block;
    }

    bool Update(const Block& next, bool force) {
        ++draws;
        if (!force && valid && last == next) {
            ++unchanged;
            return false;
        }
        last = next;
        valid = true;
        return true;
    }

    enum class Action { Keep, Write, Rebind };
    static Action Binding(bool same, bool switched, bool direct, std::uint64_t last,
                          std::uint64_t tick) {
        if (!same || (!direct && (!tick || last != tick))) return Action::Write;
        if (!switched) return Action::Keep;
        return direct ? Action::Write : Action::Rebind;
    }

    void Invalidate() { valid = false; }

    Block last{};
    bool valid{};
    Word draws{}, unchanged{}, pushed{}, written{}, rebound{}, skipped{};
};
}
