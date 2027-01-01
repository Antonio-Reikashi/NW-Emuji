// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <arm_neon.h>

#include <cstring>
#include <utility>

#include "dynarmic/backend/interp/h_broadcast.h"
#include "dynarmic/backend/interp/lower.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;
using V = uint8x16_t;

#define V3(name, insn, arr)                                                                                 \
    IH_R(H_##name) {                                                                                          \
        R_OP;                                                                                               \
        (void)s;                                                                                            \
        V r;                                                                                                \
        asm(insn " %0." arr ", %1." arr ", %2." arr : "=w"(r) : "w"(Q(v, op->a)), "w"(Q(v, op->b)));       \
        SetQ(v, op->d, r);                                                                                  \
        NEXT();                                                                                             \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);
#define V3S(name, insn, arr)                                                                                 \
    IH_R(H_##name) {                                                                                           \
        R_OP;                                                                                               \
        (void)s;                                                                                             \
        V r;                                                                                                 \
        asm volatile(insn " %0." arr ", %1." arr ", %2." arr : "=w"(r) : "w"(Q(v, op->a)), "w"(Q(v, op->b))); \
        SetQ(v, op->d, r);                                                                                   \
        NEXT();                                                                                              \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);
#define V3X(name, insn, darr, sarr)                                                                         \
    IH_R(H_##name) {                                                                                          \
        R_OP;                                                                                               \
        (void)s;                                                                                            \
        V r;                                                                                                \
        asm(insn " %0." darr ", %1." sarr ", %2." sarr : "=w"(r) : "w"(Q(v, op->a)), "w"(Q(v, op->b)));    \
        SetQ(v, op->d, r);                                                                                  \
        NEXT();                                                                                             \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);
#define V3XS(name, insn, darr, sarr)                                                                             \
    IH_R(H_##name) {                                                                                               \
        R_OP;                                                                                               \
        (void)s;                                                                                                 \
        V r;                                                                                                     \
        asm volatile(insn " %0." darr ", %1." sarr ", %2." sarr : "=w"(r) : "w"(Q(v, op->a)), "w"(Q(v, op->b))); \
        SetQ(v, op->d, r);                                                                                       \
        NEXT();                                                                                                  \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);
#define V2(name, insn, darr, sarr)                                                \
    IH_R(H_##name) {                                                                \
        R_OP;                                                                                               \
        (void)s;                                                                  \
        V r;                                                                      \
        asm(insn " %0." darr ", %1." sarr : "=w"(r) : "w"(Q(v, op->a)));        \
        SetQ(v, op->d, r);                                                        \
        NEXT();                                                                   \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);
#define V2S(name, insn, darr, sarr)                                               \
    IH_R(H_##name) {                                                                \
        R_OP;                                                                                               \
        (void)s;                                                                  \
        V r;                                                                      \
        asm volatile(insn " %0." darr ", %1." sarr : "=w"(r) : "w"(Q(v, op->a))); \
        SetQ(v, op->d, r);                                                        \
        NEXT();                                                                   \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);
#define VACC(name, insn, arr)                                                                    \
    IH_R(H_##name) {                                                                               \
        R_OP;                                                                                               \
        (void)s;                                                                                 \
        V acc = Q(v, op->b);                                                                     \
        asm volatile(insn " %0." arr ", %1." arr : "+w"(acc) : "w"(Q(v, op->a)));               \
        SetQ(v, op->d, acc);                                                                     \
        NEXT();                                                                                  \
    }                                                                                                       \
    constexpr Handler H_##name = H_##name##_T<Op>;                                                          \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABC), true);

#define V3_BHS(base, insn) \
    V3(base##8, insn, "16b") V3(base##16, insn, "8h") V3(base##32, insn, "4s")
#define V3_BHSD(base, insn) \
    V3_BHS(base, insn) V3(base##64, insn, "2d")
#define V3S_BHSD(base, insn) \
    V3S(base##8, insn, "16b") V3S(base##16, insn, "8h") V3S(base##32, insn, "4s") V3S(base##64, insn, "2d")
#define V3L_BHS(base, insn) \
    V3(base##8, insn, "8b") V3(base##16, insn, "4h") V3(base##32, insn, "2s")
#define V2_BHSD(base, insn) \
    V2(base##8, insn, "16b", "16b") V2(base##16, insn, "8h", "8h") V2(base##32, insn, "4s", "4s") V2(base##64, insn, "2d", "2d")
#define V2S_BHSD(base, insn) \
    V2S(base##8, insn, "16b", "16b") V2S(base##16, insn, "8h", "8h") V2S(base##32, insn, "4s", "4s") V2S(base##64, insn, "2d", "2d")
#define VACC_BHSD(base, insn) \
    VACC(base##8, insn, "16b") VACC(base##16, insn, "8h") VACC(base##32, insn, "4s") VACC(base##64, insn, "2d")

V2_BHSD(VectorAbs, "abs")
V3_BHSD(VectorAdd, "add")
V3(VectorAnd, "and", "16b")
V3(VectorAndNot, "bic", "16b")
V3_BHSD(VectorArithmeticVShift, "sshl")
V2(VectorCountLeadingZeros8, "clz", "16b", "16b")
V2(VectorCountLeadingZeros16, "clz", "8h", "8h")
V2(VectorCountLeadingZeros32, "clz", "4s", "4s")
V3_BHSD(VectorDeinterleaveEven, "uzp1")
V3L_BHS(VectorDeinterleaveEvenLower, "uzp1")
V3_BHSD(VectorDeinterleaveOdd, "uzp2")
V3L_BHS(VectorDeinterleaveOddLower, "uzp2")
V3(VectorEor, "eor", "16b")
V3_BHSD(VectorEqual, "cmeq")
V3_BHSD(VectorGreaterS, "cmgt")
V3_BHS(VectorHalvingAddS, "shadd")
V3_BHS(VectorHalvingAddU, "uhadd")
V3_BHS(VectorHalvingSubS, "shsub")
V3_BHS(VectorHalvingSubU, "uhsub")
V3_BHSD(VectorInterleaveLower, "zip1")
V3_BHSD(VectorInterleaveUpper, "zip2")
V3_BHSD(VectorLogicalVShift, "ushl")
V3_BHS(VectorMaxS, "smax")
V3_BHS(VectorMaxU, "umax")
V3_BHS(VectorMinS, "smin")
V3_BHS(VectorMinU, "umin")
V3_BHS(VectorMultiply, "mul")
V3X(VectorMultiplySignedWiden8, "smull", "8h", "8b")
V3X(VectorMultiplySignedWiden16, "smull", "4s", "4h")
V3X(VectorMultiplySignedWiden32, "smull", "2d", "2s")
V3X(VectorMultiplyUnsignedWiden8, "umull", "8h", "8b")
V3X(VectorMultiplyUnsignedWiden16, "umull", "4s", "4h")
V3X(VectorMultiplyUnsignedWiden32, "umull", "2d", "2s")
V2(VectorNarrow16, "xtn", "8b", "8h")
V2(VectorNarrow32, "xtn", "4h", "4s")
V2(VectorNarrow64, "xtn", "2s", "2d")
V2(VectorNot, "not", "16b", "16b")
V3(VectorOr, "orr", "16b")
V3L_BHS(VectorPairedAddLower, "addp")
V2(VectorPairedAddSignedWiden8, "saddlp", "8h", "16b")
V2(VectorPairedAddSignedWiden16, "saddlp", "4s", "8h")
V2(VectorPairedAddSignedWiden32, "saddlp", "2d", "4s")
V2(VectorPairedAddUnsignedWiden8, "uaddlp", "8h", "16b")
V2(VectorPairedAddUnsignedWiden16, "uaddlp", "4s", "8h")
V2(VectorPairedAddUnsignedWiden32, "uaddlp", "2d", "4s")
V3_BHSD(VectorPairedAdd, "addp")
V3_BHS(VectorPairedMaxS, "smaxp")
V3_BHS(VectorPairedMaxU, "umaxp")
V3_BHS(VectorPairedMinS, "sminp")
V3_BHS(VectorPairedMinU, "uminp")
V3L_BHS(VectorPairedMaxLowerS, "smaxp")
V3L_BHS(VectorPairedMaxLowerU, "umaxp")
V3L_BHS(VectorPairedMinLowerS, "sminp")
V3L_BHS(VectorPairedMinLowerU, "uminp")
V3(VectorPolynomialMultiply8, "pmul", "16b")
V3X(VectorPolynomialMultiplyLong8, "pmull", "8h", "8b")
V3X(VectorPolynomialMultiplyLong64, "pmull", "1q", "1d")
V2(VectorPopulationCount, "cnt", "16b", "16b")
V2(VectorReverseBits, "rbit", "16b", "16b")
V2(VectorReverseElementsInHalfGroups8, "rev16", "16b", "16b")
V2(VectorReverseElementsInWordGroups8, "rev32", "16b", "16b")
V2(VectorReverseElementsInWordGroups16, "rev32", "8h", "8h")
V2(VectorReverseElementsInLongGroups8, "rev64", "16b", "16b")
V2(VectorReverseElementsInLongGroups16, "rev64", "8h", "8h")
V2(VectorReverseElementsInLongGroups32, "rev64", "4s", "4s")
V3_BHS(VectorRoundingHalvingAddS, "srhadd")
V3_BHS(VectorRoundingHalvingAddU, "urhadd")
V3_BHSD(VectorRoundingShiftLeftS, "srshl")
V3_BHSD(VectorRoundingShiftLeftU, "urshl")
V2(VectorSignExtend8, "sxtl", "8h", "8b")
V2(VectorSignExtend16, "sxtl", "4s", "4h")
V2(VectorSignExtend32, "sxtl", "2d", "2s")
V3_BHS(VectorSignedAbsoluteDifference, "sabd")
V2S_BHSD(VectorSignedSaturatedAbs, "sqabs")
VACC_BHSD(VectorSignedSaturatedAccumulateUnsigned, "suqadd")
V3S(VectorSignedSaturatedDoublingMultiplyHigh16, "sqdmulh", "8h")
V3S(VectorSignedSaturatedDoublingMultiplyHigh32, "sqdmulh", "4s")
V3S(VectorSignedSaturatedDoublingMultiplyHighRounding16, "sqrdmulh", "8h")
V3S(VectorSignedSaturatedDoublingMultiplyHighRounding32, "sqrdmulh", "4s")
V3XS(VectorSignedSaturatedDoublingMultiplyLong16, "sqdmull", "4s", "4h")
V3XS(VectorSignedSaturatedDoublingMultiplyLong32, "sqdmull", "2d", "2s")
V2S(VectorSignedSaturatedNarrowToSigned16, "sqxtn", "8b", "8h")
V2S(VectorSignedSaturatedNarrowToSigned32, "sqxtn", "4h", "4s")
V2S(VectorSignedSaturatedNarrowToSigned64, "sqxtn", "2s", "2d")
V2S(VectorSignedSaturatedNarrowToUnsigned16, "sqxtun", "8b", "8h")
V2S(VectorSignedSaturatedNarrowToUnsigned32, "sqxtun", "4h", "4s")
V2S(VectorSignedSaturatedNarrowToUnsigned64, "sqxtun", "2s", "2d")
V2S_BHSD(VectorSignedSaturatedNeg, "sqneg")
V3S_BHSD(VectorSignedSaturatedShiftLeft, "sqshl")
V3_BHSD(VectorSub, "sub")
V3(VectorTranspose1_8, "trn1", "16b")
V3(VectorTranspose1_16, "trn1", "8h")
V3(VectorTranspose1_32, "trn1", "4s")
V3(VectorTranspose1_64, "trn1", "2d")
V3(VectorTranspose2_8, "trn2", "16b")
V3(VectorTranspose2_16, "trn2", "8h")
V3(VectorTranspose2_32, "trn2", "4s")
V3(VectorTranspose2_64, "trn2", "2d")
V3_BHS(VectorUnsignedAbsoluteDifference, "uabd")
V2(VectorUnsignedRecipEstimate, "urecpe", "4s", "4s")
V2(VectorUnsignedRecipSqrtEstimate, "ursqrte", "4s", "4s")
VACC_BHSD(VectorUnsignedSaturatedAccumulateSigned, "usqadd")
V2S(VectorUnsignedSaturatedNarrow16, "uqxtn", "8b", "8h")
V2S(VectorUnsignedSaturatedNarrow32, "uqxtn", "4h", "4s")
V2S(VectorUnsignedSaturatedNarrow64, "uqxtn", "2s", "2d")
V3S_BHSD(VectorUnsignedSaturatedShiftLeft, "uqshl")
V2(VectorZeroExtend8, "uxtl", "8h", "8b")
V2(VectorZeroExtend16, "uxtl", "4s", "4h")
V2(VectorZeroExtend32, "uxtl", "2d", "2s")
V3S_BHSD(VectorSignedSaturatedAdd, "sqadd")
V3S_BHSD(VectorSignedSaturatedSub, "sqsub")
V3S_BHSD(VectorUnsignedSaturatedAdd, "uqadd")
V3S_BHSD(VectorUnsignedSaturatedSub, "uqsub")

#undef V3_BHS
#undef V3_BHSD
#undef V3S_BHSD
#undef V3L_BHS
#undef V2_BHSD
#undef V2S_BHSD
#undef VACC_BHSD

IH(H_VectorMaxS64) {
    (void)s;
    const s64 a0 = static_cast<s64>(v[op->a].lo), a1 = static_cast<s64>(v[op->a].hi);
    const s64 b0 = static_cast<s64>(v[op->b].lo), b1 = static_cast<s64>(v[op->b].hi);
    SetQ64(v, op->d, static_cast<u64>(a0 > b0 ? a0 : b0), static_cast<u64>(a1 > b1 ? a1 : b1));
    NEXT();
}
IH(H_VectorMaxU64) {
    (void)s;
    const u64 a0 = v[op->a].lo, a1 = v[op->a].hi, b0 = v[op->b].lo, b1 = v[op->b].hi;
    SetQ64(v, op->d, a0 > b0 ? a0 : b0, a1 > b1 ? a1 : b1);
    NEXT();
}
IH(H_VectorMinS64) {
    (void)s;
    const s64 a0 = static_cast<s64>(v[op->a].lo), a1 = static_cast<s64>(v[op->a].hi);
    const s64 b0 = static_cast<s64>(v[op->b].lo), b1 = static_cast<s64>(v[op->b].hi);
    SetQ64(v, op->d, static_cast<u64>(b0 > a0 ? a0 : b0), static_cast<u64>(b1 > a1 ? a1 : b1));
    NEXT();
}
IH(H_VectorMinU64) {
    (void)s;
    const u64 a0 = v[op->a].lo, a1 = v[op->a].hi, b0 = v[op->b].lo, b1 = v[op->b].hi;
    SetQ64(v, op->d, b0 > a0 ? a0 : b0, b1 > a1 ? a1 : b1);
    NEXT();
}
IH(H_VectorMultiply64) {
    (void)s;
    SetQ64(v, op->d, v[op->a].lo * v[op->b].lo, v[op->a].hi * v[op->b].hi);
    NEXT();
}

template<std::size_t esize>
inline V DupShift(int n) {
    if constexpr (esize == 8) {
        return vreinterpretq_u8_s8(vdupq_n_s8(static_cast<s8>(n)));
    } else if constexpr (esize == 16) {
        return vreinterpretq_u8_s16(vdupq_n_s16(static_cast<s16>(n)));
    } else if constexpr (esize == 32) {
        return vreinterpretq_u8_s32(vdupq_n_s32(n));
    } else {
        return vreinterpretq_u8_s64(vdupq_n_s64(n));
    }
}

#define VSHIFT_IMM(name, insn, esize, arr, sign)                                                                  \
    IH(H_##name) {                                                                                                \
        (void)s;                                                                                                  \
        V r;                                                                                                      \
        asm(insn " %0." arr ", %1." arr ", %2." arr : "=w"(r) : "w"(Q(v, op->a)), "w"(DupShift<esize>(sign op->e))); \
        SetQ(v, op->d, r);                                                                                        \
        NEXT();                                                                                                   \
    }
VSHIFT_IMM(VectorArithmeticShiftRight8, "sshl", 8, "16b", -)
VSHIFT_IMM(VectorArithmeticShiftRight16, "sshl", 16, "8h", -)
VSHIFT_IMM(VectorArithmeticShiftRight32, "sshl", 32, "4s", -)
VSHIFT_IMM(VectorArithmeticShiftRight64, "sshl", 64, "2d", -)
VSHIFT_IMM(VectorLogicalShiftRight8, "ushl", 8, "16b", -)
VSHIFT_IMM(VectorLogicalShiftRight16, "ushl", 16, "8h", -)
VSHIFT_IMM(VectorLogicalShiftRight32, "ushl", 32, "4s", -)
VSHIFT_IMM(VectorLogicalShiftRight64, "ushl", 64, "2d", -)
VSHIFT_IMM(VectorLogicalShiftLeft8, "ushl", 8, "16b", +)
VSHIFT_IMM(VectorLogicalShiftLeft16, "ushl", 16, "8h", +)
VSHIFT_IMM(VectorLogicalShiftLeft32, "ushl", 32, "4s", +)
VSHIFT_IMM(VectorLogicalShiftLeft64, "ushl", 64, "2d", +)
#undef VSHIFT_IMM

template<std::size_t esize, unsigned n>
IH_EXTERN(H_SQSHLU) {
    (void)s;
    V r = Q(v, op->a);
    if constexpr (esize == 8) {
        asm volatile("sqshlu %0.16b, %0.16b, %1" : "+w"(r) : "i"(n));
    } else if constexpr (esize == 16) {
        asm volatile("sqshlu %0.8h, %0.8h, %1" : "+w"(r) : "i"(n));
    } else if constexpr (esize == 32) {
        asm volatile("sqshlu %0.4s, %0.4s, %1" : "+w"(r) : "i"(n));
    } else {
        asm volatile("sqshlu %0.2d, %0.2d, %1" : "+w"(r) : "i"(n));
    }
    SetQ(v, op->d, r);
    NEXT();
}

template<std::size_t esize, std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeSQSHLUTable(std::index_sequence<I...>) {
    return {H_SQSHLU<esize, static_cast<unsigned>(I)>...};
}

template<unsigned n>
IH_EXTERN(H_EXT16) {
    (void)s;
    V r;
    asm("ext %0.16b, %1.16b, %2.16b, %3" : "=w"(r) : "w"(Q(v, op->a)), "w"(Q(v, op->b)), "i"(n));
    SetQ(v, op->d, r);
    NEXT();
}

template<unsigned n>
IH_EXTERN(H_EXT8) {
    (void)s;
    V r;
    asm("ext %0.8b, %1.8b, %2.8b, %3" : "=w"(r) : "w"(Q(v, op->a)), "w"(Q(v, op->b)), "i"(n));
    SetQ(v, op->d, r);
    NEXT();
}

template<unsigned n>
IH_EXTERN(H_Rotate) {
    (void)s;
    V r;
    const V x = Q(v, op->a);
    asm("ext %0.16b, %1.16b, %1.16b, %2" : "=w"(r) : "w"(x), "i"(n));
    SetQ(v, op->d, r);
    NEXT();
}

template<std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeExt16Table(std::index_sequence<I...>) {
    return {H_EXT16<static_cast<unsigned>(I)>...};
}
template<std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeExt8Table(std::index_sequence<I...>) {
    return {H_EXT8<static_cast<unsigned>(I)>...};
}
template<std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeRotateTable(std::index_sequence<I...>) {
    return {H_Rotate<static_cast<unsigned>(I)>...};
}

IH(H_VectorReduceAdd8) {
    (void)s;
    V r;
    asm("addv %b0, %1.16b" : "=w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}
IH(H_VectorReduceAdd16) {
    (void)s;
    V r;
    asm("addv %h0, %1.8h" : "=w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}
IH(H_VectorReduceAdd32) {
    (void)s;
    V r;
    asm("addv %s0, %1.4s" : "=w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}
IH(H_VectorReduceAdd64) {
    (void)s;
    V r;
    asm("addp %d0, %1.2d" : "=w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}

template<std::size_t esize>
IH_EXTERN(H_GetElement) {
    (void)s;
    u64 r = 0;
    std::memcpy(&r, reinterpret_cast<const u8*>(&v[op->a]) + op->e * (esize / 8), esize / 8);
    SetX(v, op->d, r);
    NEXT();
}

template<std::size_t esize>
IH_EXTERN(H_SetElement) {
    (void)s;
    Slot t = v[op->a];
    const u64 value = v[op->b].lo;
    std::memcpy(reinterpret_cast<u8*>(&t) + op->e * (esize / 8), &value, esize / 8);
    v[op->d] = t;
    NEXT();
}

template<std::size_t esize, bool lower>
IH_EXTERN(H_Broadcast) {
    (void)s;
    const u64 r = Replicate64<esize>(v[op->a].lo);
    SetQ64(v, op->d, r, lower ? 0 : r);
    NEXT();
}

IH(H_ZeroUpper) {
    (void)s;
    SetQ64(v, op->d, v[op->a].lo, 0);
    NEXT();
}

IH(H_ZeroVector) {
    (void)s;
    SetQ64(v, op->d, 0, 0);
    NEXT();
}

template<std::size_t table_size, bool zero_defaults>
IH_EXTERN(H_TableLookup128) {
    (void)s;
    const V indices = Q(v, op->b);
    V r;
    if constexpr (table_size == 1) {
        const V t0 = Q(v, op->c);
        if constexpr (zero_defaults) {
            r = vqtbl1q_u8(t0, indices);
        } else {
            r = vqtbx1q_u8(Q(v, op->a), t0, indices);
        }
    } else if constexpr (table_size == 2) {
        const uint8x16x2_t t{{Q(v, op->c), Q(v, op->e)}};
        if constexpr (zero_defaults) {
            r = vqtbl2q_u8(t, indices);
        } else {
            r = vqtbx2q_u8(Q(v, op->a), t, indices);
        }
    } else if constexpr (table_size == 3) {
        const uint8x16x3_t t{{Q(v, op->c), Q(v, op->e), Q(v, op[1].d)}};
        if constexpr (zero_defaults) {
            r = vqtbl3q_u8(t, indices);
        } else {
            r = vqtbx3q_u8(Q(v, op->a), t, indices);
        }
    } else {
        const uint8x16x4_t t{{Q(v, op->c), Q(v, op->e), Q(v, op[1].d), Q(v, op[1].a)}};
        if constexpr (zero_defaults) {
            r = vqtbl4q_u8(t, indices);
        } else {
            r = vqtbx4q_u8(Q(v, op->a), t, indices);
        }
    }
    SetQ(v, op->d, r);
    JUMP(op + 2);
}

template<std::size_t table_size, bool zero_defaults>
IH_EXTERN(H_TableLookup64) {
    (void)s;
    uint8x8_t indices = vcreate_u8(v[op->b].lo);
    uint8x8_t r;
    if constexpr (table_size == 1 || table_size == 3) {
        constexpr u8 limit = table_size == 1 ? 0x08 : 0x18;
        const uint8x8_t mask = vcge_s8(vreinterpret_s8_u8(indices), vdup_n_s8(static_cast<s8>(limit)));
        indices = vorr_u8(indices, mask);
    }
    if constexpr (table_size == 1) {
        const V t0 = vcombine_u8(vcreate_u8(v[op->c].lo), vcreate_u8(0));
        if constexpr (zero_defaults) {
            r = vqtbl1_u8(t0, indices);
        } else {
            r = vqtbx1_u8(vcreate_u8(v[op->a].lo), t0, indices);
        }
    } else {
        const V t0 = vcombine_u8(vcreate_u8(v[op->c].lo), vcreate_u8(v[op->e].lo));
        if constexpr (table_size == 2) {
            if constexpr (zero_defaults) {
                r = vqtbl1_u8(t0, indices);
            } else {
                r = vqtbx1_u8(vcreate_u8(v[op->a].lo), t0, indices);
            }
        } else {
            const V t1 = vcombine_u8(vcreate_u8(v[op[1].d].lo), vcreate_u8(table_size == 4 ? v[op[1].a].lo : 0));
            const uint8x16x2_t t{{t0, t1}};
            if constexpr (zero_defaults) {
                r = vqtbl2_u8(t, indices);
            } else {
                r = vqtbx2_u8(vcreate_u8(v[op->a].lo), t, indices);
            }
        }
    }
    SetX(v, op->d, vget_lane_u64(vreinterpret_u64_u8(r), 0));
    JUMP(op + 2);
}

template<Handler fn>
void VectorUnary(LowerContext& ctx, IR::Inst* inst) {
    LowerUnary(ctx, inst, fn);
}
template<Handler fn>
void VectorBinary(LowerContext& ctx, IR::Inst* inst) {
    LowerBinary(ctx, inst, fn);
}

template<Handler fn>
void LowerImmShift(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(1).IsImmediate());
    Op& op = LowerUnary(ctx, inst, fn);
    op.e = inst->GetArg(1).GetU8();
}

template<std::size_t esize>
void LowerSQSHLU(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeSQSHLUTable<esize>(std::make_index_sequence<esize>{});
    const std::size_t shift = inst->GetArg(1).GetU8();
    ASSERT(shift < table.size());
    LowerUnary(ctx, inst, table[shift]);
}

template<std::size_t esize>
void LowerGetElement(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(1).IsImmediate());
    Op& op = LowerUnary(ctx, inst, H_GetElement<esize>);
    op.e = inst->GetArg(1).GetU8();
}

template<std::size_t esize>
void LowerSetElement(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(1).IsImmediate());
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(H_SetElement<esize>);
    op.d = d;
    op.a = a;
    op.b = b;
    op.e = inst->GetArg(1).GetU8();
}

template<std::size_t esize, bool lower>
void LowerBroadcastElement(LowerContext& ctx, IR::Inst* inst) {
    Op& op = LowerUnary(ctx, inst, H_BroadcastElement<esize, lower>);
    op.e = inst->GetArg(1).GetU8();
}

void LowerExtract(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeExt16Table(std::make_index_sequence<16>{});
    const u8 position = inst->GetArg(2).GetU8();
    ASSERT(position % 8 == 0 && position / 8 < 16);
    LowerBinary(ctx, inst, table[position / 8]);
}

void LowerExtractLower(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeExt8Table(std::make_index_sequence<8>{});
    const u8 position = inst->GetArg(2).GetU8();
    ASSERT(position % 8 == 0 && position / 8 < 8);
    LowerBinary(ctx, inst, table[position / 8]);
}

void LowerRotateWholeVectorRight(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeRotateTable(std::make_index_sequence<16>{});
    const u8 shift_amount = inst->GetArg(1).GetU8();
    ASSERT(shift_amount % 8 == 0);
    LowerUnary(ctx, inst, table[(shift_amount % 128) / 8]);
}

template<Handler trn1, Handler trn2>
void LowerTranspose(LowerContext& ctx, IR::Inst* inst) {
    const bool part = inst->GetArg(2).GetU1();
    LowerBinary(ctx, inst, part ? trn2 : trn1);
}

void LowerVectorTable(LowerContext& ctx, IR::Inst* inst) {
    (void)ctx;
    ASSERT(inst->UseCount() == 1 && "Table cannot be used multiple times");
}

template<bool is_128>
void LowerTableLookup(LowerContext& ctx, IR::Inst* inst) {
    IR::Inst* const table = inst->GetArg(1).GetInst();
    ASSERT(table->GetOpcode() == Opcode::VectorTable);
    std::array<Off, 4> parts{};
    std::size_t table_size = 0;
    for (std::size_t j = 0; j < table->NumArgs(); j++) {
        const IR::Value part = table->GetArg(j);
        if (part.IsEmpty()) {
            continue;
        }
        ASSERT(table_size < 4);
        parts[table_size++] = ctx.ValueSlot(part);
    }
    ASSERT(table_size >= 1 && table_size <= 4);
    const bool zero_defaults = inst->GetArg(0).IsZero();

    static constexpr std::array<std::array<Handler, 2>, 4> handlers128{{
        {H_TableLookup128<1, false>, H_TableLookup128<1, true>},
        {H_TableLookup128<2, false>, H_TableLookup128<2, true>},
        {H_TableLookup128<3, false>, H_TableLookup128<3, true>},
        {H_TableLookup128<4, false>, H_TableLookup128<4, true>},
    }};
    static constexpr std::array<std::array<Handler, 2>, 4> handlers64{{
        {H_TableLookup64<1, false>, H_TableLookup64<1, true>},
        {H_TableLookup64<2, false>, H_TableLookup64<2, true>},
        {H_TableLookup64<3, false>, H_TableLookup64<3, true>},
        {H_TableLookup64<4, false>, H_TableLookup64<4, true>},
    }};

    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit((is_128 ? handlers128 : handlers64)[table_size - 1][zero_defaults ? 1 : 0]);
    op.d = d;
    op.a = a;
    op.b = b;
    op.c = parts[0];
    op.e = parts[1];
    Op& ext = ctx.Emit(nullptr);
    ext.d = parts[2];
    ext.a = parts[3];
}

void LowerZeroVector(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    ctx.Emit(H_ZeroVector).d = d;
}

}

void RegisterVector(LowerFn* t) {
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
#define REG2(name) REG(name, VectorBinary<H_##name>)
#define REG1(name) REG(name, VectorUnary<H_##name>)
#define REG2_BHS(name) REG2(name##8); REG2(name##16); REG2(name##32)
#define REG2_BHSD(name) REG2_BHS(name); REG2(name##64)
#define REG1_BHSD(name) REG1(name##8); REG1(name##16); REG1(name##32); REG1(name##64)

    REG(VectorGetElement8, LowerGetElement<8>);
    REG(VectorGetElement16, LowerGetElement<16>);
    REG(VectorGetElement32, LowerGetElement<32>);
    REG(VectorGetElement64, LowerGetElement<64>);
    REG(VectorSetElement8, LowerSetElement<8>);
    REG(VectorSetElement16, LowerSetElement<16>);
    REG(VectorSetElement32, LowerSetElement<32>);
    REG(VectorSetElement64, LowerSetElement<64>);

    REG1_BHSD(VectorAbs);
    REG2_BHSD(VectorAdd);
    REG2(VectorAnd);
    REG2(VectorAndNot);
    REG(VectorArithmeticShiftRight8, LowerImmShift<H_VectorArithmeticShiftRight8>);
    REG(VectorArithmeticShiftRight16, LowerImmShift<H_VectorArithmeticShiftRight16>);
    REG(VectorArithmeticShiftRight32, LowerImmShift<H_VectorArithmeticShiftRight32>);
    REG(VectorArithmeticShiftRight64, LowerImmShift<H_VectorArithmeticShiftRight64>);
    REG2_BHSD(VectorArithmeticVShift);

    REG(VectorBroadcastLower8, (VectorUnary<H_Broadcast<8, true>>));
    REG(VectorBroadcastLower16, (VectorUnary<H_Broadcast<16, true>>));
    REG(VectorBroadcastLower32, (VectorUnary<H_Broadcast<32, true>>));
    REG(VectorBroadcast8, (VectorUnary<H_Broadcast<8, false>>));
    REG(VectorBroadcast16, (VectorUnary<H_Broadcast<16, false>>));
    REG(VectorBroadcast32, (VectorUnary<H_Broadcast<32, false>>));
    REG(VectorBroadcast64, (VectorUnary<H_Broadcast<64, false>>));
    REG(VectorBroadcastElementLower8, (LowerBroadcastElement<8, true>));
    REG(VectorBroadcastElementLower16, (LowerBroadcastElement<16, true>));
    REG(VectorBroadcastElementLower32, (LowerBroadcastElement<32, true>));
    REG(VectorBroadcastElement8, (LowerBroadcastElement<8, false>));
    REG(VectorBroadcastElement16, (LowerBroadcastElement<16, false>));
    REG(VectorBroadcastElement32, (LowerBroadcastElement<32, false>));
    REG(VectorBroadcastElement64, (LowerBroadcastElement<64, false>));

    REG1(VectorCountLeadingZeros8);
    REG1(VectorCountLeadingZeros16);
    REG1(VectorCountLeadingZeros32);
    REG2_BHSD(VectorDeinterleaveEven);
    REG2_BHS(VectorDeinterleaveEvenLower);
    REG2_BHSD(VectorDeinterleaveOdd);
    REG2_BHS(VectorDeinterleaveOddLower);
    REG2(VectorEor);
    REG2_BHSD(VectorEqual);
    REG(VectorExtract, LowerExtract);
    REG(VectorExtractLower, LowerExtractLower);
    REG2_BHSD(VectorGreaterS);
    REG2_BHS(VectorHalvingAddS);
    REG2_BHS(VectorHalvingAddU);
    REG2_BHS(VectorHalvingSubS);
    REG2_BHS(VectorHalvingSubU);
    REG2_BHSD(VectorInterleaveLower);
    REG2_BHSD(VectorInterleaveUpper);
    REG(VectorLogicalShiftLeft8, LowerImmShift<H_VectorLogicalShiftLeft8>);
    REG(VectorLogicalShiftLeft16, LowerImmShift<H_VectorLogicalShiftLeft16>);
    REG(VectorLogicalShiftLeft32, LowerImmShift<H_VectorLogicalShiftLeft32>);
    REG(VectorLogicalShiftLeft64, LowerImmShift<H_VectorLogicalShiftLeft64>);
    REG(VectorLogicalShiftRight8, LowerImmShift<H_VectorLogicalShiftRight8>);
    REG(VectorLogicalShiftRight16, LowerImmShift<H_VectorLogicalShiftRight16>);
    REG(VectorLogicalShiftRight32, LowerImmShift<H_VectorLogicalShiftRight32>);
    REG(VectorLogicalShiftRight64, LowerImmShift<H_VectorLogicalShiftRight64>);
    REG2_BHSD(VectorLogicalVShift);
    REG2_BHSD(VectorMaxS);
    REG2_BHSD(VectorMaxU);
    REG2_BHSD(VectorMinS);
    REG2_BHSD(VectorMinU);
    REG2_BHSD(VectorMultiply);
    REG2_BHS(VectorMultiplySignedWiden);
    REG2_BHS(VectorMultiplyUnsignedWiden);
    REG1(VectorNarrow16);
    REG1(VectorNarrow32);
    REG1(VectorNarrow64);
    REG1(VectorNot);
    REG2(VectorOr);
    REG2_BHS(VectorPairedAddLower);
    REG1(VectorPairedAddSignedWiden8);
    REG1(VectorPairedAddSignedWiden16);
    REG1(VectorPairedAddSignedWiden32);
    REG1(VectorPairedAddUnsignedWiden8);
    REG1(VectorPairedAddUnsignedWiden16);
    REG1(VectorPairedAddUnsignedWiden32);
    REG2_BHSD(VectorPairedAdd);
    REG2_BHS(VectorPairedMaxS);
    REG2_BHS(VectorPairedMaxU);
    REG2_BHS(VectorPairedMinS);
    REG2_BHS(VectorPairedMinU);
    REG2_BHS(VectorPairedMaxLowerS);
    REG2_BHS(VectorPairedMaxLowerU);
    REG2_BHS(VectorPairedMinLowerS);
    REG2_BHS(VectorPairedMinLowerU);
    REG2(VectorPolynomialMultiply8);
    REG2(VectorPolynomialMultiplyLong8);
    REG2(VectorPolynomialMultiplyLong64);
    REG1(VectorPopulationCount);
    REG1(VectorReverseBits);
    REG1(VectorReverseElementsInHalfGroups8);
    REG1(VectorReverseElementsInWordGroups8);
    REG1(VectorReverseElementsInWordGroups16);
    REG1(VectorReverseElementsInLongGroups8);
    REG1(VectorReverseElementsInLongGroups16);
    REG1(VectorReverseElementsInLongGroups32);
    REG1(VectorReduceAdd8);
    REG1(VectorReduceAdd16);
    REG1(VectorReduceAdd32);
    REG1(VectorReduceAdd64);
    REG(VectorRotateWholeVectorRight, LowerRotateWholeVectorRight);
    REG2_BHS(VectorRoundingHalvingAddS);
    REG2_BHS(VectorRoundingHalvingAddU);
    REG2_BHSD(VectorRoundingShiftLeftS);
    REG2_BHSD(VectorRoundingShiftLeftU);
    REG1(VectorSignExtend8);
    REG1(VectorSignExtend16);
    REG1(VectorSignExtend32);
    REG2_BHS(VectorSignedAbsoluteDifference);
    REG1_BHSD(VectorSignedSaturatedAbs);
    REG2_BHSD(VectorSignedSaturatedAccumulateUnsigned);
    REG2(VectorSignedSaturatedDoublingMultiplyHigh16);
    REG2(VectorSignedSaturatedDoublingMultiplyHigh32);
    REG2(VectorSignedSaturatedDoublingMultiplyHighRounding16);
    REG2(VectorSignedSaturatedDoublingMultiplyHighRounding32);
    REG2(VectorSignedSaturatedDoublingMultiplyLong16);
    REG2(VectorSignedSaturatedDoublingMultiplyLong32);
    REG1(VectorSignedSaturatedNarrowToSigned16);
    REG1(VectorSignedSaturatedNarrowToSigned32);
    REG1(VectorSignedSaturatedNarrowToSigned64);
    REG1(VectorSignedSaturatedNarrowToUnsigned16);
    REG1(VectorSignedSaturatedNarrowToUnsigned32);
    REG1(VectorSignedSaturatedNarrowToUnsigned64);
    REG1_BHSD(VectorSignedSaturatedNeg);
    REG2_BHSD(VectorSignedSaturatedShiftLeft);
    REG(VectorSignedSaturatedShiftLeftUnsigned8, LowerSQSHLU<8>);
    REG(VectorSignedSaturatedShiftLeftUnsigned16, LowerSQSHLU<16>);
    REG(VectorSignedSaturatedShiftLeftUnsigned32, LowerSQSHLU<32>);
    REG(VectorSignedSaturatedShiftLeftUnsigned64, LowerSQSHLU<64>);
    REG2_BHSD(VectorSub);
    REG(VectorTable, LowerVectorTable);
    REG(VectorTableLookup64, LowerTableLookup<false>);
    REG(VectorTableLookup128, LowerTableLookup<true>);
    REG(VectorTranspose8, (LowerTranspose<H_VectorTranspose1_8, H_VectorTranspose2_8>));
    REG(VectorTranspose16, (LowerTranspose<H_VectorTranspose1_16, H_VectorTranspose2_16>));
    REG(VectorTranspose32, (LowerTranspose<H_VectorTranspose1_32, H_VectorTranspose2_32>));
    REG(VectorTranspose64, (LowerTranspose<H_VectorTranspose1_64, H_VectorTranspose2_64>));
    REG2_BHS(VectorUnsignedAbsoluteDifference);
    REG1(VectorUnsignedRecipEstimate);
    REG1(VectorUnsignedRecipSqrtEstimate);
    REG2_BHSD(VectorUnsignedSaturatedAccumulateSigned);
    REG1(VectorUnsignedSaturatedNarrow16);
    REG1(VectorUnsignedSaturatedNarrow32);
    REG1(VectorUnsignedSaturatedNarrow64);
    REG2_BHSD(VectorUnsignedSaturatedShiftLeft);
    REG1(VectorZeroExtend8);
    REG1(VectorZeroExtend16);
    REG1(VectorZeroExtend32);
    REG(VectorZeroExtend64, VectorUnary<H_ZeroUpper>);
    REG(VectorZeroUpper, VectorUnary<H_ZeroUpper>);
    REG(ZeroVector, LowerZeroVector);
    REG2_BHSD(VectorSignedSaturatedAdd);
    REG2_BHSD(VectorSignedSaturatedSub);
    REG2_BHSD(VectorUnsignedSaturatedAdd);
    REG2_BHSD(VectorUnsignedSaturatedSub);

#undef REG1_BHSD
#undef REG2_BHSD
#undef REG2_BHS
#undef REG1
#undef REG2
#undef REG
}

Handler BroadcastElement32() {
    return H_BroadcastElement<32, false>;
}

}
