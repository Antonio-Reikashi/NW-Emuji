// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/lower.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;

IH(H_SignedSaturatedAddWithFlag32) {
    (void)s;
    const s32 a = static_cast<s32>(W(v, op->a)), b = static_cast<s32>(W(v, op->b));
    s32 r;
    const bool overflow = __builtin_add_overflow(a, b, &r);
    if (overflow) {
        r = static_cast<s32>(static_cast<u32>(r >> 31) ^ 0x8000'0000u);
    }
    SetW(v, op->d, static_cast<u32>(r));
    SetW(v, op->e, overflow);
    NEXT();
}

IH(H_SignedSaturatedSubWithFlag32) {
    (void)s;
    const s32 a = static_cast<s32>(W(v, op->a)), b = static_cast<s32>(W(v, op->b));
    s32 r;
    const bool overflow = __builtin_sub_overflow(a, b, &r);
    if (overflow) {
        r = static_cast<s32>(static_cast<u32>(r >> 31) ^ 0x8000'0000u);
    }
    SetW(v, op->d, static_cast<u32>(r));
    SetW(v, op->e, overflow);
    NEXT();
}

IH(H_SignedSaturation) {
    (void)s;
    const u32 n = op->f;
    const s32 x = static_cast<s32>(W(v, op->a));
    s32 r = x;
    if (n != 32) {
        const s32 hi = static_cast<s32>((1u << (n - 1)) - 1);
        const s32 lo = static_cast<s32>(~u32{0} << (n - 1));
        r = x > lo ? x : lo;
        r = x < hi ? r : hi;
    }
    SetW(v, op->d, static_cast<u32>(r));
    SetW(v, op->e, r != x);
    NEXT();
}

IH(H_UnsignedSaturation) {
    (void)s;
    const u32 n = op->f;
    const s32 x = static_cast<s32>(W(v, op->a));
    const s32 sat = static_cast<s32>((1u << n) - 1);
    s32 r = x > 0 ? x : 0;
    r = x < sat ? r : sat;
    SetW(v, op->d, static_cast<u32>(r));
    SetW(v, op->e, static_cast<u32>(x) > static_cast<u32>(sat));
    NEXT();
}

inline uint8x16_t ToVec(u64 x) {
    return vreinterpretq_u8_u64(vdupq_n_u64(x));
}
inline u64 Lane0(uint8x16_t x) {
    return vgetq_lane_u64(vreinterpretq_u64_u8(x), 0);
}

#define SCALAR_SAT(name, insn)                                                                                     \
    IH(H_##name##8) {                                                                                              \
        (void)s;                                                                                                   \
        uint8x16_t r;                                                                                              \
        asm volatile(insn " %b0, %b1, %b2" : "=w"(r) : "w"(ToVec(X(v, op->a))), "w"(ToVec(X(v, op->b))));        \
        SetX(v, op->d, static_cast<u8>(Lane0(r)));                                                                 \
        NEXT();                                                                                                    \
    }                                                                                                              \
    IH(H_##name##16) {                                                                                             \
        (void)s;                                                                                                   \
        uint8x16_t r;                                                                                              \
        asm volatile(insn " %h0, %h1, %h2" : "=w"(r) : "w"(ToVec(X(v, op->a))), "w"(ToVec(X(v, op->b))));        \
        SetX(v, op->d, static_cast<u16>(Lane0(r)));                                                                \
        NEXT();                                                                                                    \
    }                                                                                                              \
    IH(H_##name##32) {                                                                                             \
        (void)s;                                                                                                   \
        uint8x16_t r;                                                                                              \
        asm volatile(insn " %s0, %s1, %s2" : "=w"(r) : "w"(ToVec(X(v, op->a))), "w"(ToVec(X(v, op->b))));        \
        SetX(v, op->d, static_cast<u32>(Lane0(r)));                                                                \
        NEXT();                                                                                                    \
    }                                                                                                              \
    IH(H_##name##64) {                                                                                             \
        (void)s;                                                                                                   \
        uint8x16_t r;                                                                                              \
        asm volatile(insn " %d0, %d1, %d2" : "=w"(r) : "w"(ToVec(X(v, op->a))), "w"(ToVec(X(v, op->b))));        \
        SetX(v, op->d, Lane0(r));                                                                                  \
        NEXT();                                                                                                    \
    }

SCALAR_SAT(SignedSaturatedAdd, "sqadd")
SCALAR_SAT(SignedSaturatedSub, "sqsub")
SCALAR_SAT(UnsignedSaturatedAdd, "uqadd")
SCALAR_SAT(UnsignedSaturatedSub, "uqsub")

#undef SCALAR_SAT

IH(H_SignedSaturatedDoublingMultiplyReturnHigh16) {
    (void)s;
    uint8x16_t r;
    asm volatile("sqdmulh %h0, %h1, %h2" : "=w"(r) : "w"(ToVec(X(v, op->a))), "w"(ToVec(X(v, op->b))));
    SetX(v, op->d, static_cast<u16>(Lane0(r)));
    NEXT();
}

IH(H_SignedSaturatedDoublingMultiplyReturnHigh32) {
    (void)s;
    uint8x16_t r;
    asm volatile("sqdmulh %s0, %s1, %s2" : "=w"(r) : "w"(ToVec(X(v, op->a))), "w"(ToVec(X(v, op->b))));
    SetX(v, op->d, static_cast<u32>(Lane0(r)));
    NEXT();
}

template<Handler fn>
void Binary(LowerContext& ctx, IR::Inst* inst) {
    LowerBinary(ctx, inst, fn);
}

template<Handler fn>
void LowerWithFlag(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    const Off e = ctx.PseudoDst(inst, Opcode::GetOverflowFromOp);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    op.e = e;
}

template<Handler fn>
void LowerSaturation(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    const Off e = ctx.PseudoDst(inst, Opcode::GetOverflowFromOp);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.e = e;
    op.f = inst->GetArg(1).GetU8();
}

}

void RegisterSaturation(LowerFn* t) {
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(SignedSaturatedAddWithFlag32, LowerWithFlag<H_SignedSaturatedAddWithFlag32>);
    REG(SignedSaturatedSubWithFlag32, LowerWithFlag<H_SignedSaturatedSubWithFlag32>);
    REG(SignedSaturation, LowerSaturation<H_SignedSaturation>);
    REG(UnsignedSaturation, LowerSaturation<H_UnsignedSaturation>);
    REG(SignedSaturatedAdd8, Binary<H_SignedSaturatedAdd8>);
    REG(SignedSaturatedAdd16, Binary<H_SignedSaturatedAdd16>);
    REG(SignedSaturatedAdd32, Binary<H_SignedSaturatedAdd32>);
    REG(SignedSaturatedAdd64, Binary<H_SignedSaturatedAdd64>);
    REG(SignedSaturatedSub8, Binary<H_SignedSaturatedSub8>);
    REG(SignedSaturatedSub16, Binary<H_SignedSaturatedSub16>);
    REG(SignedSaturatedSub32, Binary<H_SignedSaturatedSub32>);
    REG(SignedSaturatedSub64, Binary<H_SignedSaturatedSub64>);
    REG(UnsignedSaturatedAdd8, Binary<H_UnsignedSaturatedAdd8>);
    REG(UnsignedSaturatedAdd16, Binary<H_UnsignedSaturatedAdd16>);
    REG(UnsignedSaturatedAdd32, Binary<H_UnsignedSaturatedAdd32>);
    REG(UnsignedSaturatedAdd64, Binary<H_UnsignedSaturatedAdd64>);
    REG(UnsignedSaturatedSub8, Binary<H_UnsignedSaturatedSub8>);
    REG(UnsignedSaturatedSub16, Binary<H_UnsignedSaturatedSub16>);
    REG(UnsignedSaturatedSub32, Binary<H_UnsignedSaturatedSub32>);
    REG(UnsignedSaturatedSub64, Binary<H_UnsignedSaturatedSub64>);
    REG(SignedSaturatedDoublingMultiplyReturnHigh16, Binary<H_SignedSaturatedDoublingMultiplyReturnHigh16>);
    REG(SignedSaturatedDoublingMultiplyReturnHigh32, Binary<H_SignedSaturatedDoublingMultiplyReturnHigh32>);
#undef REG
}

}
