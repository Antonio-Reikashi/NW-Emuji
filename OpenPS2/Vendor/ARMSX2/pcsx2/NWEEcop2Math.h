// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <arm_neon.h>
#include <cstdint>
namespace NWEEcop2Math {
#pragma STDC FENV_ACCESS ON
#pragma clang fp contract(off)
using u32 = std::uint32_t;
static inline uint32x4_t All(u32 v) { return vdupq_n_u32(v); }
static inline uint32x4_t Not(uint32x4_t v) { return vmvnq_u32(v); }
static inline uint32x4_t Active(unsigned mask) {
    const u32 weights[4]={8,4,2,1};
    return vtstq_u32(All(mask),vld1q_u32(weights));
}
template<unsigned Bit> static inline uint32x4_t BoothWindow(uint32x4_t b) {
    if constexpr (Bit == 0) return vandq_u32(vshlq_n_u32(b,1),All(7));
    else return vandq_u32(vshrq_n_u32(b,Bit*2-1),All(7));
}
template<unsigned Bit> static inline uint32x4_t BoothPartial(uint32x4_t a,uint32x4_t b) {
    const uint32x4_t w=BoothWindow<Bit>(b);
    const uint32x4_t shifted=vshlq_n_u32(a,Bit*2);
    const uint32x4_t twice=vorrq_u32(vceqq_u32(w,All(3)),vceqq_u32(w,All(4)));
    uint32x4_t value=vaddq_u32(shifted,vandq_u32(twice,shifted));
    const uint32x4_t negative=vandq_u32(vcgeq_u32(w,All(4)),vcleq_u32(w,All(6)));
    value=veorq_u32(value,vandq_u32(negative,All(0u-(1u<<(Bit*2)))));
    const uint32x4_t nonzero=vandq_u32(vcgeq_u32(w,All(1)),vcleq_u32(w,All(6)));
    return vandq_u32(nonzero,value);
}
template<unsigned Bit> static inline uint32x4_t BoothCorrection(uint32x4_t b) {
    const uint32x4_t w=BoothWindow<Bit>(b);
    return vandq_u32(vandq_u32(vcgeq_u32(w,All(4)),vcleq_u32(w,All(6))),All(1u<<(Bit*2)));
}
static inline uint32x4_t CarrySave(uint32x4_t a,uint32x4_t b,uint32x4_t c,uint32x4_t& carry) {
    const uint32x4_t u=veorq_u32(a,b);
    carry=vshlq_n_u32(vorrq_u32(vandq_u32(u,c),vandq_u32(a,b)),1);
    return veorq_u32(u,c);
}
__attribute__((noinline,cold)) static uint32x4_t BoothBorrow(uint32x4_t a,uint32x4_t b,uint32x4_t full_low) {
    const auto p0=BoothPartial<0>(a,b),p1=BoothPartial<1>(a,b),p2=BoothPartial<2>(a,b),p3=BoothPartial<3>(a,b);
    const auto p4=BoothPartial<4>(a,b),p5=BoothPartial<5>(a,b),p6=BoothPartial<6>(a,b),p7=BoothPartial<7>(a,b);
    uint32x4_t c0,c1,c2,c3,c4,c5;
    const auto s0=CarrySave(p1,p2,p3,c0);
    const auto s1=CarrySave(vandq_u32(p4,All(~0x7ffu)),vandq_u32(p5,All(~0xfffu)),p6,c1);
    const auto hi1=vorrq_u32(vorrq_u32(c1,BoothCorrection<6>(b)),vandq_u32(p5,All(0x800)));
    const auto row7=vorrq_u32(p7,vaddq_u32(vandq_u32(p5,All(0x400)),BoothCorrection<5>(b)));
    const auto s2=CarrySave(p0,s0,c0,c2),s3=CarrySave(row7,s1,hi1,c3),s4=CarrySave(c2,s3,c3,c4),s5=CarrySave(s2,s4,c4,c5);
    const auto lo=vandq_u32(s5,All(~0x7fffu));
    const auto hi=vandq_u32(vaddq_u32(c5,BoothCorrection<7>(b)),All(~0x7fffu));
    return vandq_u32(veorq_u32(vaddq_u32(lo,hi),full_low),All(0x8000));
}
__attribute__((always_inline)) static inline uint32x4_t Deficit(uint32x4_t fs,uint32x4_t ft,uint64x2_t product_lo,uint64x2_t product_hi,uint32x4_t eligible) {
    const auto low=vcombine_u32(vmovn_u64(product_lo),vmovn_u64(product_hi));
    const auto norm=vcombine_u32(vmovn_u64(vshrq_n_u64(product_lo,47)),vmovn_u64(vshrq_n_u64(product_hi,47)));
    const auto tail_mask=vbslq_u32(vceqq_u32(norm,All(0)),All(0x7fffff),All(0xffffff));
    const auto tail=vandq_u32(low,tail_mask);
    const auto candidates=vandq_u32(eligible,vandq_u32(vcltq_u32(tail,All(0x8000)),Not(vceqq_u32(vandq_u32(ft,All(0xffff)),All(0)))));
    if (vmaxvq_u32(candidates)==0) return All(0);
    const auto a=vorrq_u32(vandq_u32(fs,All(0x7fffff)),All(0x800000));
    const auto b=vorrq_u32(vandq_u32(ft,All(0x7fffff)),All(0x800000));
    const auto borrow=BoothBorrow(a,b,low);
    return vandq_u32(candidates,Not(vceqq_u32(borrow,All(0))));
}
static inline void GuardAdd(uint32x4_t& a,uint32x4_t& b,bool subtract) {
    const auto ea=vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(a,23),All(255)));
    const auto eb=vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(b,23),All(255)));
    const auto diff=vsubq_s32(ea,eb),neg=vnegq_s32(diff);
    const auto zero=vdupq_n_s32(0);
    const auto sign=All(0x80000000u);
    const auto b_shift=vandq_u32(vcgeq_s32(diff,vdupq_n_s32(2)),vcltq_s32(diff,vdupq_n_s32(25)));
    const auto a_shift=vandq_u32(vcgeq_s32(neg,vdupq_n_s32(2)),vcltq_s32(neg,vdupq_n_s32(25)));
    const auto b_count=vbslq_s32(b_shift,vsubq_s32(diff,vdupq_n_s32(1)),zero);
    const auto a_count=vbslq_s32(a_shift,vsubq_s32(neg,vdupq_n_s32(1)),zero);
    b=vbslq_u32(b_shift,vandq_u32(b,vshlq_u32(All(~0u),b_count)),b);
    a=vbslq_u32(a_shift,vandq_u32(a,vshlq_u32(All(~0u),a_count)),a);
    b=vbslq_u32(vcgeq_s32(diff,vdupq_n_s32(25)),vandq_u32(b,sign),b);
    a=vbslq_u32(vcleq_s32(diff,vdupq_n_s32(-25)),vandq_u32(a,sign),a);
    if (subtract) b=veorq_u32(b,sign);
}

__attribute__((always_inline)) static inline bool Mul(uint32x4_t a, uint32x4_t b, uint32x4_t active, uint32x4_t& out) {
    const auto ma=vorrq_u32(vandq_u32(a,All(0x7fffff)),All(0x800000));
    const auto mb=vorrq_u32(vandq_u32(b,All(0x7fffff)),All(0x800000));
    const auto lo=vmull_u32(vget_low_u32(ma),vget_low_u32(mb));
    const auto hi=vmull_u32(vget_high_u32(ma),vget_high_u32(mb));
    const auto norm=vcombine_u32(vmovn_u64(vshrq_n_u64(lo,47)),vmovn_u64(vshrq_n_u64(hi,47)));
    const auto ea=vandq_u32(vshrq_n_u32(a,23),All(255)),eb=vandq_u32(vshrq_n_u32(b,23),All(255));
    const auto e=vaddq_s32(vsubq_s32(vreinterpretq_s32_u32(vaddq_u32(ea,eb)),vdupq_n_s32(127)),vreinterpretq_s32_u32(norm));
    const auto zero=vandq_u32(active,vorrq_u32(vceqq_u32(ea,All(0)),vceqq_u32(eb,All(0))));
    const auto normal=vandq_u32(active,vandq_u32(vandq_u32(vcgtq_u32(ea,All(0)),vcgtq_u32(eb,All(0))),
        vandq_u32(vandq_u32(vcleq_u32(ea,All(254)),vcleq_u32(eb,All(254))),
        vandq_u32(vcgeq_s32(e,vdupq_n_s32(2)),vcleq_s32(e,vdupq_n_s32(252))))));
    if(vminvq_u32(vorrq_u32(vorrq_u32(normal,zero),Not(active)))!=~0u) return false;
    const auto af=vreinterpretq_f32_u32(vandq_u32(a,normal)),bf=vreinterpretq_f32_u32(vandq_u32(b,normal));
    auto bits=vreinterpretq_u32_f32(vmulq_f32(af,bf));
    bits=vsubq_u32(bits,vandq_u32(Deficit(a,b,lo,hi,normal),All(1)));
    out=vandq_u32(vbslq_u32(zero,vandq_u32(veorq_u32(a,b),All(0x80000000)),bits),active);
    return true;
}
__attribute__((always_inline)) static inline bool Add(uint32x4_t a,uint32x4_t b,bool subtract,uint32x4_t active,uint32x4_t& out) {
    GuardAdd(a,b,subtract);
    a=vandq_u32(a,active);b=vandq_u32(b,active);
    const auto ea=vandq_u32(vshrq_n_u32(a,23),All(255)),eb=vandq_u32(vshrq_n_u32(b,23),All(255));
    const auto az=vceqq_u32(ea,All(0)),bz=vceqq_u32(eb,All(0));
    const auto as=vorrq_u32(az,vandq_u32(vcgeq_u32(ea,All(25)),vcleq_u32(ea,All(250))));
    const auto bs=vorrq_u32(bz,vandq_u32(vcgeq_u32(eb,All(25)),vcleq_u32(eb,All(250))));
    if(vminvq_u32(vandq_u32(as,bs))!=~0u) return false;
    a=vbslq_u32(az,vandq_u32(a,All(0x80000000)),a);
    b=vbslq_u32(bz,vandq_u32(b,All(0x80000000)),b);
    out=vandq_u32(vreinterpretq_u32_f32(vaddq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b))),active);
    return true;
}
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
static inline uint32x4_t NormalExponent(uint32x4_t v) { return vandq_u32(vshrq_n_u32(v,23),All(255)); }
__attribute__((always_inline)) static inline bool NormalMul(uint32x4_t a,uint32x4_t b,uint32x4_t active,uint32x4_t& out) {
    const auto ea=NormalExponent(a),eb=NormalExponent(b);
    const auto zero=vandq_u32(active,vorrq_u32(vceqq_u32(ea,All(0)),vceqq_u32(eb,All(0))));
    const auto finite=vandq_u32(vcleq_u32(vsubq_u32(ea,All(1)),All(253)),vcleq_u32(vsubq_u32(eb,All(1)),All(253)));
    const auto bounded=vcleq_u32(vsubq_u32(vaddq_u32(ea,eb),All(128)),All(251));
    const auto normal=vandq_u32(active,vandq_u32(finite,bounded));
    if(vminvq_u32(vorrq_u32(vorrq_u32(normal,zero),Not(active)))!=~0u) return false;
    const auto bits=vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(vandq_u32(a,normal)),vreinterpretq_f32_u32(vandq_u32(b,normal))));
    out=vandq_u32(vbslq_u32(zero,vandq_u32(veorq_u32(a,b),All(0x80000000)),bits),active);
    return true;
}
__attribute__((always_inline)) static inline bool NormalAdd(uint32x4_t a,uint32x4_t b,bool subtract,uint32x4_t active,uint32x4_t& out) {
    if (subtract) b=veorq_u32(b,All(0x80000000u));
    a=vandq_u32(a,active);b=vandq_u32(b,active);
    const auto ea=NormalExponent(a),eb=NormalExponent(b);
    const auto az=vceqq_u32(ea,All(0)),bz=vceqq_u32(eb,All(0));
    const auto as=vorrq_u32(az,vcleq_u32(vsubq_u32(ea,All(24)),All(228)));
    const auto bs=vorrq_u32(bz,vcleq_u32(vsubq_u32(eb,All(24)),All(228)));
    if(vminvq_u32(vandq_u32(as,bs))!=~0u) return false;
    a=vbslq_u32(az,vandq_u32(a,All(0x80000000)),a);
    b=vbslq_u32(bz,vandq_u32(b,All(0x80000000)),b);
    out=vandq_u32(vreinterpretq_u32_f32(vaddq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b))),active);
    return true;
}
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
alignas(16) inline constexpr u32 kActiveLanes[16][4]={
    {0,0,0,0},{0,0,0,~0u},{0,0,~0u,0},{0,0,~0u,~0u},{0,~0u,0,0},{0,~0u,0,~0u},{0,~0u,~0u,0},{0,~0u,~0u,~0u},
    {~0u,0,0,0},{~0u,0,0,~0u},{~0u,0,~0u,0},{~0u,0,~0u,~0u},{~0u,~0u,0,0},{~0u,~0u,0,~0u},{~0u,~0u,~0u,0},{~0u,~0u,~0u,~0u}};
static inline uint32x4_t ActiveOf(unsigned mask) { return vld1q_u32(kActiveLanes[mask]); }
__attribute__((always_inline)) static inline uint32x4_t NormalMulLanes(uint32x4_t a,uint32x4_t b,uint32x4_t active,uint32x4_t& out) {
    const auto ea=NormalExponent(a),eb=NormalExponent(b);
    const auto zero=vandq_u32(active,vceqzq_u32(vminq_u32(ea,eb)));
    const auto finite=vcleq_u32(vmaxq_u32(vsubq_u32(ea,All(1)),vsubq_u32(eb,All(1))),All(253));
    const auto bounded=vcleq_u32(vsubq_u32(vaddq_u32(ea,eb),All(128)),All(251));
    const auto normal=vandq_u32(active,vandq_u32(finite,bounded));
    const auto bits=vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(vandq_u32(a,normal)),vreinterpretq_f32_u32(vandq_u32(b,normal))));
    out=vorrq_u32(vbicq_u32(bits,zero),vandq_u32(zero,vandq_u32(veorq_u32(a,b),All(0x80000000u))));
    return vbicq_u32(active,vorrq_u32(normal,zero));
}
__attribute__((always_inline)) static inline uint32x4_t NormalAddLanes(uint32x4_t a,uint32x4_t b,bool subtract,uint32x4_t active,uint32x4_t& out) {
    if (subtract) b=veorq_u32(b,All(0x80000000u));
    a=vandq_u32(a,active);b=vandq_u32(b,active);
    const auto ea=NormalExponent(a),eb=NormalExponent(b);
    const auto az=vceqzq_u32(ea),bz=vceqzq_u32(eb);
    const auto as=vorrq_u32(az,vcleq_u32(vsubq_u32(ea,All(24)),All(228)));
    const auto bs=vorrq_u32(bz,vcleq_u32(vsubq_u32(eb,All(24)),All(228)));
    a=vbicq_u32(a,vandq_u32(az,All(0x7fffffffu)));
    b=vbicq_u32(b,vandq_u32(bz,All(0x7fffffffu)));
    out=vandq_u32(vreinterpretq_u32_f32(vaddq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b))),active);
    return vmvnq_u32(vandq_u32(as,bs));
}
#endif
#endif
static inline u32 Pack(uint32x4_t bits,uint32x4_t active) {
    const u32 weights[4]={8,4,2,1};
    const auto w=vld1q_u32(weights);
    const auto z=vandq_u32(vandq_u32(vceqq_u32(vandq_u32(bits,All(0x7fffffff)),All(0)),active),w);
    const auto s=vandq_u32(vandq_u32(vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(bits),31)),active),vshlq_n_u32(w,4));
    return vaddvq_u32(vorrq_u32(z,s));
}
static inline u32 CauseOnly(uint32x4_t bits,uint32x4_t active) {
    const auto zeros=vandq_u32(vceqq_u32(vandq_u32(bits,All(0x7fffffff)),All(0)),active);
    return (vmaxvq_u32(zeros)!=0) | ((vmaxvq_u32(vandq_u32(bits,active))>>31)<<1);
}
static inline u32 Cause(u32 packed) { return ((packed&15)?1:0)|((packed&240)?2:0); }
}
