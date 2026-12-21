// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace NWVUFlagCommit {
struct Flags { std::uint32_t mac, status; };
struct Result { std::uint32_t bits[4]; std::uint32_t mac, status; };

inline Flags FromNormalFlags(std::uint16_t mac_sz, std::uint8_t cause_sz,
    std::uint32_t old_mac, std::uint32_t old_status)
{
    return {(old_mac & 0xffff0000u) | mac_sz,
        (old_status & 0x0fc0u) | cause_sz | (std::uint32_t(cause_sz) << 6)};
}

inline Result Compute(const std::uint32_t values[4], std::uint8_t overflow,
    std::uint8_t underflow, const std::uint32_t product_sticky[4],
    std::uint8_t active_mask, std::uint32_t old_mac, std::uint32_t old_status)
{
    Result result{{values[0], values[1], values[2], values[3]}, 0, 0};
    std::uint32_t packed = 0, sticky = 0;
    for (unsigned lane = 0; lane < 4; ++lane)
    {
        const unsigned active = 1u << lane;
        if (!(active_mask & active)) continue;
        const unsigned shift = 3 - lane;
        const auto word = values[lane];
        std::uint32_t flags = (word >> 31) << 4;
        if (overflow & active)
        {
            flags |= 0x1000u;
            result.bits[lane] = (word & 0x80000000u) | 0x7fffffffu;
        }
        else if (underflow & active)
        {
            flags |= 0x0101u;
        }
        else if ((word & 0x7fffffffu) == 0)
            flags |= 1u;
        packed |= flags << shift;
        sticky |= product_sticky[lane];
    }
    const std::uint32_t cause = ((packed & 0x000fu) ? 1u : 0u) |
        ((packed & 0x00f0u) ? 2u : 0u) | ((packed & 0x0f00u) ? 4u : 0u) |
        ((packed & 0xf000u) ? 8u : 0u);
    result.mac = (old_mac & 0xffff0000u) | packed;
    result.status = (old_status & 0x0fc0u) | cause | ((cause | sticky) << 6);
    return result;
}
}
