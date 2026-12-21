// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace nwvita::avplayer {

struct AvcGeometry {
    uint32_t width, height;
    float pixel_aspect;
};

class SpsBits {
public:
    explicit SpsBits(std::span<const uint8_t> data) : remaining(data) {}
    bool valid = true;

    uint32_t read(unsigned count) {
        uint32_t value = 0;
        while (count-- && valid) {
            if (!bits_left) {
                if (zeros == 2 && !remaining.empty() && remaining.front() == 3) {
                    remaining = remaining.subspan(1);
                    zeros = 0;
                }
                if (remaining.empty()) {
                    valid = false;
                    return 0;
                }
                byte = remaining.front();
                remaining = remaining.subspan(1);
                zeros = byte == 0 ? std::min(zeros + 1, 2u) : 0;
                bits_left = 8;
            }
            value = (value << 1) | ((byte >> --bits_left) & 1);
        }
        return value;
    }

    uint32_t ue() {
        unsigned prefix = 0;
        while (valid && !read(1)) {
            if (++prefix > 31) valid = false;
        }
        return valid ? ((1u << prefix) - 1) + read(prefix) : 0;
    }

    void scaling_list(unsigned count) {
        int last = 8, next = 8;
        for (unsigned i = 0; i < count && valid; ++i) {
            if (next != 0) {
                const uint32_t code = ue();
                const int delta = code & 1 ? static_cast<int>((code / 2 + 1) & 255) : -static_cast<int>((code / 2) & 255);
                next = (last + delta + 256) & 255;
            }
            if (next != 0) last = next;
        }
    }

private:
    std::span<const uint8_t> remaining;
    unsigned bits_left{}, zeros{};
    uint8_t byte{};
};

inline std::optional<AvcGeometry> sps_geometry(std::span<const uint8_t> nal) {
    if (nal.empty() || (nal.front() & 0x9f) != 7) return {};
    SpsBits b(nal.subspan(1));
    const auto profile = b.read(8);
    b.read(16);
    if (b.ue() > 31) return {};
    constexpr std::array<unsigned, 14> high_profiles{44, 83, 86, 100, 110, 118, 122, 128, 134, 135, 138, 139, 144, 244};
    if (std::find(high_profiles.begin(), high_profiles.end(), profile) != high_profiles.end()) {
        const auto chroma = b.ue();
        if (chroma > 3) return {};
        if (chroma == 3) b.read(1);
        b.ue(); b.ue(); b.read(1);
        if (b.read(1)) {
            for (unsigned i = 0; i < (chroma == 3 ? 12u : 8u); ++i)
                if (b.read(1)) b.scaling_list(i < 6 ? 16 : 64);
        }
    }
    b.ue();
    const auto order = b.ue();
    if (order == 0) b.ue();
    else if (order == 1) {
        b.read(1); b.ue(); b.ue();
        const auto cycle = b.ue();
        if (cycle > 255) return {};
        for (unsigned i = 0; i < cycle; ++i) b.ue();
    } else if (order > 2) return {};
    b.ue(); b.read(1);
    const auto w = b.ue(), h = b.ue();
    if (w >= 65535 || h >= 65535) return {};
    const auto progressive = b.read(1);
    if (!progressive) b.read(1);
    b.read(1);
    if (b.read(1)) {
        for (unsigned i = 0; i < 4; ++i) b.ue();
    }
    float ratio = 1.0f;
    if (b.read(1) && b.read(1)) {
        const auto id = b.read(8);
        if (id == 255) {
            const auto num = b.read(16), den = b.read(16);
            if (num && den)
                ratio = static_cast<float>((uint64_t(num) * 1'000'000 / den) / 1'000'000.0);
        } else {
            constexpr std::array<unsigned,17> integer_ratios{1, 1, 1, 0, 1, 1, 2, 1, 2, 2, 1, 1, 1, 1, 1, 1, 2};
            if (id < integer_ratios.size()) ratio = static_cast<float>(integer_ratios[id]);
        }
    }
    if (!b.valid) return {};
    return AvcGeometry{(w + 1) * 16, (h + 1) * 16 * (2 - progressive), ratio};
}

inline std::optional<AvcGeometry> mp4_avc_geometry(std::span<const uint8_t> config) {
    if (config.size() < 7 || config.front() != 1) return {};
    const auto count = config[5] & 31;
    config = config.subspan(6);
    for (int i = 0; i < count; ++i) {
        if (config.size() < 2) return {};
        const size_t size = (size_t(config[0]) << 8) | config[1];
        config = config.subspan(2);
        if (size > config.size()) return {};
        if (auto info = sps_geometry(config.first(size))) return info;
        config = config.subspan(size);
    }
    return {};
}

}
