// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <type_traits>
#include <utility>

#include "dynarmic/backend/interp/h_register.h"
#include "dynarmic/backend/interp/lower.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;

template<typename T>
constexpr u32 NZ(T r) {
    constexpr int msb = sizeof(T) * 8 - 1;
    return (static_cast<u32>(r >> msb) << 31) | (static_cast<u32>(r == 0) << 30);
}

template<typename T>
inline u32 HostNZ(T r) {
    u64 flags;
    if constexpr (sizeof(T) == 8) {
        asm("tst %x1, %x1\n\tmrs %0, nzcv" : "=r"(flags) : "r"(r) : "cc");
    } else {
        asm("tst %w1, %w1\n\tmrs %0, nzcv" : "=r"(flags) : "r"(r) : "cc");
    }
    return static_cast<u32>(flags);
}

template<typename T>
inline T AddWithCarry(T a, T b, u32 carry_in, u32& nzcv) {
    constexpr int msb = sizeof(T) * 8 - 1;
    T r1;
    const bool c1 = __builtin_add_overflow(a, b, &r1);
    T r;
    const bool c2 = __builtin_add_overflow(r1, static_cast<T>(carry_in), &r);
    const u32 c = (c1 || c2) ? 1 : 0;
    const u32 vflag = static_cast<u32>(((a ^ r) & (b ^ r)) >> msb) & 1;
    nzcv = NZ(r) | (c << 29) | (vflag << 28);
    return r;
}

IH(H_GetCFlagFromNZCV) {
    SetX(v, op->d, (W(v, op->a) >> 29) & 1);
    NEXT();
}

IH(H_Pack2x32To1x64) {
    SetX(v, op->d, u64(W(v, op->a)) | (u64(W(v, op->b)) << 32));
    NEXT();
}

IH(H_Pack2x64To1x128) {
    SetQ64(v, op->d, X(v, op->a), X(v, op->b));
    NEXT();
}

IH_R(H_LeastSignificantWord) {
    R_OP;
    const u64 r_ = static_cast<u32>(OPA_X);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LeastSignificantWord = H_LeastSignificantWord_T<Op>;

IH_R(H_LeastSignificantHalf) {
    R_OP;
    const u64 r_ = static_cast<u16>(OPA_X);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LeastSignificantHalf = H_LeastSignificantHalf_T<Op>;

IH_R(H_LeastSignificantByte) {
    R_OP;
    const u64 r_ = static_cast<u8>(OPA_X);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LeastSignificantByte = H_LeastSignificantByte_T<Op>;

IH(H_MostSignificantWord) {
    const u64 x = X(v, op->a);
    SetX(v, op->d, x >> 32);
    SetX(v, op->e, (x >> 31) & 1);
    NEXT();
}

IH(H_MostSignificantBit) {
    SetX(v, op->d, W(v, op->a) >> 31);
    NEXT();
}

IH(H_IsZero32) {
    SetX(v, op->d, W(v, op->a) == 0);
    NEXT();
}

IH(H_IsZero64) {
    SetX(v, op->d, X(v, op->a) == 0);
    NEXT();
}

IH(H_TestBit) {
    SetX(v, op->d, (X(v, op->a) >> op->e) & 1);
    NEXT();
}

IH(H_IsZero32Branch) {
    if (W(v, op->a) == 0) {
        JUMP(op + 3);
    }
    JUMP(op + 4);
}

IH(H_IsZero64Branch) {
    if (X(v, op->a) == 0) {
        JUMP(op + 3);
    }
    JUMP(op + 4);
}

IH(H_TestBitBranch) {
    if ((X(v, op->a) >> op->e) & 1) {
        JUMP(op + 3);
    }
    JUMP(op + 4);
}

IH(H_IsZero32Links) {
    TAKE_LINK(W(v, op->a) == 0, op + 3, op + 4);
}

IH(H_IsZero64Links) {
    TAKE_LINK(X(v, op->a) == 0, op + 3, op + 4);
}

IH(H_TestBitLinks) {
    TAKE_LINK((X(v, op->a) >> op->e) & 1, op + 3, op + 4);
}

IH_R(H_ConditionalSelect32) {
    R_OP;
    SetW(v, op->d, MaskPassed(s->cpsr_nzcv, op->e) ? W(v, op->b) : W(v, op->c));
    NEXT();
}
constexpr Handler H_ConditionalSelect32 = H_ConditionalSelect32_T<Op>;

IH_R(H_ConditionalSelect) {
    R_OP;
    v[op->d].lo = MaskPassed(s->cpsr_nzcv, op->e) ? v[op->b].lo : v[op->c].lo;
    NEXT();
}
constexpr Handler H_ConditionalSelect = H_ConditionalSelect_T<Op>;

template<bool is64, bool b_imm, bool c_imm>
IH_EXTERN(H_ConditionalSelectImm) {
    const auto value = [&](Off field, bool imm) -> u64 {
        if (!imm) {
            return is64 ? X(v, field) : W(v, field);
        }
        return is64 ? static_cast<u64>(static_cast<s64>(field)) : static_cast<u64>(static_cast<u32>(field));
    };
    v[op->d].lo = MaskPassed(s->cpsr_nzcv, op->e) ? value(op->b, b_imm) : value(op->c, c_imm);
    NEXT();
}

IH_R(H_LSL32) {
    R_OP;
    const u32 x = OPA_W;
    const u32 sh = W(v, op->b) & 0xff;
    const u32 r_ = sh < 32 ? x << sh : 0;
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LSL32 = H_LSL32_T<Op>;

IH(H_LSL32C) {
    const u32 x = W(v, op->a);
    const u32 sh = W(v, op->b) & 0xff;
    u32 r, c;
    if (sh == 0) {
        r = x;
        c = W(v, op->c) != 0;
    } else if (sh < 32) {
        r = x << sh;
        c = (x >> (32 - sh)) & 1;
    } else if (sh == 32) {
        r = 0;
        c = x & 1;
    } else {
        r = 0;
        c = 0;
    }
    SetW(v, op->d, r);
    SetW(v, op->e, c);
    NEXT();
}

IH_R(H_LSR32) {
    R_OP;
    const u32 x = OPA_W;
    const u32 sh = W(v, op->b) & 0xff;
    const u32 r_ = sh < 32 ? x >> sh : 0;
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LSR32 = H_LSR32_T<Op>;

IH(H_LSR32C) {
    const u32 x = W(v, op->a);
    const u32 sh = W(v, op->b) & 0xff;
    u32 r, c;
    if (sh == 0) {
        r = x;
        c = W(v, op->c) != 0;
    } else if (sh < 32) {
        r = x >> sh;
        c = (x >> (sh - 1)) & 1;
    } else if (sh == 32) {
        r = 0;
        c = x >> 31;
    } else {
        r = 0;
        c = 0;
    }
    SetW(v, op->d, r);
    SetW(v, op->e, c);
    NEXT();
}

IH(H_ASR32) {
    const s32 x = static_cast<s32>(W(v, op->a));
    u32 sh = W(v, op->b) & 0xff;
    sh = sh <= 31 ? sh : 31;
    SetW(v, op->d, static_cast<u32>(x >> sh));
    NEXT();
}

IH(H_ASR32C) {
    const s64 x = static_cast<s32>(W(v, op->a));
    u32 sh = W(v, op->b) & 0xff;
    u32 r, c;
    if (sh == 0) {
        r = static_cast<u32>(x);
        c = W(v, op->c) != 0;
    } else {
        sh = sh <= 63 ? sh : 63;
        r = static_cast<u32>(x >> sh);
        c = static_cast<u32>(x >> (sh - 1)) & 1;
    }
    SetW(v, op->d, r);
    SetW(v, op->e, c);
    NEXT();
}

IH(H_ROR32) {
    SetW(v, op->d, std::rotr(W(v, op->a), static_cast<int>(W(v, op->b) & 31)));
    NEXT();
}

IH(H_ROR32C) {
    const u32 x = W(v, op->a);
    const u32 sh = W(v, op->b);
    const u32 r = std::rotr(x, static_cast<int>(sh & 31));
    SetW(v, op->d, r);
    SetW(v, op->e, (sh & 0xff) == 0 ? (W(v, op->c) != 0) : (r >> 31));
    NEXT();
}

IH_R(H_LSL64) {
    R_OP;
    const u64 sh = X(v, op->b) & 0xff;
    const u64 r_ = sh < 64 ? OPA_X << sh : 0;
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LSL64 = H_LSL64_T<Op>;

IH_R(H_LSR64) {
    R_OP;
    const u64 sh = X(v, op->b) & 0xff;
    const u64 r_ = sh < 64 ? OPA_X >> sh : 0;
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_LSR64 = H_LSR64_T<Op>;

IH(H_ASR64Clamp) {
    u64 sh = X(v, op->b) & 0xff;
    sh = sh <= 63 ? sh : 63;
    SetX(v, op->d, static_cast<u64>(static_cast<s64>(X(v, op->a)) >> sh));
    NEXT();
}

IH(H_ASR64Mod) {
    SetX(v, op->d, static_cast<u64>(static_cast<s64>(X(v, op->a)) >> (X(v, op->b) & 63)));
    NEXT();
}

IH_R(H_ROR64) {
    R_OP;
    const u64 r_ = std::rotr(OPA_X, static_cast<int>(X(v, op->b) & 63));
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_ROR64 = H_ROR64_T<Op>;

IH(H_RRX) {
    const u32 x = W(v, op->a);
    SetW(v, op->d, (x >> 1) | (u32(W(v, op->b) != 0) << 31));
    SetW(v, op->e, x & 1);
    NEXT();
}

IH(H_LSLMasked32) {
    SetW(v, op->d, W(v, op->a) << (W(v, op->b) & 31));
    NEXT();
}
IH(H_LSLMasked64) {
    SetX(v, op->d, X(v, op->a) << (X(v, op->b) & 63));
    NEXT();
}
IH(H_LSRMasked32) {
    SetW(v, op->d, W(v, op->a) >> (W(v, op->b) & 31));
    NEXT();
}
IH(H_LSRMasked64) {
    SetX(v, op->d, X(v, op->a) >> (X(v, op->b) & 63));
    NEXT();
}
IH(H_ASRMasked32) {
    SetW(v, op->d, static_cast<u32>(static_cast<s32>(W(v, op->a)) >> (W(v, op->b) & 31)));
    NEXT();
}
IH(H_ASRMasked64) {
    SetX(v, op->d, static_cast<u64>(static_cast<s64>(X(v, op->a)) >> (X(v, op->b) & 63)));
    NEXT();
}
IH(H_RORMasked32) {
    SetW(v, op->d, std::rotr(W(v, op->a), static_cast<int>(W(v, op->b) & 31)));
    NEXT();
}
IH(H_RORMasked64) {
    SetX(v, op->d, std::rotr(X(v, op->a), static_cast<int>(X(v, op->b) & 63)));
    NEXT();
}

IH(H_Add32) {
    SetW(v, op->d, W(v, op->a) + W(v, op->b) + (W(v, op->c) != 0));
    NEXT();
}
IH(H_Add64) {
    SetX(v, op->d, X(v, op->a) + X(v, op->b) + (X(v, op->c) != 0));
    NEXT();
}
IH(H_Sub32) {
    SetW(v, op->d, W(v, op->a) + ~W(v, op->b) + (W(v, op->c) != 0));
    NEXT();
}
IH(H_Sub64) {
    SetX(v, op->d, X(v, op->a) + ~X(v, op->b) + (X(v, op->c) != 0));
    NEXT();
}
constexpr Handler H_Add32Reg = H_Add32Reg_T<Op>;
constexpr Handler H_Add64Reg = H_Add64Reg_T<Op>;
constexpr Handler H_Add64Lsl = H_Add64Lsl_T<Op>;
constexpr Handler H_Sub32Reg = H_Sub32Reg_T<Op>;
IH_R(H_Sub64Reg) {
    R_OP;
    const u64 r_ = OPA_X - X(v, op->b);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_Sub64Reg = H_Sub64Reg_T<Op>;
constexpr Handler H_Add32Imm = H_Add32Imm_T<Op>;
constexpr Handler H_Add64Imm = H_Add64Imm_T<Op>;
enum class CarryIn { Operand, Plain };

template<bool is64, bool sub, CarryIn carry>
inline u64 AddSubNZCV(u64 a, u64 b, u64 c, u32& nzcv) {
    u64 r, flags;
    if constexpr (carry == CarryIn::Plain) {
        if constexpr (is64 && sub) {
            asm("subs %x0, %x2, %x3\n\tmrs %1, nzcv" : "=r"(r), "=r"(flags) : "r"(a), "r"(b) : "cc");
        } else if constexpr (is64) {
            asm("adds %x0, %x2, %x3\n\tmrs %1, nzcv" : "=r"(r), "=r"(flags) : "r"(a), "r"(b) : "cc");
        } else if constexpr (sub) {
            asm("subs %w0, %w2, %w3\n\tmrs %1, nzcv" : "=r"(r), "=r"(flags) : "r"(a), "r"(b) : "cc");
        } else {
            asm("adds %w0, %w2, %w3\n\tmrs %1, nzcv" : "=r"(r), "=r"(flags) : "r"(a), "r"(b) : "cc");
        }
    } else {
        if constexpr (is64 && sub) {
            asm("cmp %x4, #1\n\tsbcs %x0, %x2, %x3\n\tmrs %1, nzcv" : "=&r"(r), "=r"(flags) : "r"(a), "r"(b), "r"(c) : "cc");
        } else if constexpr (is64) {
            asm("cmp %x4, #1\n\tadcs %x0, %x2, %x3\n\tmrs %1, nzcv" : "=&r"(r), "=r"(flags) : "r"(a), "r"(b), "r"(c) : "cc");
        } else if constexpr (sub) {
            asm("cmp %w4, #1\n\tsbcs %w0, %w2, %w3\n\tmrs %1, nzcv" : "=&r"(r), "=r"(flags) : "r"(a), "r"(b), "r"(c) : "cc");
        } else {
            asm("cmp %w4, #1\n\tadcs %w0, %w2, %w3\n\tmrs %1, nzcv" : "=&r"(r), "=r"(flags) : "r"(a), "r"(b), "r"(c) : "cc");
        }
    }
    nzcv = static_cast<u32>(flags);
    return r;
}

template<bool is64, bool sub, CarryIn carry, bool imm>
inline u64 AddSubFlagsOf(const Op* op, Frame v, u32& nzcv) {
    const u64 b = imm ? op->w[1] : X(v, op->b);
    const u64 c = carry == CarryIn::Operand ? X(v, op->c) : 0;
    return AddSubNZCV<is64, sub, carry>(X(v, op->a), b, c, nzcv);
}

template<bool is64, bool sub, CarryIn carry, bool imm, Handler kNext = nullptr>
IH_EXTERN(H_AddSubFlags) {
    (void)s;
    u32 nzcv;
    SetX(v, op->d, AddSubFlagsOf<is64, sub, carry, imm>(op, v, nzcv));
    SetW(v, op->e, nzcv);
    NEXT();
}

IH(H_Add32Overflow) {
    u32 nzcv;
    SetW(v, op->d, AddWithCarry<u32>(W(v, op->a), W(v, op->b), 0, nzcv));
    SetW(v, op->e, (nzcv >> 28) & 1);
    NEXT();
}
IH(H_Add64Overflow) {
    u32 nzcv;
    SetX(v, op->d, AddWithCarry<u64>(X(v, op->a), X(v, op->b), 0, nzcv));
    SetW(v, op->e, (nzcv >> 28) & 1);
    NEXT();
}

IH_R(H_Mul32) {
    R_OP;
    const u32 r_ = OPA_W * W(v, op->b);
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_Mul32 = H_Mul32_T<Op>;
IH_R(H_Mul64) {
    R_OP;
    const u64 r_ = OPA_X * X(v, op->b);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_Mul64 = H_Mul64_T<Op>;
IH(H_SMulH64) {
    const __int128 r = static_cast<__int128>(static_cast<s64>(X(v, op->a))) * static_cast<s64>(X(v, op->b));
    SetX(v, op->d, static_cast<u64>(r >> 64));
    NEXT();
}
IH(H_UMulH64) {
    const unsigned __int128 r = static_cast<unsigned __int128>(X(v, op->a)) * X(v, op->b);
    SetX(v, op->d, static_cast<u64>(r >> 64));
    NEXT();
}
IH(H_UDiv32) {
    const u32 a = W(v, op->a), b = W(v, op->b);
    SetW(v, op->d, b == 0 ? 0 : a / b);
    NEXT();
}
IH(H_UDiv64) {
    const u64 a = X(v, op->a), b = X(v, op->b);
    SetX(v, op->d, b == 0 ? 0 : a / b);
    NEXT();
}
IH(H_SDiv32) {
    const s32 a = static_cast<s32>(W(v, op->a)), b = static_cast<s32>(W(v, op->b));
    s32 r;
    if (b == 0) {
        r = 0;
    } else if (a == std::numeric_limits<s32>::min() && b == -1) {
        r = a;
    } else {
        r = a / b;
    }
    SetW(v, op->d, static_cast<u32>(r));
    NEXT();
}
IH(H_SDiv64) {
    const s64 a = static_cast<s64>(X(v, op->a)), b = static_cast<s64>(X(v, op->b));
    s64 r;
    if (b == 0) {
        r = 0;
    } else if (a == std::numeric_limits<s64>::min() && b == -1) {
        r = a;
    } else {
        r = a / b;
    }
    SetX(v, op->d, static_cast<u64>(r));
    NEXT();
}

#define LOGICAL(name, T, get, set, expr)              \
    IH_R(H_##name) {                                  \
        R_OP;                                         \
        const T a = kAcc ? static_cast<T>(pacc) : get(v, op->a); \
        const T b = get(v, op->b);                    \
        (void)b;                                      \
        const T r_ = static_cast<T>(expr);            \
        set(v, op->d, r_);                            \
        NEXT_ACC(r_);                                 \
    }                                                 \
    constexpr Handler H_##name = H_##name##_T<Op>;    \
    IH(H_##name##Flags) {                             \
        const T a = get(v, op->a), b = get(v, op->b); \
        (void)b;                                      \
        const T r = static_cast<T>(expr);             \
        set(v, op->d, r);                             \
        SetW(v, op->e, HostNZ<T>(r));                 \
        NEXT();                                       \
    }

LOGICAL(And32, u32, W, SetW, a & b)
LOGICAL(And64, u64, X, SetX, a & b)
LOGICAL(AndNot32, u32, W, SetW, a & ~b)
LOGICAL(AndNot64, u64, X, SetX, a & ~b)
LOGICAL(Eor32, u32, W, SetW, a ^ b)
LOGICAL(Eor64, u64, X, SetX, a ^ b)
LOGICAL(Or32, u32, W, SetW, a | b)
LOGICAL(Or64, u64, X, SetX, a | b)
LOGICAL(Not32, u32, W, SetW, ~a)
LOGICAL(Not64, u64, X, SetX, ~a)

#undef LOGICAL

template<bool is64, bool sub, CarryIn carry, bool imm, bool links>
IH_EXTERN(H_AddSubFlagsIf) {
    u32 nzcv;
    SetX(v, op->d, AddSubFlagsOf<is64, sub, carry, imm>(op, v, nzcv));
    SetW(v, op->e, nzcv);
    if constexpr (links) {
        TAKE_LINK(MaskPassed(nzcv, op->f), op + 3, op + 2);
    } else {
        (void)s;
        if (MaskPassed(nzcv, op->f)) {
            JUMP(op + 3);
        }
        JUMP(op + 2);
    }
}

template<typename T>
IH_EXTERN(H_AndFlagsImm) {
    (void)s;
    const T r = static_cast<T>(X(v, op->a) & op->w[1]);
    SetX(v, op->d, r);
    SetW(v, op->e, HostNZ<T>(r));
    NEXT();
}

template<typename T, bool links, bool imm = false>
IH_EXTERN(H_AndFlagsIf) {
    const T r = static_cast<T>(X(v, op->a) & (imm ? op->w[1] : X(v, op->b)));
    const u32 nzcv = HostNZ<T>(r);
    SetX(v, op->d, r);
    SetW(v, op->e, nzcv);
    if constexpr (links) {
        TAKE_LINK(MaskPassed(nzcv, op->f), op + 3, op + 2);
    } else {
        (void)s;
        if (MaskPassed(nzcv, op->f)) {
            JUMP(op + 3);
        }
        JUMP(op + 2);
    }
}

IH_ACC(H_IsZeroExit32) {
    const OpC* const op = reinterpret_cast<const OpC*>(op_);
    TAKE_COMPACT_EXIT(OPA_W == 0);
}

IH_ACC(H_IsZeroExit64) {
    const OpC* const op = reinterpret_cast<const OpC*>(op_);
    TAKE_COMPACT_EXIT(OPA_X == 0);
}

IH_ACC(H_TestBitExit) {
    const OpC* const op = reinterpret_cast<const OpC*>(op_);
    TAKE_COMPACT_EXIT((OPA_X >> op->b) & 1);
}

enum class ExitOp { Sub, And };

template<bool is64, ExitOp o, u32 cond>
inline bool OperateAndTest(u64 a, u64 b, u64& result, u64& nzcv) {
#define CONDITION(num, name)                                                                                   \
    if constexpr (cond == num && is64 && o == ExitOp::Sub) {                                                   \
        asm goto("subs %x0, %x2, %x3\n\tmrs %1, nzcv\n\tb." name " %l[passed]"                                \
                 : "=r"(result), "=r"(nzcv) : "r"(a), "r"(b) : "cc" : passed);                                 \
    } else if constexpr (cond == num && o == ExitOp::Sub) {                                                    \
        asm goto("subs %w0, %w2, %w3\n\tmrs %1, nzcv\n\tb." name " %l[passed]"                                \
                 : "=r"(result), "=r"(nzcv) : "r"(a), "r"(b) : "cc" : passed);                                 \
    } else if constexpr (cond == num && is64) {                                                                \
        asm goto("ands %x0, %x2, %x3\n\tmrs %1, nzcv\n\tb." name " %l[passed]"                                \
                 : "=r"(result), "=r"(nzcv) : "r"(a), "r"(b) : "cc" : passed);                                 \
    } else if constexpr (cond == num) {                                                                        \
        asm goto("ands %w0, %w2, %w3\n\tmrs %1, nzcv\n\tb." name " %l[passed]"                                \
                 : "=r"(result), "=r"(nzcv) : "r"(a), "r"(b) : "cc" : passed);                                 \
    }
    FOR_EACH_CONDITION(CONDITION)
#undef CONDITION
    return false;
passed:
    return true;
}

template<bool is64, ExitOp o, bool imm, u32 cond, bool store, bool kAcc>
IH_EXTERN_R(H_FlagsExit) {
    const OpC* const op = reinterpret_cast<const OpC*>(op_);
    const u64 a = OPA_X;
    const u64 b = imm ? static_cast<u64>(static_cast<s64>(op->imm)) : X(v, op->b);
    u64 result, nzcv;
    if (OperateAndTest<is64, o, cond>(a, b, result, nzcv)) {
        s->cpsr_nzcv = static_cast<u32>(nzcv);
        if constexpr (store) {
            SetX(v, op->d, result);
        }
        FOLLOW_LINK_UNLESS_HALTED(ExitLinks(op));
    }
    s->cpsr_nzcv = static_cast<u32>(nzcv);
    if constexpr (store) {
        SetX(v, op->d, result);
    }
    FOLLOW_LINK_UNLESS_HALTED(ExitLinks(op) + 1);
}

using ExitTable = std::array<std::array<Handler, 4>, num_conditions>;
template<bool is64, ExitOp o, bool imm>
constexpr ExitTable MakeExitTable() {
    return []<std::size_t... cond>(std::index_sequence<cond...>) {
        return ExitTable{{{H_FlagsExit<is64, o, imm, cond, false, false>, H_FlagsExit<is64, o, imm, cond, false, true>,
                           H_FlagsExit<is64, o, imm, cond, true, false>, H_FlagsExit<is64, o, imm, cond, true, true>}...}};
    }(std::make_index_sequence<num_conditions>{});
}

IH_R(H_SExt8To32) {
    R_OP;
    const u32 r_ = static_cast<u32>(static_cast<s32>(static_cast<s8>(OPA_X)));
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_SExt8To32 = H_SExt8To32_T<Op>;
IH_R(H_SExt16To32) {
    R_OP;
    const u32 r_ = static_cast<u32>(static_cast<s32>(static_cast<s16>(OPA_X)));
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_SExt16To32 = H_SExt16To32_T<Op>;
IH_R(H_SExt8To64) {
    R_OP;
    const u64 r_ = static_cast<u64>(static_cast<s64>(static_cast<s8>(OPA_X)));
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_SExt8To64 = H_SExt8To64_T<Op>;
IH_R(H_SExt16To64) {
    R_OP;
    const u64 r_ = static_cast<u64>(static_cast<s64>(static_cast<s16>(OPA_X)));
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_SExt16To64 = H_SExt16To64_T<Op>;
IH_R(H_SExt32To64) {
    R_OP;
    const u64 r_ = static_cast<u64>(static_cast<s64>(static_cast<s32>(OPA_X)));
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_SExt32To64 = H_SExt32To64_T<Op>;
IH_R(H_ZExtTo64) {
    R_OP;
    const u64 r_ = OPA_X;
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}
constexpr Handler H_ZExtTo64 = H_ZExtTo64_T<Op>;
IH(H_ZExtLongToQuad) {
    SetQ64(v, op->d, X(v, op->a), 0);
    NEXT();
}
IH(H_ByteReverseWord) {
    SetW(v, op->d, __builtin_bswap32(W(v, op->a)));
    NEXT();
}
IH(H_ByteReverseHalf) {
    const u32 x = W(v, op->a);
    SetW(v, op->d, ((x & 0x00ff00ffu) << 8) | ((x >> 8) & 0x00ff00ffu));
    NEXT();
}
IH(H_ByteReverseDual) {
    SetX(v, op->d, __builtin_bswap64(X(v, op->a)));
    NEXT();
}
IH(H_CLZ32) {
    SetW(v, op->d, static_cast<u32>(std::countl_zero(W(v, op->a))));
    NEXT();
}
IH(H_CLZ64) {
    SetX(v, op->d, static_cast<u64>(std::countl_zero(X(v, op->a))));
    NEXT();
}
IH(H_Extract32) {
    const u64 joined = u64(W(v, op->a)) | (u64(W(v, op->b)) << 32);
    SetW(v, op->d, static_cast<u32>(joined >> op->e));
    NEXT();
}
IH(H_Extract64) {
    const unsigned __int128 joined = static_cast<unsigned __int128>(X(v, op->a)) | (static_cast<unsigned __int128>(X(v, op->b)) << 64);
    SetX(v, op->d, static_cast<u64>(joined >> op->e));
    NEXT();
}
IH(H_ReplicateBit32) {
    SetW(v, op->d, static_cast<u32>(static_cast<s32>(W(v, op->a) << (31 - op->e)) >> 31));
    NEXT();
}
IH(H_ReplicateBit64) {
    SetX(v, op->d, static_cast<u64>(static_cast<s64>(X(v, op->a) << (63 - op->e)) >> 63));
    NEXT();
}

IH(H_MaxS32) {
    const s32 a = static_cast<s32>(W(v, op->a)), b = static_cast<s32>(W(v, op->b));
    SetW(v, op->d, static_cast<u32>(a > b ? a : b));
    NEXT();
}
IH(H_MaxS64) {
    const s64 a = static_cast<s64>(X(v, op->a)), b = static_cast<s64>(X(v, op->b));
    SetX(v, op->d, static_cast<u64>(a > b ? a : b));
    NEXT();
}
IH(H_MaxU32) {
    const u32 a = W(v, op->a), b = W(v, op->b);
    SetW(v, op->d, a > b ? a : b);
    NEXT();
}
IH(H_MaxU64) {
    const u64 a = X(v, op->a), b = X(v, op->b);
    SetX(v, op->d, a > b ? a : b);
    NEXT();
}
IH(H_MinS32) {
    const s32 a = static_cast<s32>(W(v, op->a)), b = static_cast<s32>(W(v, op->b));
    SetW(v, op->d, static_cast<u32>(a < b ? a : b));
    NEXT();
}
IH(H_MinS64) {
    const s64 a = static_cast<s64>(X(v, op->a)), b = static_cast<s64>(X(v, op->b));
    SetX(v, op->d, static_cast<u64>(a < b ? a : b));
    NEXT();
}
IH(H_MinU32) {
    const u32 a = W(v, op->a), b = W(v, op->b);
    SetW(v, op->d, a < b ? a : b);
    NEXT();
}
IH(H_MinU64) {
    const u64 a = X(v, op->a), b = X(v, op->b);
    SetX(v, op->d, a < b ? a : b);
    NEXT();
}

enum class ShiftedOp { Add, Sub, And, Or, Eor, AndNot };

template<typename T, ShiftedOp o, ShiftedOperandKind k, typename RecT = Op, bool kAcc = false>
IH_EXTERN_R(H_ShiftedOperand) {
    (void)s;
    const RecT* const op = reinterpret_cast<const RecT*>(op_);
    const T a = (kAcc ? static_cast<T>(pacc) : static_cast<T>(X(v, op->a)));
    const T b = static_cast<T>(X(v, op->b));
    const u32 n = static_cast<u32>(op->c);
    T sb;
    if constexpr (k == ShiftedOperandKind::LSL) {
        sb = static_cast<T>(b << n);
    } else if constexpr (k == ShiftedOperandKind::LSR) {
        sb = static_cast<T>(b >> n);
    } else {
        sb = static_cast<T>(static_cast<std::make_signed_t<T>>(b) >> n);
    }
    T r;
    if constexpr (o == ShiftedOp::Add) {
        r = static_cast<T>(a + sb);
    } else if constexpr (o == ShiftedOp::Sub) {
        r = static_cast<T>(a - sb);
    } else if constexpr (o == ShiftedOp::And) {
        r = a & sb;
    } else if constexpr (o == ShiftedOp::Or) {
        r = a | sb;
    } else if constexpr (o == ShiftedOp::Eor) {
        r = a ^ sb;
    } else {
        r = a & static_cast<T>(~sb);
    }
    SetX(v, op->d, r);
    NEXT_ACC(r);
}

template<typename T, ShiftedOp o>
Handler ShiftedOperandHandler(ShiftedOperandKind kind) {
    switch (kind) {
    case ShiftedOperandKind::LSL:
        return H_ShiftedOperand<T, o, ShiftedOperandKind::LSL>;
    case ShiftedOperandKind::LSR:
        return H_ShiftedOperand<T, o, ShiftedOperandKind::LSR>;
    case ShiftedOperandKind::ASR:
        return H_ShiftedOperand<T, o, ShiftedOperandKind::ASR>;
    }
    return nullptr;
}

enum class ImmShift { LSL, LSR, ASR, ROR };

template<typename T, ImmShift k, typename RecT = Op, bool kAcc = false, Handler kNext = nullptr>
IH_EXTERN_R(H_ShiftImm) {
    (void)s;
    const RecT* const op = reinterpret_cast<const RecT*>(op_);
    const T x = (kAcc ? static_cast<T>(pacc) : static_cast<T>(X(v, op->a)));
    const u32 n = static_cast<u32>(op->c);
    T r;
    if constexpr (k == ImmShift::LSL) {
        r = static_cast<T>(x << n);
    } else if constexpr (k == ImmShift::LSR) {
        r = static_cast<T>(x >> n);
    } else if constexpr (k == ImmShift::ASR) {
        r = static_cast<T>(static_cast<std::make_signed_t<T>>(x) >> n);
    } else {
        r = std::rotr(x, static_cast<int>(n));
    }
    SetX(v, op->d, r);
    NEXT_ACC(r);
}

template<typename T, ShiftedOp o, typename RecT = Op, bool kAcc = false, Handler kNext = nullptr>
IH_EXTERN_R(H_LogicalImm) {
    (void)s;
    const RecT* const op = reinterpret_cast<const RecT*>(op_);
    const T a = (kAcc ? static_cast<T>(pacc) : static_cast<T>(X(v, op->a)));
    const T b = static_cast<T>(op->imm);
    T r;
    if constexpr (o == ShiftedOp::And) {
        r = a & b;
    } else if constexpr (o == ShiftedOp::Or) {
        r = a | b;
    } else if constexpr (o == ShiftedOp::Eor) {
        r = a ^ b;
    } else {
        r = a & static_cast<T>(~b);
    }
    SetX(v, op->d, r);
    NEXT_ACC(r);
}

template<typename T>
bool LowerShiftImm(LowerContext& ctx, IR::Inst* inst, ImmShift kind) {
    const IR::Value amount = inst->GetArg(1);
    if (!amount.IsImmediate()) {
        return false;
    }
    constexpr u32 width = sizeof(T) * 8;
    u32 n = static_cast<u32>(amount.GetImmediateAsU64() & 0xff);
    if (kind == ImmShift::ROR) {
        n %= width;
    } else if (n >= width) {
        return false;
    }
    Handler fn;
    switch (kind) {
    case ImmShift::LSL:
        fn = H_ShiftImm<T, ImmShift::LSL>;
        break;
    case ImmShift::LSR:
        fn = H_ShiftImm<T, ImmShift::LSR>;
        break;
    case ImmShift::ASR:
        fn = H_ShiftImm<T, ImmShift::ASR>;
        break;
    default:
        fn = H_ShiftImm<T, ImmShift::ROR>;
        break;
    }
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.c = static_cast<Off>(n);
    return true;
}

template<Handler fn, typename T, ImmShift kind>
void LowerShift64(LowerContext& ctx, IR::Inst* inst) {
    if (!LowerShiftImm<T>(ctx, inst, kind)) {
        LowerBinary(ctx, inst, fn);
    }
}

template<Handler kNext = nullptr>
static void H_RorAnd64_C(const Op* op, Frame v, State* s, u64 pacc) INTERP_CC {
    SetX(v, op->d, std::rotr(X(v, op->a), op->c) & op->imm);
    NEXT();
}
constexpr Handler H_RorAnd64 = H_RorAnd64_C<>;
template<Handler kNext = nullptr>
static void H_RorAnd32_C(const Op* op, Frame v, State* s, u64 pacc) INTERP_CC {
    SetW(v, op->d, std::rotr(W(v, op->a), op->c) & static_cast<u32>(op->imm));
    NEXT();
}
constexpr Handler H_RorAnd32 = H_RorAnd32_C<>;

template<Handler fn>
void Unary(LowerContext& ctx, IR::Inst* inst) {
    LowerUnary(ctx, inst, fn);
}
template<Handler fn>
void Binary(LowerContext& ctx, IR::Inst* inst) {
    LowerBinary(ctx, inst, fn);
}

void LowerMostSignificantWord(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    const Off e = ctx.PseudoDst(inst, Opcode::GetCarryFromOp);
    Op& op = ctx.Emit(H_MostSignificantWord);
    op.d = d;
    op.a = a;
    op.e = e;
}

void LowerTestBit(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(1).IsImmediate());
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(H_TestBit);
    op.d = d;
    op.a = a;
    op.e = inst->GetArg(1).GetU8();
}

void LowerConditionalSelect(LowerContext& ctx, IR::Inst* inst) {
    if (inst->GetOpcode() != Opcode::ConditionalSelectNZCV) {
        const bool is64 = inst->GetOpcode() == Opcode::ConditionalSelect64;
        const IR::Value vb = inst->GetArg(1);
        const IR::Value vc = inst->GetArg(2);
        const auto fits = [&](const IR::Value& x) {
            return x.IsImmediate() && (is64 ? static_cast<s64>(x.GetU64()) == static_cast<s32>(x.GetU64()) : true);
        };
        const bool b_imm = fits(vb);
        const bool c_imm = fits(vc);
        if (b_imm || c_imm) {
            const auto field = [&](const IR::Value& x, bool imm, std::size_t i) -> Off {
                if (!imm) {
                    return ctx.Arg(inst, i);
                }
                return is64 ? static_cast<Off>(static_cast<s32>(x.GetU64())) : static_cast<Off>(x.GetU32());
            };
            const Off b = field(vb, b_imm, 1);
            const Off c = field(vc, c_imm, 2);
            const Off d = ctx.Dst(inst);
            Handler fn;
            if (is64) {
                fn = b_imm ? (c_imm ? H_ConditionalSelectImm<true, true, true> : H_ConditionalSelectImm<true, true, false>)
                           : H_ConditionalSelectImm<true, false, true>;
            } else {
                fn = b_imm ? (c_imm ? H_ConditionalSelectImm<false, true, true> : H_ConditionalSelectImm<false, true, false>)
                           : H_ConditionalSelectImm<false, false, true>;
            }
            Op& op = ctx.Emit(fn);
            op.d = d;
            op.b = b;
            op.c = c;
            op.e = CondMask(inst->GetArg(0).GetCond());
            return;
        }
    }
    const Off b = ctx.Arg(inst, 1);
    const Off c = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(inst->GetOpcode() == Opcode::ConditionalSelect32 ? H_ConditionalSelect32 : H_ConditionalSelect);
    op.d = d;
    op.b = b;
    op.c = c;
    op.e = CondMask(inst->GetArg(0).GetCond());
}

template<Handler plain, Handler with_carry>
void LowerShift32(LowerContext& ctx, IR::Inst* inst) {
    IR::Inst* const carry_inst = inst->GetAssociatedPseudoOperation(Opcode::GetCarryFromOp);
    if (!carry_inst) {
        constexpr ImmShift kind = plain == H_LSL32 ? ImmShift::LSL : plain == H_LSR32 ? ImmShift::LSR : plain == H_ASR32 ? ImmShift::ASR : ImmShift::ROR;
        if (LowerShiftImm<u32>(ctx, inst, kind)) {
            return;
        }
    }
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off c = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    const Off e = ctx.PseudoDst(inst, Opcode::GetCarryFromOp);
    Op& op = ctx.Emit(carry_inst ? with_carry : plain);
    op.d = d;
    op.a = a;
    op.b = b;
    op.c = c;
    op.e = e;
}

void LowerASR64(LowerContext& ctx, IR::Inst* inst) {
    if (LowerShiftImm<u64>(ctx, inst, ImmShift::ASR)) {
        return;
    }
    LowerBinary(ctx, inst, inst->GetArg(1).IsImmediate() ? H_ASR64Clamp : H_ASR64Mod);
}

void LowerRRX(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    const Off e = ctx.PseudoDst(inst, Opcode::GetCarryFromOp);
    Op& op = ctx.Emit(H_RRX);
    op.d = d;
    op.a = a;
    op.b = b;
    op.e = e;
}

template<Handler plain, Handler overflow>
void LowerAddSub(LowerContext& ctx, IR::Inst* inst) {
    IR::Inst* const nzcv_inst = inst->GetAssociatedPseudoOperation(Opcode::GetNZCVFromOp);
    IR::Inst* const overflow_inst = inst->GetAssociatedPseudoOperation(Opcode::GetOverflowFromOp);
    if (!nzcv_inst && !overflow_inst && inst->GetArg(2).IsImmediate()) {
        const bool is_add = plain == H_Add32 || plain == H_Add64;
        const bool is_64 = plain == H_Add64 || plain == H_Sub64;
        if (inst->GetArg(2).GetU1() != is_add) {
            const IR::Value b = inst->GetArg(1);
            const Off a = ctx.Arg(inst, 0);
            if (b.IsImmediate()) {
                const u64 imm = is_64 ? b.GetU64() : b.GetU32();
                const Off d = ctx.Dst(inst);
                Op& op = ctx.Emit(is_64 ? H_Add64Imm : H_Add32Imm);
                op.d = d;
                op.a = a;
                op.imm = is_add ? imm : u64(0) - imm;
                return;
            }
            if (const auto shifted = ctx.FusedShift(inst)) {
                const auto kind = static_cast<ShiftedOperandKind>(shifted->second >> 8);
                const Handler fn = is_add && is_64 && kind == ShiftedOperandKind::LSL ? H_Add64Lsl
                                 : is_64 ? (is_add ? ShiftedOperandHandler<u64, ShiftedOp::Add>(kind) : ShiftedOperandHandler<u64, ShiftedOp::Sub>(kind))
                                         : (is_add ? ShiftedOperandHandler<u32, ShiftedOp::Add>(kind) : ShiftedOperandHandler<u32, ShiftedOp::Sub>(kind));
                const Off rb = ctx.ValueSlot(shifted->first);
                const Off d = ctx.Dst(inst);
                Op& op = ctx.Emit(fn);
                op.d = d;
                op.a = a;
                op.b = rb;
                op.c = static_cast<Off>(shifted->second & 0xff);
                return;
            }
            const Off rb = ctx.Arg(inst, 1);
            const Off d = ctx.Dst(inst);
            Op& op = ctx.Emit(is_add ? (is_64 ? H_Add64Reg : H_Add32Reg) : (is_64 ? H_Sub64Reg : H_Sub32Reg));
            op.d = d;
            op.a = a;
            op.b = rb;
            return;
        }
    }
    if (nzcv_inst && !overflow_inst) {
        constexpr bool is_add = plain == H_Add32 || plain == H_Add64;
        constexpr bool is_64 = plain == H_Add64 || plain == H_Sub64;
        const IR::Value carry = inst->GetArg(2);
        const bool plain_carry = carry.IsImmediate() && carry.GetU1() != is_add;
        const IR::Value b = inst->GetArg(1);
        const Off a = ctx.Arg(inst, 0);
        if (plain_carry && b.IsImmediate()) {
            const Off d = ctx.DstIfRead(inst);
            const Off e = ctx.PseudoDst(inst, Opcode::GetNZCVFromOp);
            Op& op = ctx.Emit(H_AddSubFlags<is_64, !is_add, CarryIn::Plain, true>);
            op.d = d;
            op.a = a;
            op.w[1] = is_64 ? b.GetU64() : b.GetU32();
            op.e = e;
            return;
        }
        const Off rb = ctx.Arg(inst, 1);
        const Off c = plain_carry ? ctx.Discard() : ctx.Arg(inst, 2);
        const Off d = ctx.DstIfRead(inst);
        const Off e = ctx.PseudoDst(inst, Opcode::GetNZCVFromOp);
        Op& op = ctx.Emit(plain_carry ? H_AddSubFlags<is_64, !is_add, CarryIn::Plain, false>
                                      : H_AddSubFlags<is_64, !is_add, CarryIn::Operand, false>);
        op.d = d;
        op.a = a;
        op.b = rb;
        op.c = c;
        op.e = e;
        return;
    }
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off c = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Handler fn = plain;
    Off e = ctx.Discard();
    if (overflow_inst) {
        ASSERT(overflow != nullptr && !nzcv_inst);
        ASSERT(inst->GetArg(2).IsImmediate() && !inst->GetArg(2).GetU1());
        e = ctx.PseudoDst(inst, Opcode::GetOverflowFromOp);
        fn = overflow;
    }
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    op.c = c;
    op.e = e;
}

template<Handler plain>
Handler ShiftedLogicalHandler(ShiftedOperandKind kind) {
    if constexpr (plain == H_And64) {
        return ShiftedOperandHandler<u64, ShiftedOp::And>(kind);
    } else if constexpr (plain == H_And32) {
        return ShiftedOperandHandler<u32, ShiftedOp::And>(kind);
    } else if constexpr (plain == H_Or64) {
        return ShiftedOperandHandler<u64, ShiftedOp::Or>(kind);
    } else if constexpr (plain == H_Or32) {
        return ShiftedOperandHandler<u32, ShiftedOp::Or>(kind);
    } else if constexpr (plain == H_Eor64) {
        return ShiftedOperandHandler<u64, ShiftedOp::Eor>(kind);
    } else if constexpr (plain == H_Eor32) {
        return ShiftedOperandHandler<u32, ShiftedOp::Eor>(kind);
    } else if constexpr (plain == H_AndNot64) {
        return ShiftedOperandHandler<u64, ShiftedOp::AndNot>(kind);
    } else if constexpr (plain == H_AndNot32) {
        return ShiftedOperandHandler<u32, ShiftedOp::AndNot>(kind);
    } else {
        return nullptr;
    }
}

template<Handler plain>
Handler LogicalImmHandler() {
    if constexpr (plain == H_And64) {
        return H_LogicalImm<u64, ShiftedOp::And>;
    } else if constexpr (plain == H_And32) {
        return H_LogicalImm<u32, ShiftedOp::And>;
    } else if constexpr (plain == H_Or64) {
        return H_LogicalImm<u64, ShiftedOp::Or>;
    } else if constexpr (plain == H_Or32) {
        return H_LogicalImm<u32, ShiftedOp::Or>;
    } else if constexpr (plain == H_Eor64) {
        return H_LogicalImm<u64, ShiftedOp::Eor>;
    } else if constexpr (plain == H_Eor32) {
        return H_LogicalImm<u32, ShiftedOp::Eor>;
    } else if constexpr (plain == H_AndNot64) {
        return H_LogicalImm<u64, ShiftedOp::AndNot>;
    } else if constexpr (plain == H_AndNot32) {
        return H_LogicalImm<u32, ShiftedOp::AndNot>;
    } else {
        return nullptr;
    }
}

template<Handler plain, Handler flags, bool unary>
void LowerLogical(LowerContext& ctx, IR::Inst* inst) {
    if (const auto shifted = ctx.FusedShift(inst); shifted && !unary && !inst->GetArg(1).IsImmediate()) {
        const Off a = ctx.Arg(inst, 0);
        const Off rb = ctx.ValueSlot(shifted->first);
        const Off d = ctx.Dst(inst);
        Op& op = ctx.Emit(ShiftedLogicalHandler<plain>(static_cast<ShiftedOperandKind>(shifted->second >> 8)));
        op.d = d;
        op.a = a;
        op.b = rb;
        op.c = static_cast<Off>(shifted->second & 0xff);
        return;
    }
    if constexpr (plain == H_And64 || plain == H_And32) {
        if (const auto rotated = ctx.FusedShift(inst)) {
            const Off a = ctx.ValueSlot(rotated->first);
            const Off d = ctx.Dst(inst);
            Op& op = ctx.Emit(plain == H_And64 ? H_RorAnd64 : H_RorAnd32);
            op.d = d;
            op.a = a;
            op.c = static_cast<Off>(rotated->second);
            op.imm = inst->GetArg(1).GetImmediateAsU64();
            return;
        }
    }
    IR::Inst* const nz_inst = inst->GetAssociatedPseudoOperation(Opcode::GetNZFromOp);
    IR::Inst* const nzcv_inst = inst->GetAssociatedPseudoOperation(Opcode::GetNZCVFromOp);
    if constexpr (!unary) {
        if (!nz_inst && !nzcv_inst && inst->GetArg(1).IsImmediate()) {
            if (const Handler fn = LogicalImmHandler<plain>()) {
                const Off a = ctx.Arg(inst, 0);
                const Off d = ctx.Dst(inst);
                Op& op = ctx.Emit(fn);
                op.d = d;
                op.a = a;
                op.imm = inst->GetArg(1).GetImmediateAsU64();
                return;
            }
        }
    }
    if constexpr (plain == H_And64 || plain == H_And32) {
        if (!unary && (nz_inst || nzcv_inst) && inst->GetArg(1).IsImmediate()) {
            const Off a = ctx.Arg(inst, 0);
            const Off d = ctx.DstIfRead(inst);
            const Off e = nz_inst ? ctx.PseudoDst(inst, Opcode::GetNZFromOp) : ctx.PseudoDst(inst, Opcode::GetNZCVFromOp);
            Op& op = ctx.Emit(plain == H_And64 ? H_AndFlagsImm<u64> : H_AndFlagsImm<u32>);
            op.d = d;
            op.a = a;
            op.w[1] = plain == H_And64 ? inst->GetArg(1).GetU64() : inst->GetArg(1).GetU32();
            op.e = e;
            return;
        }
    }
    const Off a = ctx.Arg(inst, 0);
    const Off b = unary ? a : ctx.Arg(inst, 1);
    const Off d = ctx.DstIfRead(inst);
    Off e = ctx.Discard();
    if (nz_inst) {
        e = ctx.PseudoDst(inst, Opcode::GetNZFromOp);
    } else if (nzcv_inst) {
        e = ctx.PseudoDst(inst, Opcode::GetNZCVFromOp);
    }
    Op& op = ctx.Emit((nz_inst || nzcv_inst) ? flags : plain);
    op.d = d;
    op.a = a;
    op.b = b;
    op.e = e;
}

template<Handler fn>
void LowerExtract(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(2).IsImmediate());
    Op& op = LowerBinary(ctx, inst, fn);
    op.e = inst->GetArg(2).GetU8();
}

template<Handler fn>
void LowerReplicateBit(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(1).IsImmediate());
    Op& op = LowerUnary(ctx, inst, fn);
    op.e = inst->GetArg(1).GetU8();
}

}

Handler TestThenBranch(Handler fn) {
    if (fn == H_IsZero32) {
        return H_IsZero32Branch;
    }
    if (fn == H_IsZero64) {
        return H_IsZero64Branch;
    }
    if (fn == H_TestBit) {
        return H_TestBitBranch;
    }
    return nullptr;
}

struct FlagsBranchVariants {
    Handler plain, branch, links;
};
#define FLAGS_IF(is64, sub, carry, imm)                                                                                  \
    FlagsBranchVariants{H_AddSubFlags<is64, sub, CarryIn::carry, imm>, H_AddSubFlagsIf<is64, sub, CarryIn::carry, imm, false>, \
                        H_AddSubFlagsIf<is64, sub, CarryIn::carry, imm, true>}
static const FlagsBranchVariants flags_branch_variants[] = {
    FLAGS_IF(true, true, Plain, true),   FLAGS_IF(true, true, Plain, false),   FLAGS_IF(true, true, Operand, false),
    FLAGS_IF(false, true, Plain, true),  FLAGS_IF(false, true, Plain, false),  FLAGS_IF(false, true, Operand, false),
    FLAGS_IF(true, false, Plain, true),  FLAGS_IF(true, false, Plain, false),  FLAGS_IF(true, false, Operand, false),
    FLAGS_IF(false, false, Plain, true), FLAGS_IF(false, false, Plain, false), FLAGS_IF(false, false, Operand, false),
    {H_And64Flags, H_AndFlagsIf<u64, false>, H_AndFlagsIf<u64, true>},
    {H_And32Flags, H_AndFlagsIf<u32, false>, H_AndFlagsIf<u32, true>},
    {H_AndFlagsImm<u64>, H_AndFlagsIf<u64, false, true>, H_AndFlagsIf<u64, true, true>},
    {H_AndFlagsImm<u32>, H_AndFlagsIf<u32, false, true>, H_AndFlagsIf<u32, true, true>},
};
#undef FLAGS_IF

Handler FlagsThenBranch(Handler fn) {
    for (const auto& variants : flags_branch_variants) {
        if (fn == variants.plain) {
            return variants.branch;
        }
    }
    return nullptr;
}

Handler BranchThenLinks(Handler fn, std::size_t& first_link) {
    for (const auto& variants : flags_branch_variants) {
        if (fn == variants.branch) {
            first_link = 2;
            return variants.links;
        }
    }
    first_link = 3;
    if (fn == H_IsZero32Branch) {
        return H_IsZero32Links;
    }
    if (fn == H_IsZero64Branch) {
        return H_IsZero64Links;
    }
    if (fn == H_TestBitBranch) {
        return H_TestBitLinks;
    }
    first_link = 2;
    if (const Handler links = CompareBranchLinks(fn)) {
        return links;
    }
    return CheckBitBranchLinks(fn);
}

bool PackTestExit(const Op* op, bool acc, CompactExit& out) {
    const auto two_links = [&](u32 then_link, u32 else_link) {
        out.links = {then_link, else_link};
        out.num_links = 2;
        out.covered = std::max(then_link, else_link) + 1;
        return true;
    };
    if (!FitsU16(op->a)) {
        return false;
    }
    if (op->fn == H_IsZero32Links || op->fn == H_IsZero64Links || op->fn == H_TestBitLinks) {
        out.record.fn = op->fn == H_IsZero32Links ? (acc ? H_IsZeroExit32<true> : H_IsZeroExit32<false>)
                      : op->fn == H_IsZero64Links ? (acc ? H_IsZeroExit64<true> : H_IsZeroExit64<false>)
                                                  : (acc ? H_TestBitExit<true> : H_TestBitExit<false>);
        out.record.a = static_cast<u16>(op->a);
        out.record.b = op->fn == H_TestBitLinks ? static_cast<u16>(op->e) : 0;
        return two_links(3, 4);
    }

    struct Form {
        Handler links;
        bool imm;
        bool is64;
        ExitTable handlers;
    };
    static const std::array<Form, 8> forms{{
        {H_AddSubFlagsIf<true, true, CarryIn::Plain, true, true>, true, true, MakeExitTable<true, ExitOp::Sub, true>()},
        {H_AddSubFlagsIf<true, true, CarryIn::Plain, false, true>, false, true, MakeExitTable<true, ExitOp::Sub, false>()},
        {H_AddSubFlagsIf<false, true, CarryIn::Plain, true, true>, true, false, MakeExitTable<false, ExitOp::Sub, true>()},
        {H_AddSubFlagsIf<false, true, CarryIn::Plain, false, true>, false, false, MakeExitTable<false, ExitOp::Sub, false>()},
        {H_AndFlagsIf<u64, true, true>, true, true, MakeExitTable<true, ExitOp::And, true>()},
        {H_AndFlagsIf<u64, true, false>, false, true, MakeExitTable<true, ExitOp::And, false>()},
        {H_AndFlagsIf<u32, true, true>, true, false, MakeExitTable<false, ExitOp::And, true>()},
        {H_AndFlagsIf<u32, true, false>, false, false, MakeExitTable<false, ExitOp::And, false>()},
    }};
    for (const Form& form : forms) {
        if (op->fn != form.links) {
            continue;
        }
        const u32 cond = ConditionOfMask(op->f);
        const s64 value = form.is64 ? static_cast<s64>(op->w[1]) : static_cast<s32>(op->w[1]);
        if (cond == num_conditions || op->e != static_cast<Off>(offsetof(State, cpsr_nzcv)) || !FitsU16(op->d)
            || (form.imm ? !FitsS32(value) : !FitsU16(op->b))) {
            return false;
        }
        const bool store = op->d != discard_slot;
        out.record.fn = form.handlers[cond][store * 2 + acc];
        out.record.d = static_cast<u16>(op->d);
        out.record.a = static_cast<u16>(op->a);
        if (form.imm) {
            out.record.imm = static_cast<s32>(value);
        } else {
            out.record.b = static_cast<u16>(op->b);
        }
        return two_links(3, 2);
    }
    return false;
}

namespace {

template<typename T, ShiftedOp o, ShiftedOperandKind k>
void RegisterShiftedCompact() {
    RegisterCompactForm(H_ShiftedOperand<T, o, k>, H_ShiftedOperand<T, o, k, OpC>, CompactLayout::DABC);
}

template<typename T, ShiftedOp o>
void RegisterShiftedCompactKinds() {
    RegisterShiftedCompact<T, o, ShiftedOperandKind::LSL>();
    RegisterShiftedCompact<T, o, ShiftedOperandKind::LSR>();
    RegisterShiftedCompact<T, o, ShiftedOperandKind::ASR>();
}

template<typename T>
void RegisterCompactWidth() {
    constexpr CompactLayout imm_layout = sizeof(T) == 8 ? CompactLayout::DAImm : CompactLayout::DAImmTrunc;
    RegisterShiftedCompactKinds<T, ShiftedOp::Add>();
    RegisterShiftedCompactKinds<T, ShiftedOp::Sub>();
    RegisterShiftedCompactKinds<T, ShiftedOp::And>();
    RegisterShiftedCompactKinds<T, ShiftedOp::Or>();
    RegisterShiftedCompactKinds<T, ShiftedOp::Eor>();
    RegisterShiftedCompactKinds<T, ShiftedOp::AndNot>();
    RegisterCompactForm(H_ShiftImm<T, ImmShift::LSL>, H_ShiftImm<T, ImmShift::LSL, OpC>, CompactLayout::DABC);
    RegisterCompactForm(H_ShiftImm<T, ImmShift::LSR>, H_ShiftImm<T, ImmShift::LSR, OpC>, CompactLayout::DABC);
    RegisterCompactForm(H_ShiftImm<T, ImmShift::ASR>, H_ShiftImm<T, ImmShift::ASR, OpC>, CompactLayout::DABC);
    RegisterCompactForm(H_ShiftImm<T, ImmShift::ROR>, H_ShiftImm<T, ImmShift::ROR, OpC>, CompactLayout::DABC);
    RegisterCompactForm(H_LogicalImm<T, ShiftedOp::And>, H_LogicalImm<T, ShiftedOp::And, OpC>, imm_layout);
    RegisterCompactForm(H_LogicalImm<T, ShiftedOp::Or>, H_LogicalImm<T, ShiftedOp::Or, OpC>, imm_layout);
    RegisterCompactForm(H_LogicalImm<T, ShiftedOp::Eor>, H_LogicalImm<T, ShiftedOp::Eor, OpC>, imm_layout);
    RegisterCompactForm(H_LogicalImm<T, ShiftedOp::AndNot>, H_LogicalImm<T, ShiftedOp::AndNot, OpC>, imm_layout);
}

template<typename T, ShiftedOp o>
void RegisterShiftedAcc() {
    RegisterAccForm(H_ShiftedOperand<T, o, ShiftedOperandKind::LSL>, H_ShiftedOperand<T, o, ShiftedOperandKind::LSL, Op, true>);
    RegisterAccForm(H_ShiftedOperand<T, o, ShiftedOperandKind::LSR>, H_ShiftedOperand<T, o, ShiftedOperandKind::LSR, Op, true>);
    RegisterAccForm(H_ShiftedOperand<T, o, ShiftedOperandKind::ASR>, H_ShiftedOperand<T, o, ShiftedOperandKind::ASR, Op, true>);
}

template<typename T>
void RegisterAccWidth() {
    RegisterShiftedAcc<T, ShiftedOp::Add>();
    RegisterShiftedAcc<T, ShiftedOp::Sub>();
    RegisterShiftedAcc<T, ShiftedOp::And>();
    RegisterShiftedAcc<T, ShiftedOp::Or>();
    RegisterShiftedAcc<T, ShiftedOp::Eor>();
    RegisterShiftedAcc<T, ShiftedOp::AndNot>();
    RegisterAccForm(H_ShiftImm<T, ImmShift::LSL>, H_ShiftImm<T, ImmShift::LSL, Op, true>);
    RegisterAccForm(H_ShiftImm<T, ImmShift::LSR>, H_ShiftImm<T, ImmShift::LSR, Op, true>);
    RegisterAccForm(H_ShiftImm<T, ImmShift::ASR>, H_ShiftImm<T, ImmShift::ASR, Op, true>);
    RegisterAccForm(H_ShiftImm<T, ImmShift::ROR>, H_ShiftImm<T, ImmShift::ROR, Op, true>);
    RegisterAccForm(H_LogicalImm<T, ShiftedOp::And>, H_LogicalImm<T, ShiftedOp::And, Op, true>);
    RegisterAccForm(H_LogicalImm<T, ShiftedOp::Or>, H_LogicalImm<T, ShiftedOp::Or, Op, true>);
    RegisterAccForm(H_LogicalImm<T, ShiftedOp::Eor>, H_LogicalImm<T, ShiftedOp::Eor, Op, true>);
    RegisterAccForm(H_LogicalImm<T, ShiftedOp::AndNot>, H_LogicalImm<T, ShiftedOp::AndNot, Op, true>);
}

void RegisterDataProcessingAcc() {
    RegisterAccForm(H_LeastSignificantWord, H_LeastSignificantWord_T<Op, true>);
    RegisterAccForm(H_LeastSignificantHalf, H_LeastSignificantHalf_T<Op, true>);
    RegisterAccForm(H_LeastSignificantByte, H_LeastSignificantByte_T<Op, true>);
    RegisterAccForm(H_LSL32, H_LSL32_T<Op, true>);
    RegisterAccForm(H_LSR32, H_LSR32_T<Op, true>);
    RegisterAccForm(H_LSL64, H_LSL64_T<Op, true>);
    RegisterAccForm(H_LSR64, H_LSR64_T<Op, true>);
    RegisterAccForm(H_ROR64, H_ROR64_T<Op, true>);
    RegisterAccForm(H_Add32Reg, H_Add32Reg_T<Op, true>, true);
    RegisterAccForm(H_Add64Reg, H_Add64Reg_T<Op, true>, true);
    RegisterAccForm(H_Add64Lsl, H_Add64Lsl_T<Op, true>);
    RegisterAccForm(H_Sub32Reg, H_Sub32Reg_T<Op, true>);
    RegisterAccForm(H_Sub64Reg, H_Sub64Reg_T<Op, true>);
    RegisterAccForm(H_Add32Imm, H_Add32Imm_T<Op, true>);
    RegisterAccForm(H_Add64Imm, H_Add64Imm_T<Op, true>);
    RegisterAccForm(H_Mul32, H_Mul32_T<Op, true>, true);
    RegisterAccForm(H_Mul64, H_Mul64_T<Op, true>, true);
    RegisterAccForm(H_SExt8To32, H_SExt8To32_T<Op, true>);
    RegisterAccForm(H_SExt16To32, H_SExt16To32_T<Op, true>);
    RegisterAccForm(H_SExt8To64, H_SExt8To64_T<Op, true>);
    RegisterAccForm(H_SExt16To64, H_SExt16To64_T<Op, true>);
    RegisterAccForm(H_SExt32To64, H_SExt32To64_T<Op, true>);
    RegisterAccForm(H_ZExtTo64, H_ZExtTo64_T<Op, true>);
    RegisterAccForm(H_And32, H_And32_T<Op, true>, true);
    RegisterAccForm(H_And64, H_And64_T<Op, true>, true);
    RegisterAccForm(H_AndNot32, H_AndNot32_T<Op, true>);
    RegisterAccForm(H_AndNot64, H_AndNot64_T<Op, true>);
    RegisterAccForm(H_Eor32, H_Eor32_T<Op, true>, true);
    RegisterAccForm(H_Eor64, H_Eor64_T<Op, true>, true);
    RegisterAccForm(H_Or32, H_Or32_T<Op, true>, true);
    RegisterAccForm(H_Or64, H_Or64_T<Op, true>, true);
    RegisterAccForm(H_Not32, H_Not32_T<Op, true>);
    RegisterAccForm(H_Not64, H_Not64_T<Op, true>);
    RegisterAccWidth<u64>();
    RegisterAccWidth<u32>();
}

void RegisterDataProcessingCompact() {
#define COMPACT(name, rec, layout) RegisterCompactForm(name, name##_T<rec>, CompactLayout::layout)
    COMPACT(H_Add64Reg, OpC, DABC);
    COMPACT(H_Add32Reg, OpC, DABC);
    COMPACT(H_Sub64Reg, OpC, DABC);
    COMPACT(H_Sub32Reg, OpC, DABC);
    COMPACT(H_Add64Lsl, OpC, DABC);
    COMPACT(H_Add64Imm, OpC, DAImm);
    COMPACT(H_Add32Imm, OpC, DAImmTrunc);
    COMPACT(H_Mul32, OpC, DABC);
    COMPACT(H_Mul64, OpC, DABC);
    COMPACT(H_LeastSignificantWord, OpC, DABC);
    COMPACT(H_LeastSignificantHalf, OpC, DABC);
    COMPACT(H_LeastSignificantByte, OpC, DABC);
    COMPACT(H_SExt8To32, OpC, DABC);
    COMPACT(H_SExt16To32, OpC, DABC);
    COMPACT(H_SExt8To64, OpC, DABC);
    COMPACT(H_SExt16To64, OpC, DABC);
    COMPACT(H_SExt32To64, OpC, DABC);
    COMPACT(H_ZExtTo64, OpC, DABC);
    COMPACT(H_ConditionalSelect32, OpCEa, DEBC);
    COMPACT(H_ConditionalSelect, OpCEa, DEBC);
    COMPACT(H_LSL64, OpC, DABC);
    COMPACT(H_LSR64, OpC, DABC);
    COMPACT(H_ROR64, OpC, DABC);
    COMPACT(H_LSL32, OpC, DABC);
    COMPACT(H_LSR32, OpC, DABC);
    COMPACT(H_And32, OpC, DABC);
    COMPACT(H_And64, OpC, DABC);
    COMPACT(H_AndNot32, OpC, DABC);
    COMPACT(H_AndNot64, OpC, DABC);
    COMPACT(H_Eor32, OpC, DABC);
    COMPACT(H_Eor64, OpC, DABC);
    COMPACT(H_Or32, OpC, DABC);
    COMPACT(H_Or64, OpC, DABC);
    COMPACT(H_Not32, OpC, DABC);
    COMPACT(H_Not64, OpC, DABC);
#undef COMPACT
    RegisterCompactWidth<u64>();
    RegisterCompactWidth<u32>();
}

}

void RegisterDataProcessing(LowerFn* t) {
    RegisterDataProcessingCompact();
    RegisterDataProcessingAcc();
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(GetCFlagFromNZCV, Unary<H_GetCFlagFromNZCV>);
    REG(NZCVFromPackedFlags, Unary<H_ZExtTo64>);
    REG(Pack2x32To1x64, Binary<H_Pack2x32To1x64>);
    REG(Pack2x64To1x128, Binary<H_Pack2x64To1x128>);
    REG(LeastSignificantWord, Unary<H_LeastSignificantWord>);
    REG(LeastSignificantHalf, Unary<H_LeastSignificantHalf>);
    REG(LeastSignificantByte, Unary<H_LeastSignificantByte>);
    REG(MostSignificantWord, LowerMostSignificantWord);
    REG(MostSignificantBit, Unary<H_MostSignificantBit>);
    REG(IsZero32, Unary<H_IsZero32>);
    REG(IsZero64, Unary<H_IsZero64>);
    REG(TestBit, LowerTestBit);
    REG(ConditionalSelect32, LowerConditionalSelect);
    REG(ConditionalSelect64, LowerConditionalSelect);
    REG(ConditionalSelectNZCV, LowerConditionalSelect);
    REG(LogicalShiftLeft32, (LowerShift32<H_LSL32, H_LSL32C>));
    REG(LogicalShiftRight32, (LowerShift32<H_LSR32, H_LSR32C>));
    REG(ArithmeticShiftRight32, (LowerShift32<H_ASR32, H_ASR32C>));
    REG(BitRotateRight32, (LowerShift32<H_ROR32, H_ROR32C>));
    REG(LogicalShiftLeft64, (LowerShift64<H_LSL64, u64, ImmShift::LSL>));
    REG(LogicalShiftRight64, (LowerShift64<H_LSR64, u64, ImmShift::LSR>));
    REG(ArithmeticShiftRight64, LowerASR64);
    REG(BitRotateRight64, (LowerShift64<H_ROR64, u64, ImmShift::ROR>));
    REG(RotateRightExtended, LowerRRX);
    REG(LogicalShiftLeftMasked32, Binary<H_LSLMasked32>);
    REG(LogicalShiftLeftMasked64, Binary<H_LSLMasked64>);
    REG(LogicalShiftRightMasked32, Binary<H_LSRMasked32>);
    REG(LogicalShiftRightMasked64, Binary<H_LSRMasked64>);
    REG(ArithmeticShiftRightMasked32, Binary<H_ASRMasked32>);
    REG(ArithmeticShiftRightMasked64, Binary<H_ASRMasked64>);
    REG(RotateRightMasked32, Binary<H_RORMasked32>);
    REG(RotateRightMasked64, Binary<H_RORMasked64>);
    REG(Add32, (LowerAddSub<H_Add32, H_Add32Overflow>));
    REG(Add64, (LowerAddSub<H_Add64, H_Add64Overflow>));
    REG(Sub32, (LowerAddSub<H_Sub32, nullptr>));
    REG(Sub64, (LowerAddSub<H_Sub64, nullptr>));
    REG(Mul32, Binary<H_Mul32>);
    REG(Mul64, Binary<H_Mul64>);
    REG(SignedMultiplyHigh64, Binary<H_SMulH64>);
    REG(UnsignedMultiplyHigh64, Binary<H_UMulH64>);
    REG(UnsignedDiv32, Binary<H_UDiv32>);
    REG(UnsignedDiv64, Binary<H_UDiv64>);
    REG(SignedDiv32, Binary<H_SDiv32>);
    REG(SignedDiv64, Binary<H_SDiv64>);
    REG(And32, (LowerLogical<H_And32, H_And32Flags, false>));
    REG(And64, (LowerLogical<H_And64, H_And64Flags, false>));
    REG(AndNot32, (LowerLogical<H_AndNot32, H_AndNot32Flags, false>));
    REG(AndNot64, (LowerLogical<H_AndNot64, H_AndNot64Flags, false>));
    REG(Eor32, (LowerLogical<H_Eor32, H_Eor32Flags, false>));
    REG(Eor64, (LowerLogical<H_Eor64, H_Eor64Flags, false>));
    REG(Or32, (LowerLogical<H_Or32, H_Or32Flags, false>));
    REG(Or64, (LowerLogical<H_Or64, H_Or64Flags, false>));
    REG(Not32, (LowerLogical<H_Not32, H_Not32Flags, true>));
    REG(Not64, (LowerLogical<H_Not64, H_Not64Flags, true>));
    REG(SignExtendByteToWord, Unary<H_SExt8To32>);
    REG(SignExtendHalfToWord, Unary<H_SExt16To32>);
    REG(SignExtendByteToLong, Unary<H_SExt8To64>);
    REG(SignExtendHalfToLong, Unary<H_SExt16To64>);
    REG(SignExtendWordToLong, Unary<H_SExt32To64>);
    REG(ZeroExtendByteToWord, Unary<H_ZExtTo64>);
    REG(ZeroExtendHalfToWord, Unary<H_ZExtTo64>);
    REG(ZeroExtendByteToLong, Unary<H_ZExtTo64>);
    REG(ZeroExtendHalfToLong, Unary<H_ZExtTo64>);
    REG(ZeroExtendWordToLong, Unary<H_ZExtTo64>);
    REG(ZeroExtendLongToQuad, Unary<H_ZExtLongToQuad>);
    REG(ByteReverseWord, Unary<H_ByteReverseWord>);
    REG(ByteReverseHalf, Unary<H_ByteReverseHalf>);
    REG(ByteReverseDual, Unary<H_ByteReverseDual>);
    REG(CountLeadingZeros32, Unary<H_CLZ32>);
    REG(CountLeadingZeros64, Unary<H_CLZ64>);
    REG(ExtractRegister32, LowerExtract<H_Extract32>);
    REG(ExtractRegister64, LowerExtract<H_Extract64>);
    REG(ReplicateBit32, LowerReplicateBit<H_ReplicateBit32>);
    REG(ReplicateBit64, LowerReplicateBit<H_ReplicateBit64>);
    REG(MaxSigned32, Binary<H_MaxS32>);
    REG(MaxSigned64, Binary<H_MaxS64>);
    REG(MaxUnsigned32, Binary<H_MaxU32>);
    REG(MaxUnsigned64, Binary<H_MaxU64>);
    REG(MinSigned32, Binary<H_MinS32>);
    REG(MinSigned64, Binary<H_MinS64>);
    REG(MinUnsigned32, Binary<H_MinU32>);
    REG(MinUnsigned64, Binary<H_MinU64>);
#undef REG
}

void AddDataFusedPairs(AddFused add) {
    constexpr Handler lsw = H_LeastSignificantWord_T<OpC, false>;
    constexpr Handler add64lsl = H_Add64Lsl_T<OpC, false>;
    constexpr Handler add64lsl_acc = H_Add64Lsl_T<Op, true>;
    constexpr Handler add32imm = H_Add32Imm_T<OpC, false>;
    constexpr Handler add64imm = H_Add64Imm_T<OpC, false>;
    constexpr Handler subs32 = H_AddSubFlags<false, true, CarryIn::Plain, false>;
    constexpr Handler and32imm = H_LogicalImm<u32, ShiftedOp::And, OpC, false>;
    add(lsw, sizeof(OpC), add64lsl, H_LeastSignificantWord_T<OpC, false, add64lsl>);
    add(add64lsl, sizeof(OpC), lsw, H_Add64Lsl_T<OpC, false, lsw>);
    add(add32imm, sizeof(OpC), subs32, H_Add32Imm_T<OpC, false, subs32>);
    add(H_RorAnd32, sizeof(Op), and32imm, H_RorAnd32_C<and32imm>);
    add(and32imm, sizeof(OpC), add32imm, H_LogicalImm<u32, ShiftedOp::And, OpC, false, add32imm>);
    add(add64lsl_acc, sizeof(Op), add64lsl, H_Add64Lsl_T<Op, true, add64lsl>);
    add(subs32, sizeof(Op), add64lsl, H_AddSubFlags<false, true, CarryIn::Plain, false, add64lsl>);
    add(add64imm, sizeof(OpC), add64imm, H_Add64Imm_T<OpC, false, add64imm>);
    constexpr Handler sext = H_SExt32To64_T<OpC, false>;
    constexpr Handler mul64_acc = H_Mul64_T<Op, true>;
    constexpr Handler add64imm_acc = H_Add64Imm_T<Op, true>;
    add(sext, sizeof(OpC), mul64_acc, H_SExt32To64_T<OpC, false, mul64_acc>);
    add(sext, sizeof(OpC), sext, H_SExt32To64_T<OpC, false, sext>);
    add(H_ShiftImm<u64, ImmShift::LSL, Op, true>, sizeof(Op), add64imm_acc, H_ShiftImm<u64, ImmShift::LSL, Op, true, add64imm_acc>);

    constexpr Handler add64reg = H_Add64Reg_T<OpC, false>;
    constexpr Handler add64reg_acc = H_Add64Reg_T<Op, true>;
    constexpr Handler add32reg = H_Add32Reg_T<OpC, false>;
    constexpr Handler add32reg_acc = H_Add32Reg_T<Op, true>;
    constexpr Handler sub32reg = H_Sub32Reg_T<OpC, false>;
    constexpr Handler mul64 = H_Mul64_T<OpC, false>;
    constexpr Handler exit_ne = H_FlagsExit<true, ExitOp::Sub, false, 1, false, false>;
    constexpr Handler exit_ls_acc = H_FlagsExit<true, ExitOp::Sub, false, 9, false, true>;
    constexpr Handler cmp64 = H_AddSubFlags<true, true, CarryIn::Plain, false>;
    constexpr Handler and_links = H_AndFlagsIf<u64, true, true>;
    constexpr Handler test_bit = H_TestBitExit<false>;
    constexpr Handler setx = H_SetX_T<OpCE, false>;
    add(add64imm, sizeof(OpC), exit_ne, H_Add64Imm_T<OpC, false, exit_ne>);
    add(add64imm, sizeof(OpC), exit_ls_acc, H_Add64Imm_T<OpC, false, exit_ls_acc>);
    add(add64imm, sizeof(OpC), cmp64, H_Add64Imm_T<OpC, false, cmp64>);
    add(add64reg, sizeof(OpC), add64reg, H_Add64Reg_T<OpC, false, add64reg>);
    add(add64reg, sizeof(OpC), and_links, H_Add64Reg_T<OpC, false, and_links>);
    add(add64reg_acc, sizeof(Op), setx, H_Add64Reg_T<Op, true, setx>);
    add(add32reg, sizeof(OpC), add32reg, H_Add32Reg_T<OpC, false, add32reg>);
    add(add32reg, sizeof(OpC), add32reg_acc, H_Add32Reg_T<OpC, false, add32reg_acc>);
    add(add32reg, sizeof(OpC), sub32reg, H_Add32Reg_T<OpC, false, sub32reg>);
    add(sub32reg, sizeof(OpC), add32reg, H_Sub32Reg_T<OpC, false, add32reg>);
    add(add32imm, sizeof(OpC), add32imm, H_Add32Imm_T<OpC, false, add32imm>);
    add(mul64, sizeof(OpC), mul64, H_Mul64_T<OpC, false, mul64>);
    add(mul64, sizeof(OpC), H_RorAnd64, H_Mul64_T<OpC, false, H_RorAnd64>);
    add(mul64_acc, sizeof(Op), H_RorAnd64, H_Mul64_T<Op, true, H_RorAnd64>);
    add(H_RorAnd64, sizeof(Op), H_RorAnd64, H_RorAnd64_C<H_RorAnd64>);
    add(H_RorAnd64, sizeof(Op), add32reg, H_RorAnd64_C<add32reg>);
    add(H_RorAnd64, sizeof(Op), sub32reg, H_RorAnd64_C<sub32reg>);
    add(H_GetW_T<OpCE, false>, sizeof(OpCE), test_bit, H_GetW_T<OpCE, false, test_bit>);

    constexpr Handler sext_mul = H_SExt32To64_T<OpC, false, mul64_acc>;
    add(sext, sizeof(OpC), sext_mul, H_SExt32To64_T<OpC, false, sext_mul>);

    constexpr Handler add64reg_and = H_Add64Reg_T<OpC, false, and_links>;
    constexpr Handler add64imm_exit = H_Add64Imm_T<OpC, false, exit_ne>;
    constexpr Handler add64imm_add64imm_exit = H_Add64Imm_T<OpC, false, add64imm_exit>;
    add(add64reg, sizeof(OpC), add64reg_and, H_Add64Reg_T<OpC, false, add64reg_and>);
    add(add64imm, sizeof(OpC), add64imm_exit, add64imm_add64imm_exit);

    constexpr Handler shift_acc = H_ShiftImm<u64, ImmShift::LSL, Op, true>;
    constexpr Handler add64imm_acc_dispatch = H_Add64Imm_T<Op, true, T_SetPCDispatch64_T<OpC>>;
    add(shift_acc, sizeof(Op), add64imm_acc_dispatch, H_ShiftImm<u64, ImmShift::LSL, Op, true, add64imm_acc_dispatch>);

    constexpr Handler mul64_mul64 = H_Mul64_T<OpC, false, mul64>;
    constexpr Handler mul64_mul64_mul64 = H_Mul64_T<OpC, false, mul64_mul64>;
    add(mul64, sizeof(OpC), mul64_mul64, mul64_mul64_mul64);
    add(mul64, sizeof(OpC), mul64_mul64_mul64, H_Mul64_T<OpC, false, mul64_mul64_mul64>);
    constexpr Handler ror_ror = H_RorAnd64_C<H_RorAnd64>;
    constexpr Handler ror_ror_ror = H_RorAnd64_C<ror_ror>;
    add(H_RorAnd64, sizeof(Op), ror_ror, ror_ror_ror);
    add(H_RorAnd64, sizeof(Op), ror_ror_ror, H_RorAnd64_C<ror_ror_ror>);
    add(mul64, sizeof(OpC), add64reg_acc, H_Mul64_T<OpC, false, add64reg_acc>);
}

}
