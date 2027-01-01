// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWVU1FastLower.h"
namespace NWVU1Lower128 {
enum class Op { LQ, LQI, LQD, SQ, SQI, SQD };
template<Op O, bool Backup = true, unsigned M = 15>
[[gnu::always_inline]] static inline void Run(VURegs& vu, u32 code)
{
    constexpr bool load = O == Op::LQ || O == Op::LQI || O == Op::LQD;
    constexpr bool immediate = O == Op::LQ || O == Op::SQ;
    constexpr bool decrement = O == Op::LQD || O == Op::SQD;
    const unsigned ft = (code >> 16) & 31, fs = (code >> 11) & 31;
    const unsigned reg = (load ? fs : ft) & 15;
    if constexpr (immediate && load) { if (!ft) return; }
    if constexpr (!immediate && Backup) NWVU1FastLower::BackupVI(vu, reg);
    u32 address;
    if constexpr (immediate) {
        const s16 imm = (code & 0x400) ? (code & 0x3ff) | 0xfc00 : code & 0x3ff;
        address = u16((imm + vu.VI[reg].SS[0]) * 16);
    } else if constexpr (decrement) {
        const u16 stepped = u16(vu.VI[reg].US[0] - 1);
        if (load ? reg != 0 : ft != 0) vu.VI[reg].US[0] = stepped;
        address = u32(stepped) * 16;
    } else {
        address = u32(vu.VI[reg].US[0]) * 16;
    }
    u8* const memory = vu.Mem + (address & 0x3fff);
    if constexpr (M == 15) {
        if constexpr (load) {
            if (ft) std::memcpy(&vu.VF[ft], memory, 16);
        } else {
            std::memcpy(memory, &vu.VF[fs], 16);
        }
    }
#if defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED
    else if constexpr (M != 0) {
        const uint32x4_t mask={M&8?~0u:0u,M&4?~0u:0u,M&2?~0u:0u,M&1?~0u:0u};
        if constexpr (load) {
            if (ft) vst1q_u32(vu.VF[ft].UL,vbslq_u32(mask,
                vld1q_u32(reinterpret_cast<const u32*>(memory)),vld1q_u32(vu.VF[ft].UL)));
        } else {
            vst1q_u32(reinterpret_cast<u32*>(memory),vbslq_u32(mask,
                vld1q_u32(vu.VF[fs].UL),vld1q_u32(reinterpret_cast<const u32*>(memory))));
        }
    }
#endif
    if constexpr (!immediate && !decrement) {
        if (load ? fs != 0 : ft != 0) ++vu.VI[reg].US[0];
    }
}
}
