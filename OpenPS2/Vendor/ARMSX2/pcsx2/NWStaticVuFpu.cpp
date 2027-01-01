// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWStaticVuFpu.h"
#include "EeFpuModel.h"
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#pragma STDC FENV_ACCESS ON
namespace NWStaticVuFpu {
namespace {
using u32 = std::uint32_t;
using u64 = std::uint64_t;
static inline void Put(Result4& out, unsigned lane, const EeFpuModel::Result& value) {
    out.bits[lane] = value.bits;
    out.overflow |= static_cast<std::uint8_t>(value.overflow ? 1u << lane : 0);
    out.underflow |= static_cast<std::uint8_t>(value.underflow ? 1u << lane : 0);
}
static inline u32 ProductSticky(const Result4& value, unsigned lane) {
    const u32 sign = (value.bits[lane] >> 30) & 2u;
    if (value.overflow & (1u << lane)) return sign | 8u;
    if (value.underflow & (1u << lane)) return sign | 5u;
    return sign | ((value.bits[lane] & 0x7fffffffu) == 0 ? 1u : 0u);
}
#if defined(__aarch64__) && defined(__ARM_NEON)
static inline bool VectorEnvironment() {
    u64 fpcr;
    asm volatile("mrs %0, fpcr" : "=r"(fpcr));
    return (fpcr & ((0x1full << 8) | (1ull << 15))) == 0;
}
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
static inline bool VectorMaskEnvironment(unsigned mask) {
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
    return __builtin_popcount(mask & 15u)>=3 && VectorEnvironment();
#else
    return (mask & 15u)==15u && VectorEnvironment();
#endif
}
#endif
static inline uint32x4_t All(u32 value) { return vdupq_n_u32(value); }
static inline uint32x4_t Not(uint32x4_t value) { return vmvnq_u32(value); }
static inline unsigned LaneMask(uint32x4_t value) {
    alignas(16) u32 lanes[4]; vst1q_u32(lanes, value);
    return (lanes[0] ? 1u : 0u) | (lanes[1] ? 2u : 0u) | (lanes[2] ? 4u : 0u) | (lanes[3] ? 8u : 0u);
}
static inline uint32x4_t MaskVector(unsigned mask) {
    const u32 lanes[4] = {0u - ((mask >> 0) & 1u),0u - ((mask >> 1) & 1u),0u - ((mask >> 2) & 1u),0u - ((mask >> 3) & 1u)};
    return vld1q_u32(lanes);
}
static inline uint64x2_t EeDoubleBits(uint32x2_t value) {
    const uint64x2_t wide = vmovl_u32(value);
    const uint64x2_t exp = vandq_u64(vshrq_n_u64(wide,23),vdupq_n_u64(255));
    const uint64x2_t sign = vshlq_n_u64(vandq_u64(wide,vdupq_n_u64(0x80000000ull)),32);
    const uint64x2_t mantissa = vshlq_n_u64(vandq_u64(wide,vdupq_n_u64(0x7fffff)),29);
    const uint64x2_t exponent = vshlq_n_u64(vaddq_u64(exp,vdupq_n_u64(896)),52);
    const uint64x2_t nonzero_exp = vcgtq_u64(exp,vdupq_n_u64(0));
    return vorrq_u64(sign,vandq_u64(nonzero_exp,vorrq_u64(mantissa,exponent)));
}
struct Pair { float64x2_t low, high; };
static inline Pair EeDouble(uint32x4_t value) {
    return {vreinterpretq_f64_u64(EeDoubleBits(vget_low_u32(value))),vreinterpretq_f64_u64(EeDoubleBits(vget_high_u32(value)))};
}
static inline uint32x4_t Narrow(Pair value) {
    return vreinterpretq_u32_f32(vcombine_f32(vcvt_f32_f64(value.low),vcvt_f32_f64(value.high)));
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
static inline uint32x4_t BoothBorrow(uint32x4_t a,uint32x4_t b,uint32x4_t full_low) {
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
#if defined(NW_NOJIT_VU_SIMD_FORCEINLINE) && NW_NOJIT_VU_SIMD_FORCEINLINE
__attribute__((always_inline))
#endif
static inline uint32x4_t Deficit(uint32x4_t fs,uint32x4_t ft,uint64x2_t product_lo,uint64x2_t product_hi,uint32x4_t eligible) {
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
static inline uint32x4_t NormalRange(Pair value) {
    const auto lo=vmovn_u64(vandq_u64(vshrq_n_u64(vreinterpretq_u64_f64(value.low),52),vdupq_n_u64(2047)));
    const auto hi=vmovn_u64(vandq_u64(vshrq_n_u64(vreinterpretq_u64_f64(value.high),52),vdupq_n_u64(2047)));
    const auto e=vcombine_u32(lo,hi);
    return vandq_u32(vcgeq_u32(e,All(898)),vcleq_u32(e,All(1148)));
}
static inline Pair SafeNarrowValues(Pair value,uint32x4_t safe) {
    const auto low=vmovl_u32(vget_low_u32(safe)),high=vmovl_u32(vget_high_u32(safe));
    const auto low_mask=vcgtq_u64(low,vdupq_n_u64(0)),high_mask=vcgtq_u64(high,vdupq_n_u64(0));
    return {vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(value.low),low_mask)),vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(value.high),high_mask))};
}
#endif
#if defined(NW_NOJIT_VU_SIMD_E255) && NW_NOJIT_VU_SIMD_E255
#if defined(NW_NOJIT_VU_SIMD_E255_VERIFY) && NW_NOJIT_VU_SIMD_E255_VERIFY
template<class F> static inline void VerifyLanes(const Result4& out,unsigned lanes,F scalar) {
    for(unsigned l=0;l<4;++l) if(lanes&(1u<<l)) {
        const auto r=scalar(l);
        const bool ok=r.bits==out.bits[l]&&r.overflow==bool(out.overflow&(1u<<l))&&!r.underflow;
        E255Checks.fetch_add(1,std::memory_order_relaxed);
        if(!ok)E255Mismatches.fetch_add(1,std::memory_order_relaxed);
    }
}
#endif
static inline uint32x4_t DoubleExponent(Pair value) {
    const auto lo=vmovn_u64(vandq_u64(vshrq_n_u64(vreinterpretq_u64_f64(value.low),52),vdupq_n_u64(2047)));
    const auto hi=vmovn_u64(vandq_u64(vshrq_n_u64(vreinterpretq_u64_f64(value.high),52),vdupq_n_u64(2047)));
    return vcombine_u32(lo,hi);
}
static inline uint32x4_t TopBinades(Pair exact,uint32x4_t high,uint32x4_t& over) {
    const auto lmask=vcgtq_u64(vmovl_u32(vget_low_u32(high)),vdupq_n_u64(0));
    const auto hmask=vcgtq_u64(vmovl_u32(vget_high_u32(high)),vdupq_n_u64(0));
    const Pair scaled={vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(vmulq_f64(exact.low,vdupq_n_f64(0x1p-4))),lmask)),
                       vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(vmulq_f64(exact.high,vdupq_n_f64(0x1p-4))),hmask))};
    const auto w=Narrow(scaled);
    const auto wexp=vandq_u32(vshrq_n_u32(w,23),All(255));
    over=vandq_u32(high,vorrq_u32(vcgeq_u32(DoubleExponent(exact),All(1152)),vcgtq_u32(vaddq_u32(wexp,All(4)),All(255))));
    const auto saturated=vorrq_u32(vandq_u32(w,All(0x80000000u)),All(0x7fffffffu));
    return vbslq_u32(over,saturated,vaddq_u32(w,All(4u<<23)));
}
#endif
}
#if defined(NW_NOJIT_VU_SIMD_FORCEINLINE) && NW_NOJIT_VU_SIMD_FORCEINLINE
__attribute__((always_inline))
#endif
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
static inline Result4 Mul4Checked(const u32 fs[4],const u32 ft[4],unsigned mask,bool vector_environment) {
#else
Result4 Mul4(const u32 fs[4],const u32 ft[4],unsigned mask) {
#endif
    Result4 out;mask&=15;
#if defined(__aarch64__) && defined(__ARM_NEON)
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
    if(__builtin_popcount(mask)>=3 && vector_environment) {
#else
    if(__builtin_popcount(mask)>=3 && VectorEnvironment()) {
#endif
#else
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
    if(mask==15 && vector_environment) {
#else
    if(mask==15 && VectorEnvironment()) {
#endif
#endif
        const auto a=vld1q_u32(fs),b=vld1q_u32(ft);
        const auto ma=vorrq_u32(vandq_u32(a,All(0x7fffff)),All(0x800000));
        const auto mb=vorrq_u32(vandq_u32(b,All(0x7fffff)),All(0x800000));
        const auto full_lo=vmull_u32(vget_low_u32(ma),vget_low_u32(mb)),full_hi=vmull_u32(vget_high_u32(ma),vget_high_u32(mb));
        const auto norm=vcombine_u32(vmovn_u64(vshrq_n_u64(full_lo,47)),vmovn_u64(vshrq_n_u64(full_hi,47)));
        const auto ea=vandq_u32(vshrq_n_u32(a,23),All(255)),eb=vandq_u32(vshrq_n_u32(b,23),All(255));
        const auto e=vaddq_s32(vsubq_s32(vreinterpretq_s32_u32(vaddq_u32(ea,eb)),vdupq_n_s32(127)),vreinterpretq_s32_u32(norm));
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
        const auto active=MaskVector(mask);
        const auto safe=vandq_u32(active,vandq_u32(vandq_u32(vcgtq_u32(ea,All(0)),vcgtq_u32(eb,All(0))),vandq_u32(vcgeq_s32(e,vdupq_n_s32(2)),vcleq_s32(e,vdupq_n_s32(252)))));
#else
        const auto safe=vandq_u32(vandq_u32(vcgtq_u32(ea,All(0)),vcgtq_u32(eb,All(0))),vandq_u32(vcgeq_s32(e,vdupq_n_s32(2)),vcleq_s32(e,vdupq_n_s32(252))));
#endif
#if defined(NW_NOJIT_VU_SIMD_EXACT32) && NW_NOJIT_VU_SIMD_EXACT32
        const auto ieee=vandq_u32(safe,vandq_u32(vcleq_u32(ea,All(254)),vcleq_u32(eb,All(254))));
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
        const auto zero=vandq_u32(active,vorrq_u32(vceqq_u32(ea,All(0)),vceqq_u32(eb,All(0))));
        const auto eligible=vorrq_u32(vorrq_u32(ieee,zero),Not(active));
        if(vminvq_u32(eligible)==~0u) {
            const auto af=vreinterpretq_f32_u32(vandq_u32(a,ieee));
            const auto bf=vreinterpretq_f32_u32(vandq_u32(b,ieee));
            auto bits=vreinterpretq_u32_f32(vmulq_f32(af,bf));
            const auto deficit=Deficit(a,b,full_lo,full_hi,ieee);
            bits=vsubq_u32(bits,vandq_u32(deficit,All(1)));
            const auto zero_bits=vandq_u32(veorq_u32(a,b),All(0x80000000u));
            bits=vandq_u32(vbslq_u32(zero,zero_bits,bits),active);
            vst1q_u32(out.bits,bits);out.simd_mask=static_cast<std::uint8_t>(mask);
            return out;
        }
#else
        if (vminvq_u32(ieee)==~0u) {
            const auto af=vreinterpretq_f32_u32(vandq_u32(a,ieee));
            const auto bf=vreinterpretq_f32_u32(vandq_u32(b,ieee));
            auto bits=vreinterpretq_u32_f32(vmulq_f32(af,bf));
            const auto deficit=Deficit(a,b,full_lo,full_hi,ieee);
            bits=vsubq_u32(bits,vandq_u32(deficit,All(1)));
            vst1q_u32(out.bits,bits);out.simd_mask=15;
            return out;
        }
#endif
#endif
#if defined(NW_NOJIT_VU_SIMD_E255) && NW_NOJIT_VU_SIMD_E255
        const auto high=vandq_u32(active,vandq_u32(vandq_u32(vcgtq_u32(ea,All(0)),vcgtq_u32(eb,All(0))),vcgeq_s32(e,vdupq_n_s32(253))));
        const auto wide=vorrq_u32(safe,high);
        const auto da=EeDouble(vandq_u32(a,wide)),db=EeDouble(vandq_u32(b,wide));
        const Pair product={vmulq_f64(da.low,db.low),vmulq_f64(da.high,db.high)};
        auto bits=Narrow(SafeNarrowValues(product,safe));
        uint32x4_t over=vdupq_n_u32(0);
        if(vmaxvq_u32(high)){
            const auto top=TopBinades(product,high,over);
            bits=vbslq_u32(high,top,bits);
        }
        const auto bigLo=vcagtq_f64(product.low,vdupq_n_f64(0x1.fffffep+128)),bigHi=vcagtq_f64(product.high,vdupq_n_f64(0x1.fffffep+128));
        const auto big=vcombine_u32(vmovn_u64(bigLo),vmovn_u64(bigHi));
        const auto deficit=vbicq_u32(Deficit(a,b,full_lo,full_hi,wide),vandq_u32(high,big));
        bits=vsubq_u32(bits,vandq_u32(deficit,All(1)));
        bits=vbslq_u32(zero,vandq_u32(veorq_u32(a,b),All(0x80000000u)),bits);
        const auto done=vorrq_u32(wide,zero);
        vst1q_u32(out.bits,vandq_u32(bits,active));out.simd_mask=static_cast<std::uint8_t>(LaneMask(done)&mask);
        out.overflow=static_cast<std::uint8_t>(LaneMask(over)&mask);
#if defined(NW_NOJIT_VU_SIMD_E255_VERIFY) && NW_NOJIT_VU_SIMD_E255_VERIFY
        VerifyLanes(out,LaneMask(vorrq_u32(high,zero))&mask,[&](unsigned l){return EeFpuModel::Interpreter::Mul(fs[l],ft[l]);});
#endif
#else
        const auto da=EeDouble(vandq_u32(a,safe)),db=EeDouble(vandq_u32(b,safe));
        const Pair product={vmulq_f64(da.low,db.low),vmulq_f64(da.high,db.high)};
        auto bits=Narrow(product);
        const auto deficit=Deficit(a,b,full_lo,full_hi,safe);
        bits=vsubq_u32(bits,vandq_u32(deficit,All(1)));
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
        vst1q_u32(out.bits,vandq_u32(bits,active));out.simd_mask=static_cast<std::uint8_t>(LaneMask(safe)&mask);
#else
        vst1q_u32(out.bits,bits);out.simd_mask=static_cast<std::uint8_t>(LaneMask(safe));
#endif
#endif
    }
#endif
#if defined(NW_NOJIT_FPU_COLD_FRAMES) && NW_NOJIT_FPU_COLD_FRAMES
    for(unsigned lane=0;lane<4;lane++) if((mask&(1u<<lane))&&!(out.simd_mask&(1u<<lane))) Put(out,lane,EeFpuModel::Interpreter::Mul(fs[lane],ft[lane]));
#else
    for(unsigned lane=0;lane<4;lane++) if((mask&(1u<<lane))&&!(out.simd_mask&(1u<<lane))) Put(out,lane,EeFpuModel::Mul(fs[lane],ft[lane]));
#endif
    return out;
}
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
#if defined(NW_NOJIT_VU_SIMD_FORCEINLINE) && NW_NOJIT_VU_SIMD_FORCEINLINE
__attribute__((always_inline))
#endif
Result4 Mul4(const u32 fs[4],const u32 ft[4],unsigned mask) {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const bool environment=VectorMaskEnvironment(mask);
#else
    const bool environment=false;
#endif
    return Mul4Checked(fs,ft,mask,environment);
}
#endif
#if defined(NW_NOJIT_VU_SIMD_FORCEINLINE) && NW_NOJIT_VU_SIMD_FORCEINLINE
__attribute__((always_inline))
#endif
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
static inline Result4 AddSub4Checked(const u32 fs[4],const u32 ft[4],bool subtract,unsigned mask,bool vector_environment) {
#else
Result4 AddSub4(const u32 fs[4],const u32 ft[4],bool subtract,unsigned mask) {
#endif
    Result4 out;mask&=15;
#if defined(__aarch64__) && defined(__ARM_NEON)
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
    if(__builtin_popcount(mask)>=3 && vector_environment) {
#else
    if(__builtin_popcount(mask)>=3 && VectorEnvironment()) {
#endif
#else
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
    if(mask==15 && vector_environment) {
#else
    if(mask==15 && VectorEnvironment()) {
#endif
#endif
        auto a=vld1q_u32(fs),b=vld1q_u32(ft);GuardAdd(a,b,subtract);
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
        const auto active=MaskVector(mask);
        a=vandq_u32(a,active);b=vandq_u32(b,active);
#endif
#if defined(NW_NOJIT_VU_SIMD_EXACT32) && NW_NOJIT_VU_SIMD_EXACT32
        const auto ea=vandq_u32(vshrq_n_u32(a,23),All(255)),eb=vandq_u32(vshrq_n_u32(b,23),All(255));
        const auto azero=vceqq_u32(ea,All(0)),bzero=vceqq_u32(eb,All(0));
        const auto asafe=vorrq_u32(azero,vandq_u32(vcgeq_u32(ea,All(25)),vcleq_u32(ea,All(250))));
        const auto bsafe=vorrq_u32(bzero,vandq_u32(vcgeq_u32(eb,All(25)),vcleq_u32(eb,All(250))));
        const auto safe32=vandq_u32(asafe,bsafe);
        if (vminvq_u32(safe32)==~0u) {
            const auto aa=vbslq_u32(azero,vandq_u32(a,All(0x80000000)),a);
            const auto bb=vbslq_u32(bzero,vandq_u32(b,All(0x80000000)),b);
            const auto af=vreinterpretq_f32_u32(vandq_u32(aa,safe32));
            const auto bf=vreinterpretq_f32_u32(vandq_u32(bb,safe32));
            const auto bits=vreinterpretq_u32_f32(vaddq_f32(af,bf));
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
            vst1q_u32(out.bits,vandq_u32(bits,active));out.simd_mask=static_cast<std::uint8_t>(mask);
#else
            vst1q_u32(out.bits,bits);out.simd_mask=15;
#endif
            return out;
        }
#endif
        const auto da=EeDouble(a),db=EeDouble(b);
        const Pair sum={vaddq_f64(da.low,db.low),vaddq_f64(da.high,db.high)};
        const auto safe=NormalRange(sum);
#if defined(NW_NOJIT_VU_SIMD_E255) && NW_NOJIT_VU_SIMD_E255
        auto bits=Narrow(SafeNarrowValues(sum,safe));
        const auto high=vandq_u32(active,vcgeq_u32(DoubleExponent(sum),All(1149)));
        uint32x4_t over=vdupq_n_u32(0);
        if(vmaxvq_u32(high))bits=vbslq_u32(high,TopBinades(sum,high,over),bits);
        vst1q_u32(out.bits,vandq_u32(bits,active));out.simd_mask=static_cast<std::uint8_t>(LaneMask(vorrq_u32(safe,high))&mask);
        out.overflow=static_cast<std::uint8_t>(LaneMask(over)&mask);
#if defined(NW_NOJIT_VU_SIMD_E255_VERIFY) && NW_NOJIT_VU_SIMD_E255_VERIFY
        VerifyLanes(out,LaneMask(high)&mask,[&](unsigned l){return EeFpuModel::Interpreter::AddSub(fs[l],ft[l],subtract);});
#endif
#else
        const auto bits=Narrow(SafeNarrowValues(sum,safe));
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
        vst1q_u32(out.bits,vandq_u32(bits,active));out.simd_mask=static_cast<std::uint8_t>(LaneMask(safe)&mask);
#else
        vst1q_u32(out.bits,bits);out.simd_mask=static_cast<std::uint8_t>(LaneMask(safe));
#endif
#endif
    }
#endif
    for(unsigned lane=0;lane<4;lane++) if((mask&(1u<<lane))&&!(out.simd_mask&(1u<<lane))) Put(out,lane,EeFpuModel::AddSub(fs[lane],ft[lane],subtract));
    return out;
}
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
#if defined(NW_NOJIT_VU_SIMD_FORCEINLINE) && NW_NOJIT_VU_SIMD_FORCEINLINE
__attribute__((always_inline))
#endif
Result4 AddSub4(const u32 fs[4],const u32 ft[4],bool subtract,unsigned mask) {
#if defined(__aarch64__) && defined(__ARM_NEON)
    const bool environment=VectorMaskEnvironment(mask);
#else
    const bool environment=false;
#endif
    return AddSub4Checked(fs,ft,subtract,mask,environment);
}
#endif
#if defined(NW_NOJIT_VU_SIMD_FORCEINLINE) && NW_NOJIT_VU_SIMD_FORCEINLINE
__attribute__((always_inline))
#endif
Accumulate4 MulAccumulate4(const u32 acc[4],const u32 fs[4],const u32 ft[4],bool subtract,unsigned mask) {
    Accumulate4 out;mask&=15;
    bool vector=false;
#if defined(__aarch64__) && defined(__ARM_NEON)
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
    vector=__builtin_popcount(mask)>=3 && VectorEnvironment();
#else
    vector=mask==15 && VectorEnvironment();
#endif
#endif
    if(!vector) {
        for(unsigned lane=0;lane<4;lane++) if(mask&(1u<<lane)) {
            const auto value=EeFpuModel::MulAccumulate(acc[lane],fs[lane],ft[lane],subtract);
            Put(out.product,lane,value.product);Put(out.result,lane,value.result);
            out.result.sticky[lane]=ProductSticky(out.product,lane);
        }
        return out;
    }
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT 
    out.product=Mul4Checked(fs,ft,mask,true);
#else
    out.product=Mul4(fs,ft,mask);
#endif
    const unsigned add_mask=mask & ~out.product.overflow;
#if defined(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT) && NW_NOJIT_VU_SIMD_ENV_SNAPSHOT
    out.result=AddSub4Checked(acc,out.product.bits,subtract,add_mask,true);
#else
    out.result=AddSub4(acc,out.product.bits,subtract,add_mask);
#endif
    for(unsigned lane=0;lane<4;lane++) if(mask&(1u<<lane)) {
        if(out.product.overflow&(1u<<lane)) {
            out.result.bits[lane]=out.product.bits[lane]^(subtract?0x80000000u:0u);
            out.result.overflow|=static_cast<std::uint8_t>(1u<<lane);
        }
        out.result.sticky[lane]=ProductSticky(out.product,lane);
    }
    return out;
}
}
