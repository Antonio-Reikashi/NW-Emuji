// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <bit>
#include <cstring>

#include "dynarmic/backend/interp/interp.h"

namespace Dynarmic::Backend::Interp {

inline float F32(Frame v, Off i) {
    return std::bit_cast<float>(W(v, i));
}
inline double F64(Frame v, Off i) {
    return std::bit_cast<double>(v[i].lo);
}
inline void SetF32(Frame v, Off i, float x) {
    v[i].lo = std::bit_cast<u32>(x);
}
inline void SetF64(Frame v, Off i, double x) {
    v[i].lo = std::bit_cast<u64>(x);
}

inline void SetZeroExtended(Frame v, Off i, float32x4_t x) {
    SetQ(v, i, vreinterpretq_u8_f32(x));
}

template<u32 bytes>
inline void SetResult(Frame v, Off i, float32x4_t x) {
    if constexpr (bytes == 16) {
        SetZeroExtended(v, i, x);
    } else {
        const u64 value = vgetq_lane_u64(vreinterpretq_u64_f32(x), 0);
        std::memcpy(v.base + i, &value, bytes);
    }
}

inline u64 Lane0(float32x4_t r) {
    return vgetq_lane_u64(vreinterpretq_u64_f32(r), 0);
}
#define FPA32 (kAcc ? std::bit_cast<float>(static_cast<u32>(pacc)) : F32(v, op->a))
#define FPA64 (kAcc ? std::bit_cast<double>(pacc) : F64(v, op->a))

#define IH_SCALAR_SHARED(name) template<typename RecT, bool kAcc = false, u32 result_bytes = 16, Handler kNext = nullptr> void name##_T(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC

#define FP_BINARY_SHARED(name, insn)                                                              \
    IH_SCALAR_SHARED(H_##name##32) {                                                              \
        R_OP;                                                                                     \
        (void)s;                                                                                  \
        float32x4_t r;                                                                            \
        asm volatile(insn " %s0, %s1, %s2" : "=w"(r) : "w"(FPA32), "w"(F32(v, op->b)));          \
        SetResult<result_bytes>(v, op->d, r);                                                     \
        NEXT_ACC(Lane0(r));                                                                       \
    }                                                                                             \
    IH_SCALAR_SHARED(H_##name##64) {                                                              \
        R_OP;                                                                                     \
        (void)s;                                                                                  \
        float32x4_t r;                                                                            \
        asm volatile(insn " %d0, %d1, %d2" : "=w"(r) : "w"(FPA64), "w"(F64(v, op->b)));          \
        SetResult<result_bytes>(v, op->d, r);                                                     \
        NEXT_ACC(Lane0(r));                                                                       \
    }

FP_BINARY_SHARED(FPAdd, "fadd")
FP_BINARY_SHARED(FPSub, "fsub")
FP_BINARY_SHARED(FPMul, "fmul")

#undef FP_BINARY_SHARED
#undef IH_SCALAR_SHARED

}
