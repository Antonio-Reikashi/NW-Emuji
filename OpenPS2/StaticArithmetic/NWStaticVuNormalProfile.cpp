// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWStaticVuNormalProfile.h"

#ifndef NW_NOJIT_VU_NORMAL_PROFILE
#define NW_NOJIT_VU_NORMAL_PROFILE 0
#endif

#if NW_NOJIT_VU_NORMAL_PROFILE && defined(__aarch64__) && defined(__ARM_NEON)
#ifdef __FAST_MATH__
#error The normal-JIT subset requires strict FP compilation, not fast-math.
#endif
#include <arm_neon.h>
#pragma STDC FENV_ACCESS ON
#pragma clang fp contract(off)

namespace NWStaticVuNormalProfile
{
namespace
{
bool Permitted(const Policy& p)
{
#if defined(NW_NOJIT_VU_NORMAL_PREVALIDATED) && NW_NOJIT_VU_NORMAL_PREVALIDATED
    return p.prevalidated;
#endif
    if (p.mode != Mode::NormalJITHybrid || p.vuIndex != 1 || p.clampMode != 1 ||
        p.exactRequiredByGameDB || p.overflowGamefix || p.addSubGamefix)
        return false;
    std::uint64_t fpcr;
    asm volatile("mrs %0, fpcr" : "=r"(fpcr));
    constexpr std::uint64_t traps = (0x1full << 8) | (1ull << 15);
    return (fpcr & traps) == 0 && fpcr == p.expectedFPCR;
}

unsigned Exponent(std::uint32_t value) { return (value >> 23) & 255u; }
bool IsZero(std::uint32_t value) { return (value & 0x7fffffffu) == 0; }
bool FiniteNormalOrZero(std::uint32_t value)
{
    return IsZero(value) || (Exponent(value) > 0 && Exponent(value) < 255);
}
bool AddendDomain(std::uint32_t value)
{
    return IsZero(value) || (Exponent(value) >= 24 && Exponent(value) <= 252);
}
bool MultiplyDomain(std::uint32_t a, std::uint32_t b, bool forAccumulate)
{
    if (!FiniteNormalOrZero(a) || !FiniteNormalOrZero(b))
        return false;
    if (IsZero(a) || IsZero(b))
        return true;
    const unsigned sum = Exponent(a) + Exponent(b);
    return forAccumulate ? (sum >= 151 && sum <= 377) : (sum >= 128 && sum <= 379);
}

Result Pack(float32x4_t value, std::uint8_t mask)
{
    Result result;
    std::uint32_t words[4];
    vst1q_u32(words, vreinterpretq_u32_f32(value));
    for (unsigned lane = 0; lane != 4; ++lane)
    {
        if (!(mask & (1u << lane))) continue;
        const std::uint32_t word = words[lane];
        const unsigned shift = 3 - lane;
        result.bits[lane] = word;
        if (word & 0x80000000u) result.macFlagSZ |= 0x10u << shift;
        if (IsZero(word)) result.macFlagSZ |= 1u << shift;
    }
    result.statusCauseSZ = ((result.macFlagSZ & 0x000f) ? 1u : 0u) |
        ((result.macFlagSZ & 0x00f0) ? 2u : 0u);
    result.stickyOR = std::uint16_t(result.statusCauseSZ) << 6;
    return result;
}
}

bool EnabledInThisBuild() { return true; }

bool TryBinary(const Policy& policy, Binary op, const std::uint32_t fs[4],
    const std::uint32_t ft[4], std::uint8_t mask, Result& output)
{
    if (mask > 15 || !Permitted(policy) ||
        (op != Binary::Add && op != Binary::Subtract && op != Binary::Multiply))
        return false;
    std::uint32_t a[4]{}, b[4]{};
    for (unsigned lane = 0; lane != 4; ++lane)
    {
        if (!(mask & (1u << lane))) continue;
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
        const bool supported = FiniteNormalOrZero(fs[lane]) && FiniteNormalOrZero(ft[lane]);
#else
        const bool supported = op == Binary::Multiply ? MultiplyDomain(fs[lane], ft[lane], false) :
            (AddendDomain(fs[lane]) && AddendDomain(ft[lane]));
#endif
        if (!supported) return false;
        a[lane] = fs[lane]; b[lane] = ft[lane];
    }
    const float32x4_t va = vreinterpretq_f32_u32(vld1q_u32(a));
    const float32x4_t vb = vreinterpretq_f32_u32(vld1q_u32(b));
    float32x4_t value;
    if (op == Binary::Add) value = vaddq_f32(va, vb);
    else if (op == Binary::Subtract) value = vsubq_f32(va, vb);
    else value = vmulq_f32(va, vb);
    output = Pack(value, mask);
    return true;
}

bool TryAccumulate(const Policy& policy, const std::uint32_t acc[4],
    const std::uint32_t fs[4], const std::uint32_t ft[4], bool subtract,
    std::uint8_t mask, Accumulate& output)
{
    if (mask > 15 || !Permitted(policy)) return false;
    std::uint32_t c[4]{}, a[4]{}, b[4]{};
    for (unsigned lane = 0; lane != 4; ++lane)
    {
        if (!(mask & (1u << lane))) continue;
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
        if (!FiniteNormalOrZero(acc[lane]) || !FiniteNormalOrZero(fs[lane]) || !FiniteNormalOrZero(ft[lane]))
            return false;
#else
        if (!AddendDomain(acc[lane]) || !MultiplyDomain(fs[lane], ft[lane], true))
            return false;
#endif
        c[lane] = acc[lane]; a[lane] = fs[lane]; b[lane] = ft[lane];
    }
    const float32x4_t vc = vreinterpretq_f32_u32(vld1q_u32(c));
    const float32x4_t va = vreinterpretq_f32_u32(vld1q_u32(a));
    const float32x4_t vb = vreinterpretq_f32_u32(vld1q_u32(b));
    float32x4_t product = vmulq_f32(va, vb);
    asm volatile("" : "+w"(product));
    const float32x4_t value = subtract ? vsubq_f32(vc, product) : vaddq_f32(vc, product);
    Accumulate result;
    result.product = Pack(product, mask);
    result.result = Pack(value, mask);
    output = result;
    return true;
}
}
#else
namespace NWStaticVuNormalProfile
{
bool EnabledInThisBuild() { return false; }
bool TryBinary(const Policy&, Binary, const std::uint32_t[4], const std::uint32_t[4], std::uint8_t, Result&) { return false; }
bool TryAccumulate(const Policy&, const std::uint32_t[4], const std::uint32_t[4], const std::uint32_t[4], bool, std::uint8_t, Accumulate&) { return false; }
}
#endif
