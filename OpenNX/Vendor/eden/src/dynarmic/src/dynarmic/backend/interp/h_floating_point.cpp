// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <bit>
#include <utility>

#include "dynarmic/backend/interp/h_scalar.h"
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

#define IH_SCALAR(name) template<typename RecT, bool kAcc = false, u32 result_bytes = 16, Handler kNext = nullptr> static void name##_T(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC

#define FP_UNARY(name, insn)                                            \
    IH_SCALAR(H_##name##32) { R_OP;                                                   \
        (void)s;                                                        \
        float32x4_t r;                                                  \
        asm volatile(insn " %s0, %s1" : "=w"(r) : "w"(FPA32)); \
        SetResult<result_bytes>(v, op->d, r);                                   \
        NEXT_ACC(Lane0(r));                                             \
    }                                                                   \
    IH_SCALAR(H_##name##64) { R_OP;                                                   \
        (void)s;                                                        \
        float32x4_t r;                                                  \
        asm volatile(insn " %d0, %d1" : "=w"(r) : "w"(FPA64)); \
        SetResult<result_bytes>(v, op->d, r);                                   \
        NEXT_ACC(Lane0(r));                                             \
    }                                                                   \
    constexpr Handler H_##name##32 = H_##name##32_T<Op>;              \
    constexpr Handler H_##name##64 = H_##name##64_T<Op>;

#define FP_BINARY(name, insn)                                                                     \
    IH_SCALAR(H_##name##32) { R_OP;                                                                             \
        (void)s;                                                                                  \
        float32x4_t r;                                                                            \
        asm volatile(insn " %s0, %s1, %s2" : "=w"(r) : "w"(FPA32), "w"(F32(v, op->b))); \
        SetResult<result_bytes>(v, op->d, r);                                                             \
        NEXT_ACC(Lane0(r));                                                                       \
    }                                                                                             \
    IH_SCALAR(H_##name##64) { R_OP;                                                                             \
        (void)s;                                                                                  \
        float32x4_t r;                                                                            \
        asm volatile(insn " %d0, %d1, %d2" : "=w"(r) : "w"(FPA64), "w"(F64(v, op->b))); \
        SetResult<result_bytes>(v, op->d, r);                                                             \
        NEXT_ACC(Lane0(r));                                                                       \
    }                                                                   \
    constexpr Handler H_##name##32 = H_##name##32_T<Op>;              \
    constexpr Handler H_##name##64 = H_##name##64_T<Op>;

#define FP_FMA(name, insn)                                                                                                    \
    IH_SCALAR(H_##name##32) { R_OP;                                                                                                         \
        (void)s;                                                                                                              \
        float32x4_t r;                                                                                                        \
        asm volatile(insn " %s0, %s1, %s2, %s3" : "=w"(r) : "w"(F32(v, op->b)), "w"(F32(v, op->c)), "w"(FPA32)); \
        SetResult<result_bytes>(v, op->d, r);                                                                                         \
        NEXT_ACC(Lane0(r));                                                                                                   \
    }                                                                                                                         \
    IH_SCALAR(H_##name##64) { R_OP;                                                                                                         \
        (void)s;                                                                                                              \
        float32x4_t r;                                                                                                        \
        asm volatile(insn " %d0, %d1, %d2, %d3" : "=w"(r) : "w"(F64(v, op->b)), "w"(F64(v, op->c)), "w"(FPA64)); \
        SetResult<result_bytes>(v, op->d, r);                                                                                         \
        NEXT_ACC(Lane0(r));                                                                                                   \
    }                                                                   \
    constexpr Handler H_##name##32 = H_##name##32_T<Op>;              \
    constexpr Handler H_##name##64 = H_##name##64_T<Op>;

FP_UNARY(FPAbs, "fabs")
FP_UNARY(FPNeg, "fneg")
FP_UNARY(FPSqrt, "fsqrt")
FP_UNARY(FPRecipEstimate, "frecpe")
FP_UNARY(FPRecipExponent, "frecpx")
FP_UNARY(FPRSqrtEstimate, "frsqrte")
FP_UNARY(FRINTN, "frintn")
FP_UNARY(FRINTP, "frintp")
FP_UNARY(FRINTM, "frintm")
FP_UNARY(FRINTZ, "frintz")
FP_UNARY(FRINTA, "frinta")
FP_UNARY(FRINTX, "frintx")

constexpr Handler H_FPAdd32 = H_FPAdd32_T<Op>;
constexpr Handler H_FPAdd64 = H_FPAdd64_T<Op>;
constexpr Handler H_FPSub32 = H_FPSub32_T<Op>;
constexpr Handler H_FPSub64 = H_FPSub64_T<Op>;
constexpr Handler H_FPMul32 = H_FPMul32_T<Op>;
constexpr Handler H_FPMul64 = H_FPMul64_T<Op>;
FP_BINARY(FPDiv, "fdiv")
FP_BINARY(FPMax, "fmax")
FP_BINARY(FPMin, "fmin")
FP_BINARY(FPMaxNumeric, "fmaxnm")
FP_BINARY(FPMinNumeric, "fminnm")
FP_BINARY(FPMulX, "fmulx")
FP_BINARY(FPRecipStepFused, "frecps")
FP_BINARY(FPRSqrtStepFused, "frsqrts")

FP_FMA(FPMulAdd, "fmadd")
FP_FMA(FPMulSub, "fmsub")

#undef FP_UNARY
#undef FP_BINARY
#undef FP_FMA

IH_R(H_FPCompare32) {
    R_OP;
    (void)s;
    u64 nzcv;
    asm volatile("fcmp %s1, %s2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F32(v, op->a)), "w"(F32(v, op->b)) : "cc");
    SetX(v, op->d, static_cast<u32>(nzcv));
    NEXT();
}
constexpr Handler H_FPCompare32 = H_FPCompare32_T<Op>;
IH_R(H_FPCompareE32) {
    R_OP;
    (void)s;
    u64 nzcv;
    asm volatile("fcmpe %s1, %s2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F32(v, op->a)), "w"(F32(v, op->b)) : "cc");
    SetX(v, op->d, static_cast<u32>(nzcv));
    NEXT();
}
constexpr Handler H_FPCompareE32 = H_FPCompareE32_T<Op>;
IH_R(H_FPCompare64) {
    R_OP;
    (void)s;
    u64 nzcv;
    asm volatile("fcmp %d1, %d2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F64(v, op->a)), "w"(F64(v, op->b)) : "cc");
    SetX(v, op->d, static_cast<u32>(nzcv));
    NEXT();
}
constexpr Handler H_FPCompare64 = H_FPCompare64_T<Op>;
IH_R(H_FPCompareE64) {
    R_OP;
    (void)s;
    u64 nzcv;
    asm volatile("fcmpe %d1, %d2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F64(v, op->a)), "w"(F64(v, op->b)) : "cc");
    SetX(v, op->d, static_cast<u32>(nzcv));
    NEXT();
}
constexpr Handler H_FPCompareE64 = H_FPCompareE64_T<Op>;

template<bool is64, bool signal_qnan>
inline u64 CompareZero(Frame v, const Op* op) {
    u64 nzcv;
    if constexpr (is64 && signal_qnan) {
        asm volatile("fcmpe %d1, #0.0\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F64(v, op->a)) : "cc");
    } else if constexpr (is64) {
        asm volatile("fcmp %d1, #0.0\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F64(v, op->a)) : "cc");
    } else if constexpr (signal_qnan) {
        asm volatile("fcmpe %s1, #0.0\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F32(v, op->a)) : "cc");
    } else {
        asm volatile("fcmp %s1, #0.0\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F32(v, op->a)) : "cc");
    }
    return nzcv;
}

template<bool is64, bool signal_qnan>
IH_EXTERN(H_FPCompareZero) {
    (void)s;
    SetX(v, op->d, static_cast<u32>(CompareZero<is64, signal_qnan>(v, op)));
    NEXT();
}

template<bool is64, bool signal_qnan, bool links, bool zero = false>
IH_EXTERN(H_FPCompareIf) {
    u64 nzcv;
    if constexpr (zero) {
        nzcv = CompareZero<is64, signal_qnan>(v, op);
    } else if constexpr (is64 && signal_qnan) {
        asm volatile("fcmpe %d1, %d2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F64(v, op->a)), "w"(F64(v, op->b)) : "cc");
    } else if constexpr (is64) {
        asm volatile("fcmp %d1, %d2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F64(v, op->a)), "w"(F64(v, op->b)) : "cc");
    } else if constexpr (signal_qnan) {
        asm volatile("fcmpe %s1, %s2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F32(v, op->a)), "w"(F32(v, op->b)) : "cc");
    } else {
        asm volatile("fcmp %s1, %s2\n\tmrs %0, nzcv" : "=r"(nzcv) : "w"(F32(v, op->a)), "w"(F32(v, op->b)) : "cc");
    }
    SetX(v, op->d, static_cast<u32>(nzcv));
    if constexpr (links) {
        TAKE_LINK(MaskPassed(static_cast<u32>(nzcv), op->f), op + 3, op + 2);
    } else {
        (void)s;
        if (MaskPassed(static_cast<u32>(nzcv), op->f)) {
            JUMP(op + 3);
        }
        JUMP(op + 2);
    }
}

template<bool is64, bool signal_qnan, bool zero, u32 cond>
inline bool CompareAndTest(Frame v, const OpC* op, u64& nzcv) {
#define COMPARE(num, name, compare, kind, read)                                                                          \
    if constexpr (zero) {                                                                                                \
        asm goto(compare " %" kind "1, #0.0\n\tmrs %0, nzcv\n\tb." name " %l[passed]"                                    \
                 : "=r"(nzcv) : "w"(read(v, op->a)) : "cc" : passed);                                                    \
    } else {                                                                                                             \
        asm goto(compare " %" kind "1, %" kind "2\n\tmrs %0, nzcv\n\tb." name " %l[passed]"                             \
                 : "=r"(nzcv) : "w"(read(v, op->a)), "w"(read(v, op->b)) : "cc" : passed);                               \
    }
#define CONDITION(num, name)                                 \
    if constexpr (cond == num && is64 && signal_qnan) {      \
        COMPARE(num, name, "fcmpe", "d", F64)                \
    } else if constexpr (cond == num && is64) {              \
        COMPARE(num, name, "fcmp", "d", F64)                 \
    } else if constexpr (cond == num && signal_qnan) {       \
        COMPARE(num, name, "fcmpe", "s", F32)                \
    } else if constexpr (cond == num) {                      \
        COMPARE(num, name, "fcmp", "s", F32)                 \
    }
    FOR_EACH_CONDITION(CONDITION)
#undef CONDITION
#undef COMPARE
    return false;
passed:
    return true;
}

template<bool is64, bool signal_qnan, bool zero, u32 cond>
IH_EXTERN_R(H_FPCompareExit) {
    const OpC* const op = reinterpret_cast<const OpC*>(op_);
    u64 nzcv;
    if (CompareAndTest<is64, signal_qnan, zero, cond>(v, op, nzcv)) {
        s->cpsr_nzcv = static_cast<u32>(nzcv);
        FOLLOW_LINK_UNLESS_HALTED(ExitLinks(op));
    }
    s->cpsr_nzcv = static_cast<u32>(nzcv);
    FOLLOW_LINK_UNLESS_HALTED(ExitLinks(op) + 1);
}

template<bool is64, bool signal_qnan, bool zero>
constexpr std::array<Handler, num_conditions> MakeCompareExits() {
    return []<std::size_t... cond>(std::index_sequence<cond...>) {
        return std::array<Handler, num_conditions>{H_FPCompareExit<is64, signal_qnan, zero, cond>...};
    }(std::make_index_sequence<num_conditions>{});
}

IH(H_HalfToDouble) {
    (void)s;
    double r;
    asm volatile("fcvt %d0, %h1" : "=w"(r) : "w"(std::bit_cast<_Float16>(static_cast<u16>(v[op->a].lo))));
    SetF64(v, op->d, r);
    NEXT();
}
IH(H_HalfToSingle) {
    (void)s;
    float r;
    asm volatile("fcvt %s0, %h1" : "=w"(r) : "w"(std::bit_cast<_Float16>(static_cast<u16>(v[op->a].lo))));
    SetF32(v, op->d, r);
    NEXT();
}
IH_R(H_SingleToDouble) {
    R_OP;
    (void)s;
    float32x4_t r;
    asm volatile("fcvt %d0, %s1" : "=w"(r) : "w"(F32(v, op->a)));
    SetZeroExtended(v, op->d, r);
    NEXT();
}
constexpr Handler H_SingleToDouble = H_SingleToDouble_T<Op>;
IH(H_SingleToHalf) {
    (void)s;
    _Float16 r;
    asm volatile("fcvt %h0, %s1" : "=w"(r) : "w"(F32(v, op->a)));
    v[op->d].lo = std::bit_cast<u16>(r);
    NEXT();
}
IH(H_DoubleToHalf) {
    (void)s;
    _Float16 r;
    asm volatile("fcvt %h0, %d1" : "=w"(r) : "w"(F64(v, op->a)));
    v[op->d].lo = std::bit_cast<u16>(r);
    NEXT();
}
IH_R(H_DoubleToSingle) {
    R_OP;
    (void)s;
    float32x4_t r;
    asm volatile("fcvt %s0, %d1" : "=w"(r) : "w"(F64(v, op->a)));
    SetZeroExtended(v, op->d, r);
    NEXT();
}
constexpr Handler H_DoubleToSingle = H_DoubleToSingle_T<Op>;
IH(H_DoubleToSingleOdd) {
    (void)s;
    float32x4_t r;
    asm volatile("fcvtxn %s0, %d1" : "=w"(r) : "w"(F64(v, op->a)));
    SetZeroExtended(v, op->d, r);
    NEXT();
}

template<bool is_signed, std::size_t from, std::size_t to, unsigned fbits>
IH_EXTERN(H_ToFixedZ) {
    (void)s;
    u64 r;
    if constexpr (to == 16) {
        u32 w;
        if constexpr (from == 32) {
            if constexpr (is_signed) {
                asm volatile("fcvtzs %w0, %s1, %2" : "=r"(w) : "w"(F32(v, op->a)), "i"(fbits + 16));
            } else {
                asm volatile("fcvtzu %w0, %s1, %2" : "=r"(w) : "w"(F32(v, op->a)), "i"(fbits + 16));
            }
        } else {
            if constexpr (is_signed) {
                asm volatile("fcvtzs %w0, %d1, %2" : "=r"(w) : "w"(F64(v, op->a)), "i"(fbits + 16));
            } else {
                asm volatile("fcvtzu %w0, %d1, %2" : "=r"(w) : "w"(F64(v, op->a)), "i"(fbits + 16));
            }
        }
        if constexpr (is_signed) {
            const u32 sign = static_cast<u32>(static_cast<s32>(w) >> 31);
            w = w + (sign >> 16);
        }
        r = w >> 16;
    } else if constexpr (to == 32) {
        u32 w;
        if constexpr (fbits == 0) {
            if constexpr (from == 32) {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %w0, %s1" : "=r"(w) : "w"(F32(v, op->a)));
                } else {
                    asm volatile("fcvtzu %w0, %s1" : "=r"(w) : "w"(F32(v, op->a)));
                }
            } else {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %w0, %d1" : "=r"(w) : "w"(F64(v, op->a)));
                } else {
                    asm volatile("fcvtzu %w0, %d1" : "=r"(w) : "w"(F64(v, op->a)));
                }
            }
        } else {
            if constexpr (from == 32) {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %w0, %s1, %2" : "=r"(w) : "w"(F32(v, op->a)), "i"(fbits));
                } else {
                    asm volatile("fcvtzu %w0, %s1, %2" : "=r"(w) : "w"(F32(v, op->a)), "i"(fbits));
                }
            } else {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %w0, %d1, %2" : "=r"(w) : "w"(F64(v, op->a)), "i"(fbits));
                } else {
                    asm volatile("fcvtzu %w0, %d1, %2" : "=r"(w) : "w"(F64(v, op->a)), "i"(fbits));
                }
            }
        }
        r = w;
    } else {
        u64 x;
        if constexpr (fbits == 0) {
            if constexpr (from == 32) {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %x0, %s1" : "=r"(x) : "w"(F32(v, op->a)));
                } else {
                    asm volatile("fcvtzu %x0, %s1" : "=r"(x) : "w"(F32(v, op->a)));
                }
            } else {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %x0, %d1" : "=r"(x) : "w"(F64(v, op->a)));
                } else {
                    asm volatile("fcvtzu %x0, %d1" : "=r"(x) : "w"(F64(v, op->a)));
                }
            }
        } else {
            if constexpr (from == 32) {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %x0, %s1, %2" : "=r"(x) : "w"(F32(v, op->a)), "i"(fbits));
                } else {
                    asm volatile("fcvtzu %x0, %s1, %2" : "=r"(x) : "w"(F32(v, op->a)), "i"(fbits));
                }
            } else {
                if constexpr (is_signed) {
                    asm volatile("fcvtzs %x0, %d1, %2" : "=r"(x) : "w"(F64(v, op->a)), "i"(fbits));
                } else {
                    asm volatile("fcvtzu %x0, %d1, %2" : "=r"(x) : "w"(F64(v, op->a)), "i"(fbits));
                }
            }
        }
        r = x;
    }
    SetX(v, op->d, r);
    NEXT();
}

template<bool is_signed, std::size_t from, std::size_t to, std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeToFixedTable(std::index_sequence<I...>) {
    return {H_ToFixedZ<is_signed, from, to, static_cast<unsigned>(I)>...};
}

#define TO_INT(name, insn)                                                     \
    template<std::size_t from, std::size_t to>                                 \
    IH_EXTERN(H_##name) {                                                      \
        (void)s;                                                               \
        u64 r;                                                                 \
        if constexpr (to == 32) {                                              \
            u32 w;                                                             \
            if constexpr (from == 32) {                                        \
                asm volatile(insn " %w0, %s1" : "=r"(w) : "w"(F32(v, op->a))); \
            } else {                                                           \
                asm volatile(insn " %w0, %d1" : "=r"(w) : "w"(F64(v, op->a))); \
            }                                                                  \
            r = w;                                                             \
        } else {                                                               \
            if constexpr (from == 32) {                                        \
                asm volatile(insn " %x0, %s1" : "=r"(r) : "w"(F32(v, op->a))); \
            } else {                                                           \
                asm volatile(insn " %x0, %d1" : "=r"(r) : "w"(F64(v, op->a))); \
            }                                                                  \
        }                                                                      \
        SetX(v, op->d, r);                                                     \
        NEXT();                                                                \
    }

TO_INT(FCVTNS, "fcvtns")
TO_INT(FCVTPS, "fcvtps")
TO_INT(FCVTMS, "fcvtms")
TO_INT(FCVTAS, "fcvtas")
TO_INT(FCVTNU, "fcvtnu")
TO_INT(FCVTPU, "fcvtpu")
TO_INT(FCVTMU, "fcvtmu")
TO_INT(FCVTAU, "fcvtau")

#undef TO_INT

template<bool is_signed, std::size_t from, std::size_t to, unsigned fbits>
IH_EXTERN(H_FromFixed) {
    (void)s;
    const u64 x = X(v, op->a);
    if (op->imm) {
        WriteHostFPCR(op->imm >> 32);
    }
    if constexpr (from == 16) {
        const u32 w = static_cast<u32>(x) << 16;
        if constexpr (to == 32) {
            float32x4_t r;
            if constexpr (is_signed) {
                asm volatile("scvtf %s0, %w1, %2" : "=w"(r) : "r"(w), "i"(fbits + 16));
            } else {
                asm volatile("ucvtf %s0, %w1, %2" : "=w"(r) : "r"(w), "i"(fbits + 16));
            }
            SetZeroExtended(v, op->d, r);
        } else {
            float32x4_t r;
            if constexpr (is_signed) {
                asm volatile("scvtf %d0, %w1, %2" : "=w"(r) : "r"(w), "i"(fbits + 16));
            } else {
                asm volatile("ucvtf %d0, %w1, %2" : "=w"(r) : "r"(w), "i"(fbits + 16));
            }
            SetZeroExtended(v, op->d, r);
        }
    } else {
#define CVT(rsz, gsz, sgn)                                                                   \
    do {                                                                                     \
        if constexpr (fbits == 0) {                                                          \
            asm volatile(sgn "cvtf %" rsz "0, %" gsz "1" : "=w"(r) : "r"(x));               \
        } else {                                                                             \
            asm volatile(sgn "cvtf %" rsz "0, %" gsz "1, %2" : "=w"(r) : "r"(x), "i"(fbits)); \
        }                                                                                    \
    } while (0)
        if constexpr (to == 32) {
            float32x4_t r;
            if constexpr (from == 32) {
                if constexpr (is_signed) {
                    CVT("s", "w", "s");
                } else {
                    CVT("s", "w", "u");
                }
            } else {
                if constexpr (is_signed) {
                    CVT("s", "x", "s");
                } else {
                    CVT("s", "x", "u");
                }
            }
            SetZeroExtended(v, op->d, r);
        } else {
            float32x4_t r;
            if constexpr (from == 32) {
                if constexpr (is_signed) {
                    CVT("d", "w", "s");
                } else {
                    CVT("d", "w", "u");
                }
            } else {
                if constexpr (is_signed) {
                    CVT("d", "x", "s");
                } else {
                    CVT("d", "x", "u");
                }
            }
            SetZeroExtended(v, op->d, r);
        }
#undef CVT
    }
    if (op->imm) {
        WriteHostFPCR(static_cast<u32>(op->imm));
    }
    NEXT();
}

template<bool is_signed, std::size_t from, std::size_t to, std::size_t... I>
constexpr std::array<Handler, sizeof...(I)> MakeFromFixedTable(std::index_sequence<I...>) {
    return {H_FromFixed<is_signed, from, to, static_cast<unsigned>(I)>...};
}

template<Handler fn>
void Unary(LowerContext& ctx, IR::Inst* inst) {
    LowerUnary(ctx, inst, fn);
}
template<Handler fn>
void Binary(LowerContext& ctx, IR::Inst* inst) {
    LowerBinary(ctx, inst, fn);
}
template<Handler fn>
void Ternary(LowerContext& ctx, IR::Inst* inst) {
    LowerTernary(ctx, inst, fn);
}

FP::FPCR BlockFPCR(LowerContext& ctx) {
    return ctx.BlockFPCR();
}

template<Handler normal, Handler exc>
void LowerCompare(LowerContext& ctx, IR::Inst* inst) {
    const bool exc_on_qnan = inst->GetArg(2).GetU1();
    if (const IR::Value b = inst->GetArg(1); b.IsImmediate() && b.GetImmediateAsU64() == 0) {
        constexpr bool is64 = normal == H_FPCompare64;
        const Off a = ctx.Arg(inst, 0);
        const Off d = ctx.Dst(inst);
        Op& op = ctx.Emit(exc_on_qnan ? H_FPCompareZero<is64, true> : H_FPCompareZero<is64, false>);
        op.d = d;
        op.a = a;
        return;
    }
    LowerBinary(ctx, inst, exc_on_qnan ? exc : normal);
}

template<Handler n, Handler p, Handler m, Handler z, Handler a, Handler x>
void LowerRoundInt(LowerContext& ctx, IR::Inst* inst) {
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(1).GetU8());
    const bool exact = inst->GetArg(2).GetU1();
    Handler fn = nullptr;
    if (exact) {
        ASSERT(BlockFPCR(ctx).RMode() == rounding_mode);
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
    LowerUnary(ctx, inst, fn);
}

IH(H_FPRoundInt16) {
    SpillFPSR(s);
    FP::FPSR fpsr{s->fpsr};
    const auto input = static_cast<u16>(W(v, op->a));
    const auto rounding = static_cast<RoundingMode>(op->g);
    const auto result = FP::FPRoundInt(input, FP::FPCR{static_cast<u32>(op->e)}, rounding, op->h != 0, fpsr);
    SetQ64(v, op->d, static_cast<u16>(result), 0);
    s->fpsr = fpsr.Value();
    WriteHostFPSR(0);
    NEXT();
}

void LowerRoundInt16(LowerContext& ctx, IR::Inst* inst) {
    Op& op = LowerUnary(ctx, inst, H_FPRoundInt16);
    op.e = static_cast<Off>(ctx.BlockFPCR().Value());
    op.g = inst->GetArg(1).GetU8();
    op.h = inst->GetArg(2).GetU1();
}

template<Handler fn>
void LowerConvert(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(static_cast<RoundingMode>(inst->GetArg(1).GetU8()) == BlockFPCR(ctx).RMode());
    LowerUnary(ctx, inst, fn);
}

void LowerDoubleToSingle(LowerContext& ctx, IR::Inst* inst) {
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(1).GetU8());
    if (rounding_mode == RoundingMode::ToOdd) {
        LowerUnary(ctx, inst, H_DoubleToSingleOdd);
        return;
    }
    ASSERT(rounding_mode == BlockFPCR(ctx).RMode());
    LowerUnary(ctx, inst, H_DoubleToSingle);
}

template<bool is_signed, std::size_t from, std::size_t to>
void LowerToFixed(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeToFixedTable<is_signed, from, to>(std::make_index_sequence<(to == 16 ? 17 : to + 1)>{});
    const std::size_t fbits = inst->GetArg(1).GetU8();
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(2).GetU8());
    Handler fn = nullptr;
    if (rounding_mode == RoundingMode::TowardsZero) {
        ASSERT(fbits < table.size());
        fn = table[fbits];
    } else {
        ASSERT(fbits == 0 && to != 16);
        constexpr std::size_t t = to == 16 ? 32 : to;
        switch (rounding_mode) {
        case RoundingMode::ToNearest_TieEven:
            fn = is_signed ? H_FCVTNS<from, t> : H_FCVTNU<from, t>;
            break;
        case RoundingMode::TowardsPlusInfinity:
            fn = is_signed ? H_FCVTPS<from, t> : H_FCVTPU<from, t>;
            break;
        case RoundingMode::TowardsMinusInfinity:
            fn = is_signed ? H_FCVTMS<from, t> : H_FCVTMU<from, t>;
            break;
        case RoundingMode::ToNearest_TieAwayFromZero:
            fn = is_signed ? H_FCVTAS<from, t> : H_FCVTAU<from, t>;
            break;
        default:
            UNREACHABLE();
        }
    }
    LowerUnary(ctx, inst, fn);
}

template<bool is_signed, std::size_t from, std::size_t to>
void LowerFromFixed(LowerContext& ctx, IR::Inst* inst) {
    static constexpr auto table = MakeFromFixedTable<is_signed, from, to>(std::make_index_sequence<(from == 16 ? 17 : from + 1)>{});
    const std::size_t fbits = inst->GetArg(1).GetU8();
    const auto rounding_mode = static_cast<RoundingMode>(inst->GetArg(2).GetU8());
    ASSERT(fbits < table.size());
    Op& op = LowerUnary(ctx, inst, table[fbits]);
    const FP::FPCR block_fpcr = BlockFPCR(ctx);
    if (rounding_mode != block_fpcr.RMode()) {
        FP::FPCR new_fpcr = block_fpcr;
        new_fpcr.RMode(rounding_mode);
        op.imm = (u64(new_fpcr.Value()) << 32) | block_fpcr.Value();
    } else {
        op.imm = 0;
    }
}

}

Handler CompareThenBranch(Handler fn) {
    if (fn == H_FPCompareZero<false, false>) {
        return H_FPCompareIf<false, false, false, true>;
    }
    if (fn == H_FPCompareZero<false, true>) {
        return H_FPCompareIf<false, true, false, true>;
    }
    if (fn == H_FPCompareZero<true, false>) {
        return H_FPCompareIf<true, false, false, true>;
    }
    if (fn == H_FPCompareZero<true, true>) {
        return H_FPCompareIf<true, true, false, true>;
    }
    if (fn == H_FPCompare32) {
        return H_FPCompareIf<false, false, false>;
    }
    if (fn == H_FPCompareE32) {
        return H_FPCompareIf<false, true, false>;
    }
    if (fn == H_FPCompare64) {
        return H_FPCompareIf<true, false, false>;
    }
    if (fn == H_FPCompareE64) {
        return H_FPCompareIf<true, true, false>;
    }
    return nullptr;
}

Handler CompareBranchLinks(Handler fn) {
    if (fn == H_FPCompareIf<false, false, false, true>) {
        return H_FPCompareIf<false, false, true, true>;
    }
    if (fn == H_FPCompareIf<false, true, false, true>) {
        return H_FPCompareIf<false, true, true, true>;
    }
    if (fn == H_FPCompareIf<true, false, false, true>) {
        return H_FPCompareIf<true, false, true, true>;
    }
    if (fn == H_FPCompareIf<true, true, false, true>) {
        return H_FPCompareIf<true, true, true, true>;
    }
    if (fn == H_FPCompareIf<false, false, false>) {
        return H_FPCompareIf<false, false, true>;
    }
    if (fn == H_FPCompareIf<false, true, false>) {
        return H_FPCompareIf<false, true, true>;
    }
    if (fn == H_FPCompareIf<true, false, false>) {
        return H_FPCompareIf<true, false, true>;
    }
    if (fn == H_FPCompareIf<true, true, false>) {
        return H_FPCompareIf<true, true, true>;
    }
    return nullptr;
}

bool PackCompareExit(const Op* op, bool, CompactExit& out) {
    struct Form {
        Handler links;
        bool zero;
        std::array<Handler, num_conditions> handlers;
    };
    static const std::array<Form, 8> forms{{
        {H_FPCompareIf<false, false, true, true>, true, MakeCompareExits<false, false, true>()},
        {H_FPCompareIf<false, true, true, true>, true, MakeCompareExits<false, true, true>()},
        {H_FPCompareIf<true, false, true, true>, true, MakeCompareExits<true, false, true>()},
        {H_FPCompareIf<true, true, true, true>, true, MakeCompareExits<true, true, true>()},
        {H_FPCompareIf<false, false, true>, false, MakeCompareExits<false, false, false>()},
        {H_FPCompareIf<false, true, true>, false, MakeCompareExits<false, true, false>()},
        {H_FPCompareIf<true, false, true>, false, MakeCompareExits<true, false, false>()},
        {H_FPCompareIf<true, true, true>, false, MakeCompareExits<true, true, false>()},
    }};
    for (const Form& form : forms) {
        if (op->fn != form.links) {
            continue;
        }
        const u32 cond = ConditionOfMask(op->f);
        if (cond == num_conditions || op->d != static_cast<Off>(offsetof(State, cpsr_nzcv)) || !FitsU16(op->a)
            || (!form.zero && !FitsU16(op->b))) {
            return false;
        }
        out.record.fn = form.handlers[cond];
        out.record.a = static_cast<u16>(op->a);
        out.record.b = form.zero ? 0 : static_cast<u16>(op->b);
        out.links = {3, 2};
        out.num_links = 2;
        out.covered = 4;
        return true;
    }
    return false;
}

namespace {

struct NarrowEntry {
    IR::Opcode opcode;
    Handler full, full_acc;
    Handler narrow, narrow_acc, compact, compact_acc;
    bool single;
};
#define NARROW(name)                                                                                                         \
    NarrowEntry{Opcode::name##32, H_##name##32, H_##name##32_T<Op, true>, H_##name##32_T<Op, false, 4>,                      \
                H_##name##32_T<Op, true, 4>, H_##name##32_T<OpC, false, 4>, H_##name##32_T<OpC, true, 4>, true},             \
    NarrowEntry{Opcode::name##64, H_##name##64, H_##name##64_T<Op, true>, H_##name##64_T<Op, false, 8>,                      \
                H_##name##64_T<Op, true, 8>, H_##name##64_T<OpC, false, 8>, H_##name##64_T<OpC, true, 8>, false}
constexpr std::array narrow_entries{NARROW(FPAbs), NARROW(FPNeg), NARROW(FPSqrt), NARROW(FPAdd), NARROW(FPSub), NARROW(FPMul), NARROW(FPDiv), NARROW(FPMax), NARROW(FPMin), NARROW(FPMulAdd), NARROW(FPMulSub)};
#undef NARROW

}

bool HasNarrowForm(IR::Opcode op) {
    return std::any_of(narrow_entries.begin(), narrow_entries.end(), [op](const NarrowEntry& e) { return e.opcode == op; });
}

Handler NarrowForm(Handler fn) {
    const auto it = std::find_if(narrow_entries.begin(), narrow_entries.end(), [fn](const NarrowEntry& e) { return e.full == fn; });
    ASSERT(it != narrow_entries.end());
    return it->narrow;
}

bool WritesSingleResult(Handler fn) {
    return std::any_of(narrow_entries.begin(), narrow_entries.end(),
                       [fn](const NarrowEntry& e) { return e.single && (fn == e.narrow || fn == e.narrow_acc); });
}

bool ReadsSingles(Handler fn) {
    return std::any_of(narrow_entries.begin(), narrow_entries.end(),
                       [fn](const NarrowEntry& e) { return e.single && (fn == e.full || fn == e.narrow); });
}

void RegisterFloatingPoint(LowerFn* t) {
    for (const NarrowEntry& e : narrow_entries) {
        RegisterAccForm(e.narrow, e.narrow_acc);
        RegisterCompactForm(e.narrow, e.compact, CompactLayout::DABC);
        RegisterCompactForm(e.narrow_acc, e.compact_acc, CompactLayout::DABC);
    }
    RegisterAccForm(H_FPAbs32, H_FPAbs32_T<Op, true>);
    RegisterAccForm(H_FPAbs64, H_FPAbs64_T<Op, true>);
    RegisterAccForm(H_FPNeg32, H_FPNeg32_T<Op, true>);
    RegisterAccForm(H_FPNeg64, H_FPNeg64_T<Op, true>);
    RegisterAccForm(H_FPSqrt32, H_FPSqrt32_T<Op, true>);
    RegisterAccForm(H_FPSqrt64, H_FPSqrt64_T<Op, true>);
    RegisterAccForm(H_FPRecipEstimate32, H_FPRecipEstimate32_T<Op, true>);
    RegisterAccForm(H_FPRecipEstimate64, H_FPRecipEstimate64_T<Op, true>);
    RegisterAccForm(H_FPRecipExponent32, H_FPRecipExponent32_T<Op, true>);
    RegisterAccForm(H_FPRecipExponent64, H_FPRecipExponent64_T<Op, true>);
    RegisterAccForm(H_FPRSqrtEstimate32, H_FPRSqrtEstimate32_T<Op, true>);
    RegisterAccForm(H_FPRSqrtEstimate64, H_FPRSqrtEstimate64_T<Op, true>);
    RegisterAccForm(H_FRINTN32, H_FRINTN32_T<Op, true>);
    RegisterAccForm(H_FRINTN64, H_FRINTN64_T<Op, true>);
    RegisterAccForm(H_FRINTP32, H_FRINTP32_T<Op, true>);
    RegisterAccForm(H_FRINTP64, H_FRINTP64_T<Op, true>);
    RegisterAccForm(H_FRINTM32, H_FRINTM32_T<Op, true>);
    RegisterAccForm(H_FRINTM64, H_FRINTM64_T<Op, true>);
    RegisterAccForm(H_FRINTZ32, H_FRINTZ32_T<Op, true>);
    RegisterAccForm(H_FRINTZ64, H_FRINTZ64_T<Op, true>);
    RegisterAccForm(H_FRINTA32, H_FRINTA32_T<Op, true>);
    RegisterAccForm(H_FRINTA64, H_FRINTA64_T<Op, true>);
    RegisterAccForm(H_FRINTX32, H_FRINTX32_T<Op, true>);
    RegisterAccForm(H_FRINTX64, H_FRINTX64_T<Op, true>);
    RegisterAccForm(H_FPAdd32, H_FPAdd32_T<Op, true>);
    RegisterAccForm(H_FPAdd64, H_FPAdd64_T<Op, true>);
    RegisterAccForm(H_FPSub32, H_FPSub32_T<Op, true>);
    RegisterAccForm(H_FPSub64, H_FPSub64_T<Op, true>);
    RegisterAccForm(H_FPMul32, H_FPMul32_T<Op, true>);
    RegisterAccForm(H_FPMul64, H_FPMul64_T<Op, true>);
    RegisterAccForm(H_FPDiv32, H_FPDiv32_T<Op, true>);
    RegisterAccForm(H_FPDiv64, H_FPDiv64_T<Op, true>);
    RegisterAccForm(H_FPMax32, H_FPMax32_T<Op, true>);
    RegisterAccForm(H_FPMax64, H_FPMax64_T<Op, true>);
    RegisterAccForm(H_FPMin32, H_FPMin32_T<Op, true>);
    RegisterAccForm(H_FPMin64, H_FPMin64_T<Op, true>);
    RegisterAccForm(H_FPMaxNumeric32, H_FPMaxNumeric32_T<Op, true>);
    RegisterAccForm(H_FPMaxNumeric64, H_FPMaxNumeric64_T<Op, true>);
    RegisterAccForm(H_FPMinNumeric32, H_FPMinNumeric32_T<Op, true>);
    RegisterAccForm(H_FPMinNumeric64, H_FPMinNumeric64_T<Op, true>);
    RegisterAccForm(H_FPMulX32, H_FPMulX32_T<Op, true>);
    RegisterAccForm(H_FPMulX64, H_FPMulX64_T<Op, true>);
    RegisterAccForm(H_FPRecipStepFused32, H_FPRecipStepFused32_T<Op, true>);
    RegisterAccForm(H_FPRecipStepFused64, H_FPRecipStepFused64_T<Op, true>);
    RegisterAccForm(H_FPRSqrtStepFused32, H_FPRSqrtStepFused32_T<Op, true>);
    RegisterAccForm(H_FPRSqrtStepFused64, H_FPRSqrtStepFused64_T<Op, true>);
    RegisterAccForm(H_FPMulAdd32, H_FPMulAdd32_T<Op, true>);
    RegisterAccForm(H_FPMulAdd64, H_FPMulAdd64_T<Op, true>);
    RegisterAccForm(H_FPMulSub32, H_FPMulSub32_T<Op, true>);
    RegisterAccForm(H_FPMulSub64, H_FPMulSub64_T<Op, true>);
#define COMPACT(name) RegisterCompactForm(name, name##_T<OpC>, CompactLayout::DABC)
    COMPACT(H_FPAbs32);
    COMPACT(H_FPAbs64);
    COMPACT(H_FPNeg32);
    COMPACT(H_FPNeg64);
    COMPACT(H_FPSqrt32);
    COMPACT(H_FPSqrt64);
    COMPACT(H_FPRecipEstimate32);
    COMPACT(H_FPRecipEstimate64);
    COMPACT(H_FPRecipExponent32);
    COMPACT(H_FPRecipExponent64);
    COMPACT(H_FPRSqrtEstimate32);
    COMPACT(H_FPRSqrtEstimate64);
    COMPACT(H_FRINTN32);
    COMPACT(H_FRINTN64);
    COMPACT(H_FRINTP32);
    COMPACT(H_FRINTP64);
    COMPACT(H_FRINTM32);
    COMPACT(H_FRINTM64);
    COMPACT(H_FRINTZ32);
    COMPACT(H_FRINTZ64);
    COMPACT(H_FRINTA32);
    COMPACT(H_FRINTA64);
    COMPACT(H_FRINTX32);
    COMPACT(H_FRINTX64);
    COMPACT(H_FPAdd32);
    COMPACT(H_FPAdd64);
    COMPACT(H_FPSub32);
    COMPACT(H_FPSub64);
    COMPACT(H_FPMul32);
    COMPACT(H_FPMul64);
    COMPACT(H_FPDiv32);
    COMPACT(H_FPDiv64);
    COMPACT(H_FPMax32);
    COMPACT(H_FPMax64);
    COMPACT(H_FPMin32);
    COMPACT(H_FPMin64);
    COMPACT(H_FPMaxNumeric32);
    COMPACT(H_FPMaxNumeric64);
    COMPACT(H_FPMinNumeric32);
    COMPACT(H_FPMinNumeric64);
    COMPACT(H_FPMulX32);
    COMPACT(H_FPMulX64);
    COMPACT(H_FPRecipStepFused32);
    COMPACT(H_FPRecipStepFused64);
    COMPACT(H_FPRSqrtStepFused32);
    COMPACT(H_FPRSqrtStepFused64);
    COMPACT(H_FPMulAdd32);
    COMPACT(H_FPMulAdd64);
    COMPACT(H_FPMulSub32);
    COMPACT(H_FPMulSub64);
    COMPACT(H_FPCompare32);
    COMPACT(H_FPCompareE32);
    COMPACT(H_FPCompare64);
    COMPACT(H_FPCompareE64);
    COMPACT(H_SingleToDouble);
    COMPACT(H_DoubleToSingle);
#undef COMPACT
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(FPAbs32, Unary<H_FPAbs32>);
    REG(FPAbs64, Unary<H_FPAbs64>);
    REG(FPAdd32, Binary<H_FPAdd32>);
    REG(FPAdd64, Binary<H_FPAdd64>);
    REG(FPCompare32, (LowerCompare<H_FPCompare32, H_FPCompareE32>));
    REG(FPCompare64, (LowerCompare<H_FPCompare64, H_FPCompareE64>));
    REG(FPDiv32, Binary<H_FPDiv32>);
    REG(FPDiv64, Binary<H_FPDiv64>);
    REG(FPMax32, Binary<H_FPMax32>);
    REG(FPMax64, Binary<H_FPMax64>);
    REG(FPMaxNumeric32, Binary<H_FPMaxNumeric32>);
    REG(FPMaxNumeric64, Binary<H_FPMaxNumeric64>);
    REG(FPMin32, Binary<H_FPMin32>);
    REG(FPMin64, Binary<H_FPMin64>);
    REG(FPMinNumeric32, Binary<H_FPMinNumeric32>);
    REG(FPMinNumeric64, Binary<H_FPMinNumeric64>);
    REG(FPMul32, Binary<H_FPMul32>);
    REG(FPMul64, Binary<H_FPMul64>);
    REG(FPMulAdd32, Ternary<H_FPMulAdd32>);
    REG(FPMulAdd64, Ternary<H_FPMulAdd64>);
    REG(FPMulSub32, Ternary<H_FPMulSub32>);
    REG(FPMulSub64, Ternary<H_FPMulSub64>);
    REG(FPMulX32, Binary<H_FPMulX32>);
    REG(FPMulX64, Binary<H_FPMulX64>);
    REG(FPNeg32, Unary<H_FPNeg32>);
    REG(FPNeg64, Unary<H_FPNeg64>);
    REG(FPRecipEstimate32, Unary<H_FPRecipEstimate32>);
    REG(FPRecipEstimate64, Unary<H_FPRecipEstimate64>);
    REG(FPRecipExponent32, Unary<H_FPRecipExponent32>);
    REG(FPRecipExponent64, Unary<H_FPRecipExponent64>);
    REG(FPRecipStepFused32, Binary<H_FPRecipStepFused32>);
    REG(FPRecipStepFused64, Binary<H_FPRecipStepFused64>);
    REG(FPRoundInt16, LowerRoundInt16);
    REG(FPRoundInt32, (LowerRoundInt<H_FRINTN32, H_FRINTP32, H_FRINTM32, H_FRINTZ32, H_FRINTA32, H_FRINTX32>));
    REG(FPRoundInt64, (LowerRoundInt<H_FRINTN64, H_FRINTP64, H_FRINTM64, H_FRINTZ64, H_FRINTA64, H_FRINTX64>));
    REG(FPRSqrtEstimate32, Unary<H_FPRSqrtEstimate32>);
    REG(FPRSqrtEstimate64, Unary<H_FPRSqrtEstimate64>);
    REG(FPRSqrtStepFused32, Binary<H_FPRSqrtStepFused32>);
    REG(FPRSqrtStepFused64, Binary<H_FPRSqrtStepFused64>);
    REG(FPSqrt32, Unary<H_FPSqrt32>);
    REG(FPSqrt64, Unary<H_FPSqrt64>);
    REG(FPSub32, Binary<H_FPSub32>);
    REG(FPSub64, Binary<H_FPSub64>);
    REG(FPHalfToDouble, LowerConvert<H_HalfToDouble>);
    REG(FPHalfToSingle, LowerConvert<H_HalfToSingle>);
    REG(FPSingleToDouble, LowerConvert<H_SingleToDouble>);
    REG(FPSingleToHalf, LowerConvert<H_SingleToHalf>);
    REG(FPDoubleToHalf, LowerConvert<H_DoubleToHalf>);
    REG(FPDoubleToSingle, LowerDoubleToSingle);
    REG(FPDoubleToFixedS16, (LowerToFixed<true, 64, 16>));
    REG(FPDoubleToFixedS32, (LowerToFixed<true, 64, 32>));
    REG(FPDoubleToFixedS64, (LowerToFixed<true, 64, 64>));
    REG(FPDoubleToFixedU16, (LowerToFixed<false, 64, 16>));
    REG(FPDoubleToFixedU32, (LowerToFixed<false, 64, 32>));
    REG(FPDoubleToFixedU64, (LowerToFixed<false, 64, 64>));
    REG(FPSingleToFixedS16, (LowerToFixed<true, 32, 16>));
    REG(FPSingleToFixedS32, (LowerToFixed<true, 32, 32>));
    REG(FPSingleToFixedS64, (LowerToFixed<true, 32, 64>));
    REG(FPSingleToFixedU16, (LowerToFixed<false, 32, 16>));
    REG(FPSingleToFixedU32, (LowerToFixed<false, 32, 32>));
    REG(FPSingleToFixedU64, (LowerToFixed<false, 32, 64>));
    REG(FPFixedU16ToSingle, (LowerFromFixed<false, 16, 32>));
    REG(FPFixedS16ToSingle, (LowerFromFixed<true, 16, 32>));
    REG(FPFixedU16ToDouble, (LowerFromFixed<false, 16, 64>));
    REG(FPFixedS16ToDouble, (LowerFromFixed<true, 16, 64>));
    REG(FPFixedU32ToSingle, (LowerFromFixed<false, 32, 32>));
    REG(FPFixedS32ToSingle, (LowerFromFixed<true, 32, 32>));
    REG(FPFixedU32ToDouble, (LowerFromFixed<false, 32, 64>));
    REG(FPFixedS32ToDouble, (LowerFromFixed<true, 32, 64>));
    REG(FPFixedU64ToDouble, (LowerFromFixed<false, 64, 64>));
    REG(FPFixedU64ToSingle, (LowerFromFixed<false, 64, 32>));
    REG(FPFixedS64ToDouble, (LowerFromFixed<true, 64, 64>));
    REG(FPFixedS64ToSingle, (LowerFromFixed<true, 64, 32>));
#undef REG
}

void AddFloatingPointFusedPairs(AddFused add) {
    constexpr Handler fma = H_FPMulAdd32_T<Op, true, 16>;
    constexpr Handler mul = H_FPMul32_T<OpC, false, 16>;
    constexpr Handler addf = H_FPAdd32_T<OpC, false, 16>;
    constexpr Handler subf = H_FPSub32_T<OpC, false, 16>;
    constexpr Handler neg = H_FPNeg32_T<Op, true, 16>;
    constexpr Handler mul64 = H_FPMul64_T<OpC, false, 16>;
    add(fma, sizeof(Op), mul, H_FPMulAdd32_T<Op, true, 16, mul>);
    add(addf, sizeof(OpC), subf, H_FPAdd32_T<OpC, false, 16, subf>);
    add(neg, sizeof(Op), fma, H_FPNeg32_T<Op, true, 16, fma>);
    add(mul, sizeof(OpC), fma, H_FPMul32_T<OpC, false, 16, fma>);
    add(subf, sizeof(OpC), addf, H_FPSub32_T<OpC, false, 16, addf>);
    add(mul, sizeof(OpC), neg, H_FPMul32_T<OpC, false, 16, neg>);
    add(mul64, sizeof(OpC), mul64, H_FPMul64_T<OpC, false, 16, mul64>);
    add(mul, sizeof(OpC), mul, H_FPMul32_T<OpC, false, 16, mul>);
    add(addf, sizeof(OpC), addf, H_FPAdd32_T<OpC, false, 16, addf>);
    add(mul, sizeof(OpC), addf, H_FPMul32_T<OpC, false, 16, addf>);

    constexpr Handler mul_add = H_FPMul32_T<OpC, false, 16, addf>;
    constexpr Handler mul_mul = H_FPMul32_T<OpC, false, 16, mul>;
    constexpr Handler add_acc = H_FPAdd32_T<Op, true, 16>;
    constexpr Handler sub64 = H_FPSub64_T<OpC, false, 16>;
    add(addf, sizeof(OpC), mul_add, H_FPAdd32_T<OpC, false, 16, mul_add>);
    add(mul, sizeof(OpC), mul_add, H_FPMul32_T<OpC, false, 16, mul_add>);
    add(mul, sizeof(OpC), mul_mul, H_FPMul32_T<OpC, false, 16, mul_mul>);
    add(mul, sizeof(OpC), add_acc, H_FPMul32_T<OpC, false, 16, add_acc>);
    add(mul64, sizeof(OpC), sub64, H_FPMul64_T<OpC, false, 16, sub64>);
}

}
