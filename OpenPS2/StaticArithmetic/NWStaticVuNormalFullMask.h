// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWStaticVuNormalProfile.h"
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>

namespace NWStaticVuNormalFullMask
{
using Policy = NWStaticVuNormalProfile::Policy;
using Result = NWStaticVuNormalProfile::Result;
bool EnabledInThisBuild();
bool TryAddFull(const Policy&, uint32x4_t fs, uint32x4_t ft, Result&);
bool TrySubtractFull(const Policy&, uint32x4_t fs, uint32x4_t ft, Result&);
bool TryMultiplyFull(const Policy&, uint32x4_t fs, uint32x4_t ft, Result&);
bool TryMaddFinalFull(const Policy&, uint32x4_t acc, uint32x4_t fs, uint32x4_t ft, Result&);
bool TryMsubFinalFull(const Policy&, uint32x4_t acc, uint32x4_t fs, uint32x4_t ft, Result&);
}
#endif
