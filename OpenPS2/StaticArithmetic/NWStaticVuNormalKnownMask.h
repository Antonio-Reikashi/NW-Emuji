// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWStaticVuNormalProfile.h"
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>

namespace NWStaticVuNormalKnownMask {
using Policy=NWStaticVuNormalProfile::Policy;
using Result=NWStaticVuNormalProfile::Result;
bool EnabledInThisBuild();
bool TryAddXYZ(const Policy&,uint32x4_t fs,uint32x4_t ft,Result&);
bool TrySubtractXYZ(const Policy&,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryMultiplyXYZ(const Policy&,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryAddW(const Policy&,uint32x4_t fs,uint32x4_t ft,Result&);
bool TrySubtractW(const Policy&,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryMultiplyW(const Policy&,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryMaddFinalXYZ(const Policy&,uint32x4_t acc,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryMsubFinalXYZ(const Policy&,uint32x4_t acc,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryMaddFinalW(const Policy&,uint32x4_t acc,uint32x4_t fs,uint32x4_t ft,Result&);
bool TryMsubFinalW(const Policy&,uint32x4_t acc,uint32x4_t fs,uint32x4_t ft,Result&);
}
#endif
