// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#include <type_traits>

namespace NWVUFmacPairEnqueue {
template <class VU, class Metadata>
inline bool TryDual(VU* vu, const Metadata& upper, const Metadata& lower,
                    bool known_metadata, bool tracing, unsigned fmac_pipe)
{
    if (!known_metadata || tracing) return false;
    if (upper.pipe != fmac_pipe || lower.pipe != fmac_pipe) return false;
    using Pipe = std::remove_reference_t<decltype(vu->fmac[0])>;
    static_assert(std::is_trivially_copyable_v<Pipe>);
    Pipe pending;
    std::memset(&pending, 0, sizeof pending);
    pending.regupper = upper.VFwrite;
    pending.reglower = lower.VFwrite;
    pending.xyzwupper = upper.VFwxyzw;
    pending.xyzwlower = lower.VFwxyzw;
    pending.flagreg = upper.VIwrite | lower.VIwrite;
    pending.sCycle = vu->cycle;
    pending.Cycle = 4;
    pending.macflag = vu->macflag;
    pending.statusflag = vu->statusflag;
    pending.clipflag = vu->clipflag;
    std::memcpy(&vu->fmac[vu->fmacwritepos], &pending, sizeof pending);
    ++vu->fmaccount;
    return true;
}
}
