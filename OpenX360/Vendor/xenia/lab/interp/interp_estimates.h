#ifndef XENIA_CPU_BACKEND_INTERP_INTERP_ESTIMATES_H_
#define XENIA_CPU_BACKEND_INTERP_INTERP_ESTIMATES_H_

#include <bit>
#include <cstdint>

#include "interp_ops.h"
#include "xenia/cpu/backend/vrsqrte_table.h"

namespace xe::cpu::backend::interp {

inline uint64_t FrsqrteBits(uint64_t bits) {
  constexpr uint64_t inf = uint64_t{0x7ff} << 52;
  constexpr uint64_t quiet = uint64_t{1} << 51;
  const uint64_t magnitude = bits & ~(uint64_t{1} << 63);
  if (!magnitude) return bits | inf;
  if (magnitude > inf) return bits | quiet;
  if (bits >> 63) return inf | quiet;
  if (bits == inf) return 0;

  int power = int(bits >> 52) - 1023;
  if (power == -1023) {
    const int shift = std::countl_zero(bits) - 11;
    bits <<= shift;
    power = -1022 - shift;
  }

  constexpr uint8_t fraction[2][8] = {
      {0xf1, 0xd8, 0xc0, 0xa8, 0x98, 0x88, 0x80, 0x70},
      {0x60, 0x4c, 0x3c, 0x30, 0x20, 0x18, 0x10, 0x08},
  };
  const uint64_t top = fraction[power & 1][(bits >> 49) & 7];
  return (uint64_t(1022 - (power >> 1)) << 52) | (top << 44);
}

inline uint32_t VRsqrteBits(uint32_t bits, bool flush, const uint32_t* table) {
  constexpr uint32_t inf = 0x7f800000u;
  constexpr uint32_t quiet = 0x00400000u;
  constexpr uint32_t sign = 0x80000000u;
  if (bits - 0x00800000u < inf - 0x00800000u) [[likely]] {
    const uint32_t normalized = table[(bits >> 9) & 0x7fff];
    return normalized + ((63u - (bits >> 24)) << 23);
  }

  const uint32_t magnitude = bits & ~sign;
  if (!magnitude || (flush && magnitude < 0x00800000u)) return (bits & sign) | inf;
  if (magnitude > inf) return bits | quiet;
  if (bits & sign) return inf | quiet;
  if (bits == inf) return 0;

  const unsigned shift = std::countl_zero(bits) - 8;
  const int exponent = 1 - int(shift);
  const uint32_t index = ((exponent & 1) << 14) | (((bits << shift) >> 9) & 0x3fff);
  return table[index] + (uint32_t(63 - (exponent >> 1)) << 23);
}

INTERP_CC inline void HFrsqrte(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint64_t>(c, r->d, FrsqrteBits(Ld<uint64_t>(c, r->a)));
  NEXT();
}

}

#endif
