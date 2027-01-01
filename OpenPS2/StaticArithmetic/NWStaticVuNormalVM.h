// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWStaticVuNormalProfile.h"
#include "NWStaticVuNormalAvailability.h"

namespace NWStaticVuNormalProfile
{
class ExecuteScope final
{
public:
    ExecuteScope();
    ~ExecuteScope();
    ExecuteScope(const ExecuteScope&) = delete;
    ExecuteScope& operator=(const ExecuteScope&) = delete;
private:
    Policy previousPolicy;
    bool previousActive;
    bool previousEligible;
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
    bool ownsContext;
#endif
};
}
