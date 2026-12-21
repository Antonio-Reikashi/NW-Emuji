// SPDX-License-Identifier: GPL-2.0-or-later
#include "arm_fp.h"
#define THREAD_LOCAL __thread
extern "C" {
#include <softfloat.h>
}
#undef THREAD_LOCAL
#include <stdexcept>

namespace official_cpu {
namespace {
template<unsigned bits> struct Format;
template<> struct Format<32> {
    static constexpr uint64_t sign=0x80000000,exp=0x7f800000,frac=0x7fffff,quiet=0x400000,nan=0x7fc00000;
};
template<> struct Format<64> {
    static constexpr uint64_t sign=0x8000000000000000ULL,exp=0x7ff0000000000000ULL,frac=0xfffffffffffffULL,quiet=0x8000000000000ULL,nan=0x7ff8000000000000ULL;
};
template<unsigned bits> FPResult calculate(FPArithmetic op,uint64_t a,uint64_t b,uint32_t fpscr,bool exception_on_quiet_nan) {
    using F=Format<bits>;
    const bool fz=fpscr&(1u<<24),dn=fpscr&(1u<<25);
    uint32_t exceptions=0;
    auto nan=[](uint64_t value){return (value&F::exp)==F::exp&&(value&F::frac);};
    auto signaling=[&](uint64_t value){return nan(value)&&!(value&F::quiet);};
    auto flush=[&](uint64_t value){
        if(fz&&!(value&F::exp)&&(value&F::frac)){exceptions|=0x80;return value&F::sign;}
        return value;
    };
    a=flush(a);if(op!=FPArithmetic::sqrt)b=flush(b);
    constexpr uint_fast8_t rounding[]={softfloat_round_near_even,softfloat_round_max,softfloat_round_min,softfloat_round_minMag};
    softfloat_roundingMode=rounding[(fpscr>>22)&3];
    softfloat_detectTininess=softfloat_tininess_beforeRounding;
    softfloat_exceptionFlags=0;
    if(op==FPArithmetic::compare&&(nan(a)||nan(b))) {
        if(exception_on_quiet_nan||signaling(a)||signaling(b))exceptions|=1;
        return {0,exceptions,0x30000000};
    }
    uint64_t result=0;uint32_t nzcv=0;
    if constexpr(bits==32) {
        const float32_t lhs{uint32_t(a)},rhs{uint32_t(b)};
        switch(op) {
        case FPArithmetic::add:result=f32_add(lhs,rhs).v;break;
        case FPArithmetic::sub:result=f32_sub(lhs,rhs).v;break;
        case FPArithmetic::mul:result=f32_mul(lhs,rhs).v;break;
        case FPArithmetic::div:result=f32_div(lhs,rhs).v;break;
        case FPArithmetic::sqrt:result=f32_sqrt(lhs).v;break;
        case FPArithmetic::compare:nzcv=f32_eq(lhs,rhs)?0x60000000:f32_lt_quiet(lhs,rhs)?0x80000000:0x20000000;break;
        }
    } else {
        const float64_t lhs{a},rhs{b};
        switch(op) {
        case FPArithmetic::add:result=f64_add(lhs,rhs).v;break;
        case FPArithmetic::sub:result=f64_sub(lhs,rhs).v;break;
        case FPArithmetic::mul:result=f64_mul(lhs,rhs).v;break;
        case FPArithmetic::div:result=f64_div(lhs,rhs).v;break;
        case FPArithmetic::sqrt:result=f64_sqrt(lhs).v;break;
        case FPArithmetic::compare:nzcv=f64_eq(lhs,rhs)?0x60000000:f64_lt_quiet(lhs,rhs)?0x80000000:0x20000000;break;
        }
    }
    auto status=softfloat_exceptionFlags;
    if(fz&&op!=FPArithmetic::compare&&((status&softfloat_flag_underflow)||(!(result&F::exp)&&(result&F::frac)))) {
        result&=F::sign;
        status=(status&~softfloat_flag_inexact)|softfloat_flag_underflow;
    }
    if(dn&&nan(result))result=F::nan;
    if(status&softfloat_flag_invalid)exceptions|=1;
    if(status&softfloat_flag_infinite)exceptions|=2;
    if(status&softfloat_flag_overflow)exceptions|=4;
    if(status&softfloat_flag_underflow)exceptions|=8;
    if(status&softfloat_flag_inexact)exceptions|=16;
    return {result,exceptions,nzcv};
}
}
FPResult arm_fp(unsigned bits,FPArithmetic op,uint64_t a,uint64_t b,uint32_t fpscr,bool exception_on_quiet_nan) {
    if(fpscr&0x9f00)throw std::runtime_error("Unsupported FPSCR enabled exception traps");
    if(bits==32)return calculate<32>(op,a,b,fpscr,exception_on_quiet_nan);
    if(bits==64)return calculate<64>(op,a,b,fpscr,exception_on_quiet_nan);
    throw std::runtime_error("Unsupported software FP width");
}
}
