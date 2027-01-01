// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <arm_neon.h>
#include <cstdint>
#include <cstring>

namespace NWVU1IntLowers {
constexpr unsigned IlwHalf(std::uint32_t code)
{
    const std::uint32_t x = (code >> 24) & 1, y = (code >> 23) & 1, z = (code >> 22) & 1;
    return ((x | y | z) ? ((z << 3) | (y << 2)) : 12u) >> 1;
}
template<unsigned M>
[[gnu::always_inline]] inline uint32x4_t LaneMask()
{
    const uint32x4_t m = {M & 8 ? ~0u : 0u, M & 4 ? ~0u : 0u, M & 2 ? ~0u : 0u, M & 1 ? ~0u : 0u};
    return m;
}
[[gnu::always_inline]] inline uint32x4_t LaneMask(unsigned m)
{
    const uint32x4_t bits = {8u, 4u, 2u, 1u};
    return vtstq_u32(vdupq_n_u32(m), bits);
}

template<class V>
[[gnu::always_inline]] inline void MFIR(V& v, unsigned ft, unsigned is, uint32x4_t mask)
{
    const std::int32_t value = static_cast<std::int32_t>(v.VI[is].SS[0]);
    const uint32x4_t old = vld1q_u32(v.VF[ft].UL);
    vst1q_u32(v.VF[ft].UL, vbslq_u32(mask, vdupq_n_u32(static_cast<std::uint32_t>(value)), old));
}
template<bool Backup, class V>
[[gnu::always_inline]] inline void MTIR(V& v, unsigned it, unsigned fs, unsigned fsf)
{
    if constexpr (Backup) NWVU1FastLower::BackupVI(v, it);
    std::uint16_t lo;
    std::memcpy(&lo, &v.VF[fs].F[fsf], sizeof(lo));
    v.VI[it].US[0] = lo;
}
template<bool Backup, class V>
[[gnu::always_inline]] inline void ISUBIU(V& v, unsigned it, unsigned is, std::uint32_t code)
{
    if constexpr (Backup) NWVU1FastLower::BackupVI(v, it);
    v.VI[it].SS[0] = v.VI[is].SS[0] - (((code >> 10) & 0x7800) | (code & 0x7ff));
}
template<bool Backup, class V>
[[gnu::always_inline]] inline void ILW(V& v, unsigned it, unsigned is, std::uint32_t code, unsigned half)
{
    if constexpr (Backup) NWVU1FastLower::BackupVI(v, it);
    const std::int16_t imm = (code & 0x400) ? std::int16_t((code & 0x3ff) | 0xfc00) : std::int16_t(code & 0x3ff);
    const std::uint16_t addr = std::uint16_t((imm + v.VI[is].SS[0]) * 16);
    std::uint16_t value;
    std::memcpy(&value, v.Mem + (addr & 0x3fff) + half * 2, sizeof(value));
    v.VI[it].US[0] = value;
}
template<bool Backup, class V>
[[gnu::always_inline]] inline void ILWR(V& v, unsigned it, unsigned is, unsigned half)
{
    if constexpr (Backup) NWVU1FastLower::BackupVI(v, it);
    const std::uint32_t addr = v.VI[is].US[0] * 16u;
    std::uint16_t value;
    std::memcpy(&value, v.Mem + (addr & 0x3fff) + half * 2, sizeof(value));
    v.VI[it].US[0] = value;
}
template<class V>
[[gnu::always_inline]] inline void StoreVI(V& v, std::uint8_t* lane0, unsigned it, uint32x4_t mask)
{
    const uint32x4_t value = vdupq_n_u32(static_cast<std::uint32_t>(v.VI[it].US[0]));
    std::uint32_t* const p = reinterpret_cast<std::uint32_t*>(lane0);
    vst1q_u32(p, vbslq_u32(mask, value, vld1q_u32(p)));
}
template<class V>
[[gnu::always_inline]] inline void ISW(V& v, unsigned it, unsigned is, std::uint32_t code, uint32x4_t mask)
{
    const std::int16_t imm = (code & 0x400) ? std::int16_t((code & 0x3ff) | 0xfc00) : std::int16_t(code & 0x3ff);
    const std::uint16_t addr = std::uint16_t((imm + v.VI[is].SS[0]) * 16);
    StoreVI(v, v.Mem + (addr & 0x3fff), it, mask);
}
template<class V>
[[gnu::always_inline]] inline void ISWR(V& v, unsigned it, unsigned is, uint32x4_t mask)
{
    const std::uint32_t addr = v.VI[is].US[0] * 16u;
    StoreVI(v, v.Mem + (addr & 0x3fff), it, mask);
}
}
