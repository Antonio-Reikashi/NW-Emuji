// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWStaticVuNormalKnownMask.h"
#ifndef NW_NOJIT_VU_NORMAL_KNOWNMASK
#define NW_NOJIT_VU_NORMAL_KNOWNMASK 0
#endif
#if defined(__aarch64__) && defined(__ARM_NEON)
namespace NWStaticVuNormalKnownMask {
#if NW_NOJIT_VU_NORMAL_KNOWNMASK
#ifdef __FAST_MATH__
#error Known-mask Normal prototype requires strict floating-point compilation.
#endif
#pragma STDC FENV_ACCESS ON
#pragma clang fp contract(off)
namespace {
bool Permitted(const Policy& p) {
#if defined(NW_NOJIT_VU_NORMAL_PREVALIDATED) && NW_NOJIT_VU_NORMAL_PREVALIDATED
    return p.prevalidated;
#endif
    using NWStaticVuNormalProfile::Mode;
    if(p.mode!=Mode::NormalJITHybrid||p.vuIndex!=1||p.clampMode!=1||
       p.exactRequiredByGameDB||p.overflowGamefix||p.addSubGamefix)return false;
    std::uint64_t fpcr;
    asm volatile("mrs %0, fpcr":"=r"(fpcr));
    constexpr std::uint64_t traps=(0x1full<<8)|(1ull<<15);
    return (fpcr&traps)==0&&fpcr==p.expectedFPCR;
}
uint32x4_t Exponent(uint32x4_t words) {
    return vandq_u32(vshrq_n_u32(words,23),vdupq_n_u32(255));
}
uint32x4_t Zero(uint32x4_t words) {
    return vceqq_u32(vandq_u32(words,vdupq_n_u32(0x7fffffffu)),vdupq_n_u32(0));
}
uint32x4_t AddDomain(uint32x4_t words) {
    return vorrq_u32(Zero(words),vcleq_u32(vsubq_u32(Exponent(words),vdupq_n_u32(24)),vdupq_n_u32(228)));
}
uint32x4_t FiniteNormalOrZero(uint32x4_t words) {
    return vorrq_u32(Zero(words),vcleq_u32(vsubq_u32(Exponent(words),vdupq_n_u32(1)),vdupq_n_u32(253)));
}
template<bool Accumulating>
uint32x4_t MultiplyDomain(uint32x4_t fs,uint32x4_t ft) {
    constexpr unsigned minimum=Accumulating?151:128, maximum=Accumulating?377:379;
    const uint32x4_t sum=vaddq_u32(Exponent(fs),Exponent(ft));
    const uint32x4_t bounded=vcleq_u32(vsubq_u32(sum,vdupq_n_u32(minimum)),vdupq_n_u32(maximum-minimum));
    return vandq_u32(vandq_u32(FiniteNormalOrZero(fs),FiniteNormalOrZero(ft)),
                    vorrq_u32(vorrq_u32(Zero(fs),Zero(ft)),bounded));
}
bool All(uint32x4_t lanes) {return vminvq_u32(lanes)==0xffffffffu;}
template<unsigned Mask>
uint32x4_t ActiveLanes() {
    static_assert(Mask==7||Mask==8);
    if constexpr(Mask==7)return {0xffffffffu,0xffffffffu,0xffffffffu,0};
    else return {0,0,0,0xffffffffu};
}
template<unsigned Mask>
void PackMasked(float32x4_t value,Result& output) {
    const uint32x4_t active=ActiveLanes<Mask>();
    const uint32x4_t bits=vandq_u32(vreinterpretq_u32_f32(value),active);
    const uint32x4_t sign=vandq_u32(vcltq_s32(vreinterpretq_s32_u32(bits),vdupq_n_s32(0)),active);
    const uint32x4_t zero=vandq_u32(Zero(bits),active);
    const uint32x4_t signWeights={128,64,32,16},zeroWeights={8,4,2,1};
    const unsigned mac=vaddvq_u32(vorrq_u32(vandq_u32(sign,signWeights),vandq_u32(zero,zeroWeights)));
    vst1q_u32(output.bits,bits);
    output.macFlagSZ=static_cast<std::uint16_t>(mac);
    output.statusCauseSZ=((mac&15u)?1u:0u)|((mac&240u)?2u:0u);
    output.stickyOR=std::uint16_t(output.statusCauseSZ)<<6;
}
template<unsigned Operation,unsigned Mask>
bool BinaryKnown(const Policy& p,uint32x4_t fs,uint32x4_t ft,Result& output) {
    const uint32x4_t active=ActiveLanes<Mask>();
    fs=vandq_u32(fs,active);ft=vandq_u32(ft,active);
    if(!Permitted(p))return false;
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
    const uint32x4_t domain=vandq_u32(FiniteNormalOrZero(fs),FiniteNormalOrZero(ft));
#else
    const uint32x4_t domain=Operation==2?MultiplyDomain<false>(fs,ft):vandq_u32(AddDomain(fs),AddDomain(ft));
#endif
    if(!All(domain))return false;
    const float32x4_t a=vreinterpretq_f32_u32(fs),b=vreinterpretq_f32_u32(ft);
    float32x4_t value;
    if constexpr(Operation==0)value=vaddq_f32(a,b);
    else if constexpr(Operation==1)value=vsubq_f32(a,b);
    else value=vmulq_f32(a,b);
    PackMasked<Mask>(value,output);return true;
}
template<bool Subtract,unsigned Mask>
bool AccumulateFinalKnown(const Policy& p,uint32x4_t acc,uint32x4_t fs,uint32x4_t ft,Result& output) {
    const uint32x4_t active=ActiveLanes<Mask>();
    acc=vandq_u32(acc,active);fs=vandq_u32(fs,active);ft=vandq_u32(ft,active);
    if(!Permitted(p))return false;
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
    if(!All(vandq_u32(FiniteNormalOrZero(acc),vandq_u32(FiniteNormalOrZero(fs),FiniteNormalOrZero(ft)))))return false;
#else
    if(!All(vandq_u32(AddDomain(acc),MultiplyDomain<true>(fs,ft))))return false;
#endif
    float32x4_t product=vmulq_f32(vreinterpretq_f32_u32(fs),vreinterpretq_f32_u32(ft));
    asm volatile("":"+w"(product));
    const float32x4_t value=Subtract?vsubq_f32(vreinterpretq_f32_u32(acc),product):
                                       vaddq_f32(vreinterpretq_f32_u32(acc),product);
    PackMasked<Mask>(value,output);return true;
}
}
bool EnabledInThisBuild(){return true;}
bool TryAddXYZ(const Policy&p,uint32x4_t a,uint32x4_t b,Result&r){return BinaryKnown<0,7>(p,a,b,r);}
bool TrySubtractXYZ(const Policy&p,uint32x4_t a,uint32x4_t b,Result&r){return BinaryKnown<1,7>(p,a,b,r);}
bool TryMultiplyXYZ(const Policy&p,uint32x4_t a,uint32x4_t b,Result&r){return BinaryKnown<2,7>(p,a,b,r);}
bool TryAddW(const Policy&p,uint32x4_t a,uint32x4_t b,Result&r){return BinaryKnown<0,8>(p,a,b,r);}
bool TrySubtractW(const Policy&p,uint32x4_t a,uint32x4_t b,Result&r){return BinaryKnown<1,8>(p,a,b,r);}
bool TryMultiplyW(const Policy&p,uint32x4_t a,uint32x4_t b,Result&r){return BinaryKnown<2,8>(p,a,b,r);}
bool TryMaddFinalXYZ(const Policy&p,uint32x4_t c,uint32x4_t a,uint32x4_t b,Result&r){return AccumulateFinalKnown<false,7>(p,c,a,b,r);}
bool TryMsubFinalXYZ(const Policy&p,uint32x4_t c,uint32x4_t a,uint32x4_t b,Result&r){return AccumulateFinalKnown<true,7>(p,c,a,b,r);}
bool TryMaddFinalW(const Policy&p,uint32x4_t c,uint32x4_t a,uint32x4_t b,Result&r){return AccumulateFinalKnown<false,8>(p,c,a,b,r);}
bool TryMsubFinalW(const Policy&p,uint32x4_t c,uint32x4_t a,uint32x4_t b,Result&r){return AccumulateFinalKnown<true,8>(p,c,a,b,r);}
#else
bool EnabledInThisBuild(){return false;}
#define INERT_BINARY(Name) bool Name(const Policy&,uint32x4_t,uint32x4_t,Result&){return false;}
#define INERT_ACCUMULATE(Name) bool Name(const Policy&,uint32x4_t,uint32x4_t,uint32x4_t,Result&){return false;}
INERT_BINARY(TryAddXYZ) INERT_BINARY(TrySubtractXYZ) INERT_BINARY(TryMultiplyXYZ)
INERT_BINARY(TryAddW) INERT_BINARY(TrySubtractW) INERT_BINARY(TryMultiplyW)
INERT_ACCUMULATE(TryMaddFinalXYZ) INERT_ACCUMULATE(TryMsubFinalXYZ)
INERT_ACCUMULATE(TryMaddFinalW) INERT_ACCUMULATE(TryMsubFinalW)
#undef INERT_BINARY
#undef INERT_ACCUMULATE
#endif
}
#endif
