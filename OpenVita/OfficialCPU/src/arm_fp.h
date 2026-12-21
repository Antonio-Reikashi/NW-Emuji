// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace official_cpu {
enum class FPArithmetic { add, sub, mul, div, sqrt, compare };
struct FPResult { uint64_t bits; uint32_t exceptions; uint32_t nzcv=0; };
FPResult arm_fp(unsigned bits,FPArithmetic operation,uint64_t a,uint64_t b,uint32_t fpscr,bool exception_on_quiet_nan=false);
}
