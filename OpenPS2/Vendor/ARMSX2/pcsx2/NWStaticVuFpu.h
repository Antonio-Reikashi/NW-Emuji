// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
namespace NWStaticVuFpu {
struct Result4 {
    std::uint32_t bits[4]{};
    std::uint32_t sticky[4]{};
    std::uint8_t overflow = 0, underflow = 0, simd_mask = 0;
};
struct Accumulate4 { Result4 product; Result4 result; };
#if defined(NW_NOJIT_VU_SIMD_E255_VERIFY) && NW_NOJIT_VU_SIMD_E255_VERIFY
inline std::atomic<unsigned long long> E255Checks{0}, E255Mismatches{0};
#endif
Result4 Mul4(const std::uint32_t fs[4], const std::uint32_t ft[4], unsigned mask = 15);
Result4 AddSub4(const std::uint32_t fs[4], const std::uint32_t ft[4], bool subtract, unsigned mask = 15);
Accumulate4 MulAccumulate4(const std::uint32_t acc[4], const std::uint32_t fs[4], const std::uint32_t ft[4], bool subtract, unsigned mask = 15);
}
