// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <type_traits>
#include <utility>

#include "dynarmic/backend/interp/h_broadcast.h"
#include "dynarmic/backend/interp/h_register.h"
#include "dynarmic/backend/interp/lower.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/common/fp/fpsr.h"
#include "dynarmic/common/fp/op/FPRoundInt.h"
#include "dynarmic/common/fp/rounding_mode.h"
#include "dynarmic/frontend/A64/a64_location_descriptor.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;
using FP::RoundingMode;

inline void EnterFPCR(const Op* op) {
    FPCRSwitch::Enter(op->imm);
}

inline void LeaveFPCR(const Op* op) {
    FPCRSwitch::Leave(op->imm);
}

#define VFP_UNARY(name, insn, arr)                                     \
    IH_R(H_##name) {                                                     \
        R_OP;                                                                           \
        (void)s;                                                       \
        const uint8x16_t a = Q(v, op->a);                              \
        uint8x16_t r;                                                  \
        if constexpr (std::is_same_v<RecT, Op>) EnterFPCR(op);                                                 \
        asm volatile(insn " %0." arr ", %1." arr : "=w"(r) : "w"(a));  \
        if constexpr (std::is_same_v<RecT, Op>) LeaveFPCR(op);                                                 \
        SetQ(v, op->d, r);                                             \
        NEXT();                                                        \
    }                                                                                   \
    constexpr Handler H_##name = H_##name##_T<Op>;                                      \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABCNoImm), true);

#define VFP_BINARY(name, insn, arr)                                                     \
    IH_R(H_##name) {                                                                      \
        R_OP;                                                                           \
        (void)s;                                                                        \
        const uint8x16_t a = Q(v, op->a);                                               \
        const uint8x16_t b = Q(v, op->b);                                               \
        uint8x16_t r;                                                                   \
        if constexpr (std::is_same_v<RecT, Op>) EnterFPCR(op);                                                                  \
        asm volatile(insn " %0." arr ", %1." arr ", %2." arr : "=w"(r) : "w"(a), "w"(b)); \
        if constexpr (std::is_same_v<RecT, Op>) LeaveFPCR(op);                                                                  \
        SetQ(v, op->d, r);                                                              \
        NEXT();                                                                         \
    }                                                                                   \
    constexpr Handler H_##name = H_##name##_T<Op>;                                      \
    [[maybe_unused]] const bool compact_##name = (RegisterCompactForm(H_##name, H_##name##_T<OpC>, CompactLayout::DABCNoImm), true);

VFP_UNARY(FPVectorAbs32, "fabs", "4s")
VFP_UNARY(FPVectorAbs64, "fabs", "2d")
VFP_UNARY(FPVectorNeg32, "fneg", "4s")
VFP_UNARY(FPVectorNeg64, "fneg", "2d")
VFP_UNARY(FPVectorRecipEstimate32, "frecpe", "4s")
VFP_UNARY(FPVectorRecipEstimate64, "frecpe", "2d")
VFP_UNARY(FPVectorRSqrtEstimate32, "frsqrte", "4s")
VFP_UNARY(FPVectorRSqrtEstimate64, "frsqrte", "2d")
VFP_UNARY(FPVectorSqrt32, "fsqrt", "4s")
VFP_UNARY(FPVectorSqrt64, "fsqrt", "2d")
VFP_UNARY(FRINTN32, "frintn", "4s")
VFP_UNARY(FRINTP32, "frintp", "4s")
VFP_UNARY(FRINTM32, "frintm", "4s")
VFP_UNARY(FRINTZ32, "frintz", "4s")
VFP_UNARY(FRINTA32, "frinta", "4s")
VFP_UNARY(FRINTX32, "frintx", "4s")
VFP_UNARY(FRINTN64, "frintn", "2d")
VFP_UNARY(FRINTP64, "frintp", "2d")
VFP_UNARY(FRINTM64, "frintm", "2d")
VFP_UNARY(FRINTZ64, "frintz", "2d")
VFP_UNARY(FRINTA64, "frinta", "2d")
VFP_UNARY(FRINTX64, "frintx", "2d")
VFP_UNARY(FCVTNS32, "fcvtns", "4s")
VFP_UNARY(FCVTPS32, "fcvtps", "4s")
VFP_UNARY(FCVTMS32, "fcvtms", "4s")
VFP_UNARY(FCVTAS32, "fcvtas", "4s")
VFP_UNARY(FCVTNU32, "fcvtnu", "4s")
VFP_UNARY(FCVTPU32, "fcvtpu", "4s")
VFP_UNARY(FCVTMU32, "fcvtmu", "4s")
VFP_UNARY(FCVTAU32, "fcvtau", "4s")
VFP_UNARY(FCVTNS64, "fcvtns", "2d")
VFP_UNARY(FCVTPS64, "fcvtps", "2d")
VFP_UNARY(FCVTMS64, "fcvtms", "2d")
VFP_UNARY(FCVTAS64, "fcvtas", "2d")
VFP_UNARY(FCVTNU64, "fcvtnu", "2d")
VFP_UNARY(FCVTPU64, "fcvtpu", "2d")
VFP_UNARY(FCVTMU64, "fcvtmu", "2d")
VFP_UNARY(FCVTAU64, "fcvtau", "2d")

VFP_BINARY(FPVectorAdd32, "fadd", "4s")
VFP_BINARY(FPVectorAdd64, "fadd", "2d")
VFP_BINARY(FPVectorSub32, "fsub", "4s")
VFP_BINARY(FPVectorSub64, "fsub", "2d")
VFP_BINARY(FPVectorMul32, "fmul", "4s")
VFP_BINARY(FPVectorMul64, "fmul", "2d")
VFP_BINARY(FPVectorDiv32, "fdiv", "4s")
VFP_BINARY(FPVectorDiv64, "fdiv", "2d")
VFP_BINARY(FPVectorMulX32, "fmulx", "4s")
VFP_BINARY(FPVectorMulX64, "fmulx", "2d")
VFP_BINARY(FPVectorMax32, "fmax", "4s")
VFP_BINARY(FPVectorMax64, "fmax", "2d")
VFP_BINARY(FPVectorMin32, "fmin", "4s")
VFP_BINARY(FPVectorMin64, "fmin", "2d")
VFP_BINARY(FPVectorMaxNumeric32, "fmaxnm", "4s")
VFP_BINARY(FPVectorMaxNumeric64, "fmaxnm", "2d")
VFP_BINARY(FPVectorMinNumeric32, "fminnm", "4s")
VFP_BINARY(FPVectorMinNumeric64, "fminnm", "2d")
VFP_BINARY(FPVectorEqual32, "fcmeq", "4s")
VFP_BINARY(FPVectorEqual64, "fcmeq", "2d")
VFP_BINARY(FPVectorGreater32, "fcmgt", "4s")
VFP_BINARY(FPVectorGreater64, "fcmgt", "2d")
VFP_BINARY(FPVectorGreaterEqual32, "fcmge", "4s")
VFP_BINARY(FPVectorGreaterEqual64, "fcmge", "2d")
VFP_BINARY(FPVectorPairedAdd32, "faddp", "4s")
VFP_BINARY(FPVectorPairedAdd64, "faddp", "2d")
VFP_BINARY(FPVectorRecipStepFused32, "frecps", "4s")
VFP_BINARY(FPVectorRecipStepFused64, "frecps", "2d")
VFP_BINARY(FPVectorRSqrtStepFused32, "frsqrts", "4s")
VFP_BINARY(FPVectorRSqrtStepFused64, "frsqrts", "2d")

#undef VFP_UNARY
#undef VFP_BINARY

template<Handler kNext = nullptr>
static void H_FPVectorMulAdd32_C(const Op* op, Frame v, State* s, u64 pacc) INTERP_CC {
    (void)s;
    uint8x16_t r = Q(v, op->a);
    const uint8x16_t b = Q(v, op->b);
    const uint8x16_t c = Q(v, op->c);
    EnterFPCR(op);
    asm volatile("fmla %0.4s, %1.4s, %2.4s" : "+w"(r) : "w"(b), "w"(c));
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}
constexpr Handler H_FPVectorMulAdd32 = H_FPVectorMulAdd32_C<>;

IH(H_FPVectorMulAdd64) {
    (void)s;
    uint8x16_t r = Q(v, op->a);
    const uint8x16_t b = Q(v, op->b);
    const uint8x16_t c = Q(v, op->c);
    EnterFPCR(op);
    asm volatile("fmla %0.2d, %1.2d, %2.2d" : "+w"(r) : "w"(b), "w"(c));
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_FPVectorPairedAddLower32) {
    (void)s;
    const uint8x16_t a = Q(v, op->a);
    const uint8x16_t b = Q(v, op->b);
    uint8x16_t r, t, z;
    EnterFPCR(op);
    asm volatile(
        "zip1 %1.2d, %3.2d, %4.2d\n\t"
        "movi %d2, #0\n\t"
        "faddp %0.4s, %1.4s, %2.4s"
        : "=w"(r), "=&w"(t), "=&w"(z)
        : "w"(a), "w"(b));
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_FPVectorPairedAddLower64) {
    (void)s;
    const uint8x16_t a = Q(v, op->a);
    const uint8x16_t b = Q(v, op->b);
    uint8x16_t r, t;
    EnterFPCR(op);
    asm volatile(
        "zip1 %1.2d, %2.2d, %3.2d\n\t"
        "faddp %d0, %1.2d"
        : "=w"(r), "=&w"(t)
        : "w"(a), "w"(b));
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_FPVectorAbs16) {
    (void)s;
    SetQ(v, op->d, vreinterpretq_u8_u16(vandq_u16(vreinterpretq_u16_u8(Q(v, op->a)), vdupq_n_u16(0x7fff))));
    NEXT();
}

IH(H_FPVectorFromHalf32) {
    (void)s;
    const uint8x16_t a = Q(v, op->a);
    uint8x16_t r;
    EnterFPCR(op);
    asm volatile("fcvtl %0.4s, %1.4h" : "=w"(r) : "w"(a));
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_FPVectorToHalf32) {
    (void)s;
    const uint8x16_t a = Q(v, op->a);
    uint8x16_t r;
    EnterFPCR(op);
    asm volatile("fcvtn %0.4h, %1.4s" : "=w"(r) : "w"(a));
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

template<bool is_signed, std::size_t size, unsigned fbits>
IH_EXTERN(H_VFromFixed) {
    (void)s;
    const uint8x16_t a = Q(v, op->a);
    uint8x16_t r;
    EnterFPCR(op);
    if constexpr (size == 32) {
        if constexpr (fbits == 0) {
            if constexpr (is_signed) {
                asm volatile("scvtf %0.4s, %1.4s" : "=w"(r) : "w"(a));
            } else {
                asm volatile("ucvtf %0.4s, %1.4s" : "=w"(r) : "w"(a));
            }
        } else {
            if constexpr (is_signed) {
                asm volatile("scvtf %0.4s, %1.4s, %2" : "=w"(r) : "w"(a), "i"(fbits));
            } else {
                asm volatile("ucvtf %0.4s, %1.4s, %2" : "=w"(r) : "w"(a), "i"(fbits));
            }
        }
    } else {
        if constexpr (fbits == 0) {
            if constexpr (is_signed) {
                asm volatile("scvtf %0.2d, %1.2d" : "=w"(r) : "w"(a));
            } else {
                asm volatile("ucvtf %0.2d, %1.2d" : "=w"(r) : "w"(a));
            }
        } else {
            if constexpr (is_signed) {
                asm volatile("scvtf %0.2d, %1.2d, %2" : "=w"(r) : "w"(a), "i"(fbits));
            } else {
                asm volatile("ucvtf %0.2d, %1.2d, %2" : "=w"(r) : "w"(a), "i"(fbits));
            }
        }
    }
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

template<bool is_signed, std::size_t size, unsigned fbits>
IH_EXTERN(H_VToFixedZ) {
    (void)s;
    const uint8x16_t a = Q(v, op->a);
    uint8x16_t r;
    EnterFPCR(op);
    if constexpr (size == 32) {
        if constexpr (fbits == 0) {
            if constexpr (is_signed) {
                asm volatile("fcvtzs %0.4s, %1.4s" : "=w"(r) : "w"(a));
            } else {
                asm volatile("fcvtzu %0.4s, %1.4s" : "=w"(r) : "w"(a));
            }
        } else {
            if constexpr (is_signed) {
                asm volatile("fcvtzs %0.4s, %1.4s, %2" : "=w"(r) : "w"(a), "i"(fbits));
            } else {
                asm volatile("fcvtzu %0.4s, %1.4s, %2" : "=w"(r) : "w"(a), "i"(fbits));
            }
        }
    } else {
        if constexpr (fbits == 0) {
            if constexpr (is_signed) {
                asm volatile("fcvtzs %0.2d, %1.2d" : "=w"(r) : "w"(a));
            } else {
                asm volatile("fcvtzu %0.2d, %1.2d" : "=w"(r) : "w"(a));
            }
        } else {
            if constexpr (is_signed) {
                asm volatile("fcvtzs %0.2d, %1.2d, %2" : "=w"(r) : "w"(a), "i"(fbits));
            } else {
                asm volatile("fcvtzu %0.2d, %1.2d, %2" : "=w"(r) : "w"(a), "i"(fbits));
            }
        }
    }
    LeaveFPCR(op);
    SetQ(v, op->d, r);
    NEXT();
}

template<bool is_signed, std::size_t size, std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeFromFixedTable(std::index_sequence<I...>) {
    return {H_VFromFixed<is_signed, size, static_cast<unsigned>(I)>...};
}

template<bool is_signed, std::size_t size, std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeToFixedTable(std::index_sequence<I...>) {
    return {H_VToFixedZ<is_signed, size, static_cast<unsigned>(I)>...};
}

template<RoundingMode rounding_mode, bool exact>
IH_EXTERN(H_FPVectorRoundInt16) {
    SpillFPSR(s);
    alignas(16) std::array<u16, 8> input;
    alignas(16) std::array<u16, 8> output;
    std::memcpy(input.data(), &v[op->a], 16);
    const FP::FPCR fpcr{static_cast<u32>(op->imm >> 32)};
    FP::FPSR& fpsr = *reinterpret_cast<FP::FPSR*>(&s->fpsr);
    for (std::size_t i = 0; i < output.size(); ++i) {
        output[i] = u16(FP::FPRoundInt<u16>(input[i], fpcr, rounding_mode, exact, fpsr));
    }
    std::memcpy(&v[op->d], output.data(), 16);
    WriteHostFPSR(0);
    NEXT();
}

FP::FPCR BlockFPCR(LowerContext& ctx) {
    return ctx.BlockFPCR();
}

FP::FPCR OperationFPCR(LowerContext& ctx, bool fpcr_controlled) {
    const FP::FPCR fpcr = BlockFPCR(ctx);
    return fpcr_controlled ? fpcr : fpcr.ASIMDStandardValue();
}

bool FPCRControlled(IR::Inst* inst, std::size_t index) {
    if (index >= inst->NumArgs()) {
        return true;
    }
    const IR::Value arg = inst->GetArg(index);
    return arg.IsEmpty() || arg.GetU1();
}

void SetFPCRSwitch(LowerContext& ctx, Op& op, bool fpcr_controlled) {
    op.imm = 0;
    if (const FP::FPCR wanted = OperationFPCR(ctx, fpcr_controlled); wanted != BlockFPCR(ctx)) {
        ctx.SwitchFPCR(wanted);
    }
}

template<Handler fn>
void Unary(LowerContext& ctx, IR::Inst* inst) {
    Op& op = LowerUnary(ctx, inst, fn);
    op.imm = 0;
}

void LowerUnaryF(LowerContext& ctx, IR::Inst* inst, Handler fn, std::size_t fpcr_index) {
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    SetFPCRSwitch(ctx, op, FPCRControlled(inst, fpcr_index));
}

template<Handler fn, std::size_t fpcr_index = 1>
void UnaryF(LowerContext& ctx, IR::Inst* inst) {
    LowerUnaryF(ctx, inst, fn, fpcr_index);
}

template<Handler fn>
void BinaryF(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    SetFPCRSwitch(ctx, op, FPCRControlled(inst, 2));
}

template<Handler fn>
void TernaryF(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off c = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    op.c = c;
    SetFPCRSwitch(ctx, op, FPCRControlled(inst, 3));
}

template<Handler fn>
void LowerHalfConversion(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(static_cast<RoundingMode>(inst->GetArg(1).GetU8()) == RoundingMode::ToNearest_TieEven);
    LowerUnaryF(ctx, inst, fn, 2);
}

template<bool is_signed, std::size_t size>
void LowerFromFixed(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeFromFixedTable<is_signed, size>(std::make_index_sequence<size + 1>{});
    const std::size_t fbits = inst->GetArg(1).GetU8();
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(2).GetU8());
    const bool fpcr_controlled = inst->GetArg(3).GetU1();
    ASSERT(rounding_mode == OperationFPCR(ctx, fpcr_controlled).RMode());
    ASSERT(fbits < table.size());
    LowerUnaryF(ctx, inst, table[fbits], 3);
}

template<bool is_signed, std::size_t size>
void LowerToFixed(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeToFixedTable<is_signed, size>(std::make_index_sequence<size + 1>{});
    const std::size_t fbits = inst->GetArg(1).GetU8();
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(2).GetU8());
    Handler fn = nullptr;
    if (rounding_mode == RoundingMode::TowardsZero) {
        ASSERT(fbits < table.size());
        fn = table[fbits];
    } else {
        ASSERT(fbits == 0);
        constexpr bool s32 = size == 32;
        switch (rounding_mode) {
        case RoundingMode::ToNearest_TieEven:
            fn = is_signed ? (s32 ? H_FCVTNS32 : H_FCVTNS64) : (s32 ? H_FCVTNU32 : H_FCVTNU64);
            break;
        case RoundingMode::TowardsPlusInfinity:
            fn = is_signed ? (s32 ? H_FCVTPS32 : H_FCVTPS64) : (s32 ? H_FCVTPU32 : H_FCVTPU64);
            break;
        case RoundingMode::TowardsMinusInfinity:
            fn = is_signed ? (s32 ? H_FCVTMS32 : H_FCVTMS64) : (s32 ? H_FCVTMU32 : H_FCVTMU64);
            break;
        case RoundingMode::ToNearest_TieAwayFromZero:
            fn = is_signed ? (s32 ? H_FCVTAS32 : H_FCVTAS64) : (s32 ? H_FCVTAU32 : H_FCVTAU64);
            break;
        default:
            UNREACHABLE();
        }
    }
    LowerUnaryF(ctx, inst, fn, 3);
}

template<Handler n, Handler p, Handler m, Handler z, Handler a, Handler x>
void LowerRoundInt(LowerContext& ctx, IR::Inst* inst) {
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(1).GetU8());
    const bool exact = inst->GetArg(2).GetU1();
    const bool fpcr_controlled = inst->GetArg(3).GetU1();
    Handler fn = nullptr;
    if (exact) {
        ASSERT(OperationFPCR(ctx, fpcr_controlled).RMode() == rounding_mode);
        fn = x;
    } else {
        switch (rounding_mode) {
        case RoundingMode::ToNearest_TieEven:
            fn = n;
            break;
        case RoundingMode::TowardsPlusInfinity:
            fn = p;
            break;
        case RoundingMode::TowardsMinusInfinity:
            fn = m;
            break;
        case RoundingMode::TowardsZero:
            fn = z;
            break;
        case RoundingMode::ToNearest_TieAwayFromZero:
            fn = a;
            break;
        default:
            UNREACHABLE();
        }
    }
    LowerUnaryF(ctx, inst, fn, 3);
}

template<RoundingMode rm>
Handler RoundInt16Handler(bool exact) {
    return exact ? H_FPVectorRoundInt16<rm, true> : H_FPVectorRoundInt16<rm, false>;
}

void LowerRoundInt16(LowerContext& ctx, IR::Inst* inst) {
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(1).GetU8());
    const bool exact = inst->GetArg(2).GetU1();
    const bool fpcr_controlled = inst->GetArg(3).GetU1();
    Handler fn = nullptr;
    switch (rounding_mode) {
    case RoundingMode::ToNearest_TieEven:
        fn = RoundInt16Handler<RoundingMode::ToNearest_TieEven>(exact);
        break;
    case RoundingMode::TowardsPlusInfinity:
        fn = RoundInt16Handler<RoundingMode::TowardsPlusInfinity>(exact);
        break;
    case RoundingMode::TowardsMinusInfinity:
        fn = RoundInt16Handler<RoundingMode::TowardsMinusInfinity>(exact);
        break;
    case RoundingMode::TowardsZero:
        fn = RoundInt16Handler<RoundingMode::TowardsZero>(exact);
        break;
    case RoundingMode::ToNearest_TieAwayFromZero:
        fn = RoundInt16Handler<RoundingMode::ToNearest_TieAwayFromZero>(exact);
        break;
    default:
        UNREACHABLE();
    }
    Op& op = LowerUnary(ctx, inst, fn);
    op.imm = u64(OperationFPCR(ctx, fpcr_controlled).Value()) << 32;
}

}

void RegisterVectorFloatingPoint(LowerFn* t) {
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(FPVectorAbs16, Unary<H_FPVectorAbs16>);
    REG(FPVectorAbs32, UnaryF<H_FPVectorAbs32>);
    REG(FPVectorAbs64, UnaryF<H_FPVectorAbs64>);
    REG(FPVectorAdd32, BinaryF<H_FPVectorAdd32>);
    REG(FPVectorAdd64, BinaryF<H_FPVectorAdd64>);
    REG(FPVectorDiv32, BinaryF<H_FPVectorDiv32>);
    REG(FPVectorDiv64, BinaryF<H_FPVectorDiv64>);
    REG(FPVectorEqual32, BinaryF<H_FPVectorEqual32>);
    REG(FPVectorEqual64, BinaryF<H_FPVectorEqual64>);
    REG(FPVectorFromHalf32, LowerHalfConversion<H_FPVectorFromHalf32>);
    REG(FPVectorFromSignedFixed32, (LowerFromFixed<true, 32>));
    REG(FPVectorFromSignedFixed64, (LowerFromFixed<true, 64>));
    REG(FPVectorFromUnsignedFixed32, (LowerFromFixed<false, 32>));
    REG(FPVectorFromUnsignedFixed64, (LowerFromFixed<false, 64>));
    REG(FPVectorGreater32, BinaryF<H_FPVectorGreater32>);
    REG(FPVectorGreater64, BinaryF<H_FPVectorGreater64>);
    REG(FPVectorGreaterEqual32, BinaryF<H_FPVectorGreaterEqual32>);
    REG(FPVectorGreaterEqual64, BinaryF<H_FPVectorGreaterEqual64>);
    REG(FPVectorMax32, BinaryF<H_FPVectorMax32>);
    REG(FPVectorMax64, BinaryF<H_FPVectorMax64>);
    REG(FPVectorMaxNumeric32, BinaryF<H_FPVectorMaxNumeric32>);
    REG(FPVectorMaxNumeric64, BinaryF<H_FPVectorMaxNumeric64>);
    REG(FPVectorMin32, BinaryF<H_FPVectorMin32>);
    REG(FPVectorMin64, BinaryF<H_FPVectorMin64>);
    REG(FPVectorMinNumeric32, BinaryF<H_FPVectorMinNumeric32>);
    REG(FPVectorMinNumeric64, BinaryF<H_FPVectorMinNumeric64>);
    REG(FPVectorMul32, BinaryF<H_FPVectorMul32>);
    REG(FPVectorMul64, BinaryF<H_FPVectorMul64>);
    REG(FPVectorMulAdd32, TernaryF<H_FPVectorMulAdd32>);
    REG(FPVectorMulAdd64, TernaryF<H_FPVectorMulAdd64>);
    REG(FPVectorMulX32, BinaryF<H_FPVectorMulX32>);
    REG(FPVectorMulX64, BinaryF<H_FPVectorMulX64>);
    REG(FPVectorNeg32, UnaryF<H_FPVectorNeg32>);
    REG(FPVectorNeg64, UnaryF<H_FPVectorNeg64>);
    REG(FPVectorPairedAdd32, BinaryF<H_FPVectorPairedAdd32>);
    REG(FPVectorPairedAdd64, BinaryF<H_FPVectorPairedAdd64>);
    REG(FPVectorPairedAddLower32, BinaryF<H_FPVectorPairedAddLower32>);
    REG(FPVectorPairedAddLower64, BinaryF<H_FPVectorPairedAddLower64>);
    REG(FPVectorRecipEstimate32, UnaryF<H_FPVectorRecipEstimate32>);
    REG(FPVectorRecipEstimate64, UnaryF<H_FPVectorRecipEstimate64>);
    REG(FPVectorRecipStepFused32, BinaryF<H_FPVectorRecipStepFused32>);
    REG(FPVectorRecipStepFused64, BinaryF<H_FPVectorRecipStepFused64>);
    REG(FPVectorRoundInt16, LowerRoundInt16);
    REG(FPVectorRoundInt32, (LowerRoundInt<H_FRINTN32, H_FRINTP32, H_FRINTM32, H_FRINTZ32, H_FRINTA32, H_FRINTX32>));
    REG(FPVectorRoundInt64, (LowerRoundInt<H_FRINTN64, H_FRINTP64, H_FRINTM64, H_FRINTZ64, H_FRINTA64, H_FRINTX64>));
    REG(FPVectorRSqrtEstimate32, UnaryF<H_FPVectorRSqrtEstimate32>);
    REG(FPVectorRSqrtEstimate64, UnaryF<H_FPVectorRSqrtEstimate64>);
    REG(FPVectorRSqrtStepFused32, BinaryF<H_FPVectorRSqrtStepFused32>);
    REG(FPVectorRSqrtStepFused64, BinaryF<H_FPVectorRSqrtStepFused64>);
    REG(FPVectorSqrt32, UnaryF<H_FPVectorSqrt32>);
    REG(FPVectorSqrt64, UnaryF<H_FPVectorSqrt64>);
    REG(FPVectorSub32, BinaryF<H_FPVectorSub32>);
    REG(FPVectorSub64, BinaryF<H_FPVectorSub64>);
    REG(FPVectorToHalf32, LowerHalfConversion<H_FPVectorToHalf32>);
    REG(FPVectorToSignedFixed32, (LowerToFixed<true, 32>));
    REG(FPVectorToSignedFixed64, (LowerToFixed<true, 64>));
    REG(FPVectorToUnsignedFixed32, (LowerToFixed<false, 32>));
    REG(FPVectorToUnsignedFixed64, (LowerToFixed<false, 64>));
#undef REG
}

void AddVectorFPFusedPairs(AddFused add) {
    constexpr Handler mul = H_FPVectorMul32_T<OpC, false>;
    constexpr Handler addv = H_FPVectorAdd32_T<OpC, false>;
    constexpr Handler subv = H_FPVectorSub32_T<OpC, false>;
    constexpr Handler neg = H_FPVectorNeg32_T<OpC, false>;
    constexpr Handler fma = H_FPVectorMulAdd32;
    add(addv, sizeof(OpC), addv, H_FPVectorAdd32_T<OpC, false, addv>);
    add(subv, sizeof(OpC), subv, H_FPVectorSub32_T<OpC, false, subv>);
    add(mul, sizeof(OpC), fma, H_FPVectorMul32_T<OpC, false, fma>);
    add(mul, sizeof(OpC), mul, H_FPVectorMul32_T<OpC, false, mul>);
    add(mul, sizeof(OpC), neg, H_FPVectorMul32_T<OpC, false, neg>);
    add(mul, sizeof(OpC), addv, H_FPVectorMul32_T<OpC, false, addv>);
    add(mul, sizeof(OpC), subv, H_FPVectorMul32_T<OpC, false, subv>);
    add(neg, sizeof(OpC), fma, H_FPVectorNeg32_T<OpC, false, fma>);
    add(fma, sizeof(Op), fma, H_FPVectorMulAdd32_C<fma>);
    add(fma, sizeof(Op), mul, H_FPVectorMulAdd32_C<mul>);
    constexpr Handler local_bcast = H_BroadcastElement<32, false>;
    const Handler bcast = BroadcastElement32();
    add(bcast, sizeof(Op), mul, H_BroadcastElement<32, false, mul>);
    add(bcast, sizeof(Op), fma, H_BroadcastElement<32, false, fma>);
    add(mul, sizeof(OpC), bcast, H_FPVectorMul32_T<OpC, false, local_bcast>);
    add(fma, sizeof(Op), bcast, H_FPVectorMulAdd32_C<local_bcast>);

    constexpr Handler getd = H_GetD_T<OpCE, false>;
    constexpr Handler getd_bcast = H_GetD_T<OpCE, false, local_bcast>;
    constexpr Handler bcast_mul = H_BroadcastElement<32, false, mul>;
    constexpr Handler bcast_fma = H_BroadcastElement<32, false, fma>;
    constexpr Handler mul_bcast = H_FPVectorMul32_T<OpC, false, local_bcast>;
    constexpr Handler fma_bcast = H_FPVectorMulAdd32_C<local_bcast>;
    constexpr Handler mul_fma = H_FPVectorMul32_T<OpC, false, fma>;
    constexpr Handler bcast_fma_bcast = H_BroadcastElement<32, false, fma_bcast>;
    constexpr Handler bcast_mul_bcast = H_BroadcastElement<32, false, mul_bcast>;
    constexpr Handler bcast_mul_fma = H_BroadcastElement<32, false, mul_fma>;
    constexpr Handler fma_bcast_fma = H_FPVectorMulAdd32_C<bcast_fma>;
    constexpr Handler mul_bcast_mul = H_FPVectorMul32_T<OpC, false, bcast_mul>;
    constexpr Handler mul_bcast_fma = H_FPVectorMul32_T<OpC, false, bcast_fma>;
    add(getd, sizeof(OpCE), bcast, getd_bcast);
    add(bcast, sizeof(Op), bcast, H_BroadcastElement<32, false, local_bcast>);
    add(bcast, sizeof(Op), fma_bcast, bcast_fma_bcast);
    add(bcast, sizeof(Op), mul_bcast, bcast_mul_bcast);
    add(bcast, sizeof(Op), mul_fma, bcast_mul_fma);
    add(fma, sizeof(Op), bcast_fma, fma_bcast_fma);
    add(fma, sizeof(Op), fma_bcast, H_FPVectorMulAdd32_C<fma_bcast>);
    add(mul, sizeof(OpC), bcast_mul, mul_bcast_mul);
    add(mul, sizeof(OpC), bcast_fma, mul_bcast_fma);
    add(mul, sizeof(OpC), getd_bcast, H_FPVectorMul32_T<OpC, false, getd_bcast>);
    add(getd, sizeof(OpCE), bcast_mul, H_GetD_T<OpCE, false, bcast_mul>);
    add(getd, sizeof(OpCE), bcast_fma, H_GetD_T<OpCE, false, bcast_fma>);
    add(bcast, sizeof(Op), fma_bcast_fma, H_BroadcastElement<32, false, fma_bcast_fma>);
    add(bcast, sizeof(Op), mul_bcast_mul, H_BroadcastElement<32, false, mul_bcast_mul>);
    add(bcast, sizeof(Op), mul_bcast_fma, H_BroadcastElement<32, false, mul_bcast_fma>);
    add(getd, sizeof(OpCE), bcast_mul_bcast, H_GetD_T<OpCE, false, bcast_mul_bcast>);
    add(getd, sizeof(OpCE), bcast_fma_bcast, H_GetD_T<OpCE, false, bcast_fma_bcast>);
    add(H_Add64Imm_T<OpC, false>, sizeof(OpC), getd_bcast, H_Add64Imm_T<OpC, false, getd_bcast>);

    constexpr Handler mul_mul = H_FPVectorMul32_T<OpC, false, mul>;
    constexpr Handler addv_addv = H_FPVectorAdd32_T<OpC, false, addv>;
    add(mul, sizeof(OpC), mul_mul, H_FPVectorMul32_T<OpC, false, mul_mul>);
    add(addv, sizeof(OpC), addv_addv, H_FPVectorAdd32_T<OpC, false, addv_addv>);
}

}
