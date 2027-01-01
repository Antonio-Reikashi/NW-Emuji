// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace NWVU1VIBackupPlan {
template<std::size_t N>
inline std::uint32_t Omissions(const std::array<bool,N>& backup,
    const std::array<bool,N>& boundary, unsigned count)
{
    static_assert(N <= 32);
    if(count > N) return 0;
    std::uint32_t mask = 0;
    unsigned retained = 0;
    while(count) {
        const unsigned i = --count;
        if(boundary[i]) retained = 0;
        if(!backup[i]) continue;
        if(retained < 4) ++retained;
        else mask |= std::uint32_t(1) << i;
    }
    return mask;
}
}
