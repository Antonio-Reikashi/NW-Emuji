// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWStaticVuNormalFullMask.h"
#ifndef NW_NOJIT_VU_NORMAL_FULLMASK
#define NW_NOJIT_VU_NORMAL_FULLMASK 0
#endif

#if defined(__aarch64__) && defined(__ARM_NEON)
namespace NWStaticVuNormalFullMask
{
#if NW_NOJIT_VU_NORMAL_FULLMASK
#ifdef __FAST_MATH__
#error Full-mask normal prototype requires strict floating-point compilation.
#endif
#pragma STDC FENV_ACCESS ON
#pragma clang fp contract(off)
namespace
{
bool Permitted(const Policy& p)
{
#if defined(NW_NOJIT_VU_NORMAL_PREVALIDATED) && NW_NOJIT_VU_NORMAL_PREVALIDATED
    return p.prevalidated;
#endif
    using NWStaticVuNormalProfile::Mode;
    if (p.mode != Mode::NormalJITHybrid || p.vuIndex != 1 || p.clampMode != 1 ||
        p.exactRequiredByGameDB || p.overflowGamefix || p.addSubGamefix)
        return false;
    std::uint64_t fpcr;
    asm volatile("mrs %0, fpcr" : "=r"(fpcr));
    constexpr std::uint64_t traps = (0x1full << 8) | (1ull << 15);
    return (fpcr & traps) == 0 && fpcr == p.expectedFPCR;
}
uint32x4_t Exponent(uint32x4_t words)
{
    return vandq_u32(vshrq_n_u32(words, 23), vdupq_n_u32(255));
}
uint32x4_t Zero(uint32x4_t words)
{
    return vceqq_u32(vandq_u32(words, vdupq_n_u32(0x7fffffffu)), vdupq_n_u32(0));
}
uint32x4_t AddDomain(uint32x4_t words)
{
    return vorrq_u32(Zero(words), vcleq_u32(vsubq_u32(Exponent(words), vdupq_n_u32(24)), vdupq_n_u32(228)));
}
uint32x4_t FiniteNormalOrZero(uint32x4_t words)
{
    return vorrq_u32(Zero(words), vcleq_u32(vsubq_u32(Exponent(words), vdupq_n_u32(1)), vdupq_n_u32(253)));
}
template<bool Accumulating>
uint32x4_t MultiplyDomain(uint32x4_t fs, uint32x4_t ft)
{
    constexpr unsigned minimum = Accumulating ? 151 : 128;
    constexpr unsigned maximum = Accumulating ? 377 : 379;
    const uint32x4_t sum = vaddq_u32(Exponent(fs), Exponent(ft));
    const uint32x4_t bounded = vcleq_u32(vsubq_u32(sum, vdupq_n_u32(minimum)), vdupq_n_u32(maximum - minimum));
    return vandq_u32(vandq_u32(FiniteNormalOrZero(fs), FiniteNormalOrZero(ft)),
        vorrq_u32(vorrq_u32(Zero(fs), Zero(ft)), bounded));
}
bool All(uint32x4_t lanes)
{
    return vminvq_u32(lanes) == 0xffffffffu;
}
void PackFull(float32x4_t value, Result& output)
{
    const uint32x4_t bits = vreinterpretq_u32_f32(value);
    const uint32x4_t sign = vcltq_s32(vreinterpretq_s32_u32(bits), vdupq_n_s32(0));
    const uint32x4_t zero = Zero(bits);
    const uint32x4_t signWeights = {128, 64, 32, 16};
    const uint32x4_t zeroWeights = {8, 4, 2, 1};
    const unsigned mac = vaddvq_u32(vorrq_u32(vandq_u32(sign, signWeights), vandq_u32(zero, zeroWeights)));
    vst1q_u32(output.bits, bits);
    output.macFlagSZ = static_cast<std::uint16_t>(mac);
    output.statusCauseSZ = ((mac & 15u) ? 1u : 0u) | ((mac & 240u) ? 2u : 0u);
    output.stickyOR = std::uint16_t(output.statusCauseSZ) << 6;
}
template<unsigned Operation>
bool BinaryFull(const Policy& policy, uint32x4_t fs, uint32x4_t ft, Result& output)
{
    if (!Permitted(policy)) return false;
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
    const uint32x4_t domain = vandq_u32(FiniteNormalOrZero(fs), FiniteNormalOrZero(ft));
#else
    const uint32x4_t domain = Operation == 2 ? MultiplyDomain<false>(fs, ft) : vandq_u32(AddDomain(fs), AddDomain(ft));
#endif
    if (!All(domain)) return false;
    const float32x4_t a = vreinterpretq_f32_u32(fs), b = vreinterpretq_f32_u32(ft);
    float32x4_t value;
    if constexpr (Operation == 0) value = vaddq_f32(a, b);
    else if constexpr (Operation == 1) value = vsubq_f32(a, b);
    else value = vmulq_f32(a, b);
    PackFull(value, output);
    return true;
}
template<bool Subtract>
bool AccumulateFinalFull(const Policy& policy, uint32x4_t acc, uint32x4_t fs, uint32x4_t ft, Result& output)
{
    if (!Permitted(policy)) return false;
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
    if (!All(vandq_u32(FiniteNormalOrZero(acc), vandq_u32(FiniteNormalOrZero(fs), FiniteNormalOrZero(ft))))) return false;
#else
    if (!All(vandq_u32(AddDomain(acc), MultiplyDomain<true>(fs, ft)))) return false;
#endif
    float32x4_t product = vmulq_f32(vreinterpretq_f32_u32(fs), vreinterpretq_f32_u32(ft));
    asm volatile("" : "+w"(product));
    const float32x4_t value = Subtract ? vsubq_f32(vreinterpretq_f32_u32(acc), product) :
        vaddq_f32(vreinterpretq_f32_u32(acc), product);
    PackFull(value, output);
    return true;
}
}
bool EnabledInThisBuild() { return true; }
bool TryAddFull(const Policy& p, uint32x4_t a, uint32x4_t b, Result& r) { return BinaryFull<0>(p, a, b, r); }
bool TrySubtractFull(const Policy& p, uint32x4_t a, uint32x4_t b, Result& r) { return BinaryFull<1>(p, a, b, r); }
bool TryMultiplyFull(const Policy& p, uint32x4_t a, uint32x4_t b, Result& r) { return BinaryFull<2>(p, a, b, r); }
bool TryMaddFinalFull(const Policy& p, uint32x4_t c, uint32x4_t a, uint32x4_t b, Result& r) { return AccumulateFinalFull<false>(p, c, a, b, r); }
bool TryMsubFinalFull(const Policy& p, uint32x4_t c, uint32x4_t a, uint32x4_t b, Result& r) { return AccumulateFinalFull<true>(p, c, a, b, r); }
#else
bool EnabledInThisBuild() { return false; }
bool TryAddFull(const Policy&, uint32x4_t, uint32x4_t, Result&) { return false; }
bool TrySubtractFull(const Policy&, uint32x4_t, uint32x4_t, Result&) { return false; }
bool TryMultiplyFull(const Policy&, uint32x4_t, uint32x4_t, Result&) { return false; }
bool TryMaddFinalFull(const Policy&, uint32x4_t, uint32x4_t, uint32x4_t, Result&) { return false; }
bool TryMsubFinalFull(const Policy&, uint32x4_t, uint32x4_t, uint32x4_t, Result&) { return false; }
#endif
}
#endif
