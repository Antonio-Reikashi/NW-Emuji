// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <arm_neon.h>

#include "dynarmic/backend/interp/lower.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;

inline uint8x8_t B8(Frame v, Off i) {
    return vreinterpret_u8_u64(vcreate_u64(static_cast<u32>(v[i].lo)));
}

inline u32 Word(uint8x8_t x) {
    return static_cast<u32>(vget_lane_u64(vreinterpret_u64_u8(x), 0));
}

template<typename Fn>
inline void Packed(const Op* op, Frame v, Fn fn) {
    uint8x8_t ge;
    const uint8x8_t r = fn(B8(v, op->a), B8(v, op->b), ge);
    SetX(v, op->d, Word(r));
    SetX(v, op->e, Word(ge));
}

IH(H_PackedAddU8) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        const uint8x8_t r = vadd_u8(a, b);
        ge = vcgt_u8(a, r);
        return r;
    });
    NEXT();
}

IH(H_PackedAddS8) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        ge = vcge_s8(vhadd_s8(vreinterpret_s8_u8(a), vreinterpret_s8_u8(b)), vdup_n_s8(0));
        return vadd_u8(a, b);
    });
    NEXT();
}

IH(H_PackedSubU8) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        ge = vcge_s8(vreinterpret_s8_u8(vhsub_u8(a, b)), vdup_n_s8(0));
        return vsub_u8(a, b);
    });
    NEXT();
}

IH(H_PackedSubS8) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        ge = vcge_s8(vhsub_s8(vreinterpret_s8_u8(a), vreinterpret_s8_u8(b)), vdup_n_s8(0));
        return vsub_u8(a, b);
    });
    NEXT();
}

IH(H_PackedAddU16) {
    (void)s;
    Packed(op, v, [](uint8x8_t a8, uint8x8_t b8, uint8x8_t& ge) {
        const uint16x4_t a = vreinterpret_u16_u8(a8);
        const uint16x4_t r = vadd_u16(a, vreinterpret_u16_u8(b8));
        ge = vreinterpret_u8_u16(vcgt_u16(a, r));
        return vreinterpret_u8_u16(r);
    });
    NEXT();
}

IH(H_PackedAddS16) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        ge = vreinterpret_u8_u16(vcge_s16(vhadd_s16(vreinterpret_s16_u8(a), vreinterpret_s16_u8(b)), vdup_n_s16(0)));
        return vreinterpret_u8_u16(vadd_u16(vreinterpret_u16_u8(a), vreinterpret_u16_u8(b)));
    });
    NEXT();
}

IH(H_PackedSubU16) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        ge = vreinterpret_u8_u16(vcge_s16(vreinterpret_s16_u16(vhsub_u16(vreinterpret_u16_u8(a), vreinterpret_u16_u8(b))), vdup_n_s16(0)));
        return vreinterpret_u8_u16(vsub_u16(vreinterpret_u16_u8(a), vreinterpret_u16_u8(b)));
    });
    NEXT();
}

IH(H_PackedSubS16) {
    (void)s;
    Packed(op, v, [](uint8x8_t a, uint8x8_t b, uint8x8_t& ge) {
        ge = vreinterpret_u8_u16(vcge_s16(vhsub_s16(vreinterpret_s16_u8(a), vreinterpret_s16_u8(b)), vdup_n_s16(0)));
        return vreinterpret_u8_u16(vsub_u16(vreinterpret_u16_u8(a), vreinterpret_u16_u8(b)));
    });
    NEXT();
}

template<bool add_is_hi, bool is_signed, bool halving>
IH(H_PackedAddSub) {
    (void)s;
    const u32 a = W(v, op->a);
    const u32 b = W(v, op->b);
    const auto half = [](u32 x, unsigned shift) -> s64 {
        return is_signed ? static_cast<s64>(static_cast<s16>(x >> shift)) : static_cast<s64>(static_cast<u16>(x >> shift));
    };
    const s64 a_lo = half(a, 0), a_hi = half(a, 16), b_lo = half(b, 0), b_hi = half(b, 16);
    s64 lo = add_is_hi ? a_lo - b_hi : a_lo + b_hi;
    s64 hi = add_is_hi ? a_hi + b_lo : a_hi - b_lo;
    const u32 lo32 = static_cast<u32>(lo);
    const u32 hi32 = static_cast<u32>(hi);
    u32 ge = 0;
    if constexpr (is_signed) {
        ge |= static_cast<s32>(lo32) >= 0 ? 0x0000'FFFF : 0;
        ge |= static_cast<s32>(hi32) >= 0 ? 0xFFFF'0000 : 0;
    } else {
        const bool lo_upper_zero = (lo32 >> 16) == 0;
        const bool hi_upper_zero = (hi32 >> 16) == 0;
        ge |= (lo_upper_zero != !add_is_hi) ? 0x0000'FFFF : 0;
        ge |= (hi_upper_zero != add_is_hi) ? 0xFFFF'0000 : 0;
    }
    u32 rlo = lo32;
    u32 rhi = hi32;
    if constexpr (halving) {
        rlo = is_signed ? static_cast<u32>(static_cast<s32>(lo32) >> 1) : lo32 >> 1;
        rhi = is_signed ? static_cast<u32>(static_cast<s32>(hi32) >> 1) : hi32 >> 1;
    }
    SetX(v, op->d, (rlo & 0xFFFF) | ((rhi & 0xFFFF) << 16));
    if constexpr (!halving) {
        SetX(v, op->e, ge);
    }
    NEXT();
}

#define PACKED_BINARY(name, expr)                         \
    IH(name) {                                            \
        (void)s;                                          \
        const uint8x8_t a = B8(v, op->a);                 \
        const uint8x8_t b = B8(v, op->b);                 \
        SetX(v, op->d, Word(expr));                       \
        NEXT();                                           \
    }

#define PACKED_SATURATING(name, expr)                     \
    IH(name) {                                            \
        (void)s;                                          \
        const u64 fpsr = ReadHostFPSR();                  \
        const uint8x8_t a = B8(v, op->a);                 \
        const uint8x8_t b = B8(v, op->b);                 \
        SetX(v, op->d, Word(expr));                       \
        WriteHostFPSR(fpsr);                              \
        NEXT();                                           \
    }

#define U16(x) vreinterpret_u16_u8(x)
#define S8(x) vreinterpret_s8_u8(x)
#define S16(x) vreinterpret_s16_u8(x)
PACKED_BINARY(H_PackedHalvingAddU8, vhadd_u8(a, b))
PACKED_BINARY(H_PackedHalvingAddS8, vreinterpret_u8_s8(vhadd_s8(S8(a), S8(b))))
PACKED_BINARY(H_PackedHalvingSubU8, vhsub_u8(a, b))
PACKED_BINARY(H_PackedHalvingSubS8, vreinterpret_u8_s8(vhsub_s8(S8(a), S8(b))))
PACKED_BINARY(H_PackedHalvingAddU16, vreinterpret_u8_u16(vhadd_u16(U16(a), U16(b))))
PACKED_BINARY(H_PackedHalvingAddS16, vreinterpret_u8_s16(vhadd_s16(S16(a), S16(b))))
PACKED_BINARY(H_PackedHalvingSubU16, vreinterpret_u8_u16(vhsub_u16(U16(a), U16(b))))
PACKED_BINARY(H_PackedHalvingSubS16, vreinterpret_u8_s16(vhsub_s16(S16(a), S16(b))))
PACKED_SATURATING(H_PackedSaturatedAddU8, vqadd_u8(a, b))
PACKED_SATURATING(H_PackedSaturatedAddS8, vreinterpret_u8_s8(vqadd_s8(S8(a), S8(b))))
PACKED_SATURATING(H_PackedSaturatedSubU8, vqsub_u8(a, b))
PACKED_SATURATING(H_PackedSaturatedSubS8, vreinterpret_u8_s8(vqsub_s8(S8(a), S8(b))))
PACKED_SATURATING(H_PackedSaturatedAddU16, vreinterpret_u8_u16(vqadd_u16(U16(a), U16(b))))
PACKED_SATURATING(H_PackedSaturatedAddS16, vreinterpret_u8_s16(vqadd_s16(S16(a), S16(b))))
PACKED_SATURATING(H_PackedSaturatedSubU16, vreinterpret_u8_u16(vqsub_u16(U16(a), U16(b))))
PACKED_SATURATING(H_PackedSaturatedSubS16, vreinterpret_u8_s16(vqsub_s16(S16(a), S16(b))))
#undef U16
#undef S8
#undef S16
#undef PACKED_BINARY
#undef PACKED_SATURATING

IH(H_PackedAbsDiffSumU8) {
    (void)s;
    const uint8x8_t diff = vand_u8(vabd_u8(B8(v, op->a), B8(v, op->b)), vcreate_u8(0x0000'0000'FFFF'FFFFull));
    SetX(v, op->d, vaddlv_u8(diff));
    NEXT();
}

IH(H_PackedSelect) {
    (void)s;
    const u32 ge = W(v, op->a);
    SetX(v, op->d, (W(v, op->c) & ge) | (W(v, op->b) & ~ge));
    NEXT();
}

template<Handler fn>
void LowerPackedWithGE(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    const Off e = ctx.PseudoDst(inst, Opcode::GetGEFromOp);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    op.e = e;
}

template<Handler fn>
void LowerPacked(LowerContext& ctx, IR::Inst* inst) {
    LowerBinary(ctx, inst, fn);
}

void LowerPackedSelect(LowerContext& ctx, IR::Inst* inst) {
    LowerTernary(ctx, inst, H_PackedSelect);
}

}

void RegisterPacked(LowerFn* t) {
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(PackedAddU8, LowerPackedWithGE<H_PackedAddU8>);
    REG(PackedAddS8, LowerPackedWithGE<H_PackedAddS8>);
    REG(PackedSubU8, LowerPackedWithGE<H_PackedSubU8>);
    REG(PackedSubS8, LowerPackedWithGE<H_PackedSubS8>);
    REG(PackedAddU16, LowerPackedWithGE<H_PackedAddU16>);
    REG(PackedAddS16, LowerPackedWithGE<H_PackedAddS16>);
    REG(PackedSubU16, LowerPackedWithGE<H_PackedSubU16>);
    REG(PackedSubS16, LowerPackedWithGE<H_PackedSubS16>);
    REG(PackedAddSubU16, (LowerPackedWithGE<H_PackedAddSub<true, false, false>>));
    REG(PackedAddSubS16, (LowerPackedWithGE<H_PackedAddSub<true, true, false>>));
    REG(PackedSubAddU16, (LowerPackedWithGE<H_PackedAddSub<false, false, false>>));
    REG(PackedSubAddS16, (LowerPackedWithGE<H_PackedAddSub<false, true, false>>));
    REG(PackedHalvingAddSubU16, (LowerPacked<H_PackedAddSub<true, false, true>>));
    REG(PackedHalvingAddSubS16, (LowerPacked<H_PackedAddSub<true, true, true>>));
    REG(PackedHalvingSubAddU16, (LowerPacked<H_PackedAddSub<false, false, true>>));
    REG(PackedHalvingSubAddS16, (LowerPacked<H_PackedAddSub<false, true, true>>));
    REG(PackedHalvingAddU8, LowerPacked<H_PackedHalvingAddU8>);
    REG(PackedHalvingAddS8, LowerPacked<H_PackedHalvingAddS8>);
    REG(PackedHalvingSubU8, LowerPacked<H_PackedHalvingSubU8>);
    REG(PackedHalvingSubS8, LowerPacked<H_PackedHalvingSubS8>);
    REG(PackedHalvingAddU16, LowerPacked<H_PackedHalvingAddU16>);
    REG(PackedHalvingAddS16, LowerPacked<H_PackedHalvingAddS16>);
    REG(PackedHalvingSubU16, LowerPacked<H_PackedHalvingSubU16>);
    REG(PackedHalvingSubS16, LowerPacked<H_PackedHalvingSubS16>);
    REG(PackedSaturatedAddU8, LowerPacked<H_PackedSaturatedAddU8>);
    REG(PackedSaturatedAddS8, LowerPacked<H_PackedSaturatedAddS8>);
    REG(PackedSaturatedSubU8, LowerPacked<H_PackedSaturatedSubU8>);
    REG(PackedSaturatedSubS8, LowerPacked<H_PackedSaturatedSubS8>);
    REG(PackedSaturatedAddU16, LowerPacked<H_PackedSaturatedAddU16>);
    REG(PackedSaturatedAddS16, LowerPacked<H_PackedSaturatedAddS16>);
    REG(PackedSaturatedSubU16, LowerPacked<H_PackedSaturatedSubU16>);
    REG(PackedSaturatedSubS16, LowerPacked<H_PackedSaturatedSubS16>);
    REG(PackedAbsDiffSumU8, LowerPacked<H_PackedAbsDiffSumU8>);
    REG(PackedSelect, LowerPackedSelect);
#undef REG
}

}
