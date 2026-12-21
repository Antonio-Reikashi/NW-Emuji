// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_FALLBACK_STATS
#define NW_NOJIT_VU1_FALLBACK_STATS 0
#endif
#if NW_NOJIT_VU1_FALLBACK_STATS
#include <atomic>
namespace NWVU1FallbackStats {
enum : unsigned {
    TryCalls, TryReuse, TryFullPack, FbNotAdmitted, FbMemo, FbPack, FbBuild, FbBudget0,
    PkKick, PkBranch, PkEbit, PkDelayBranch, PkFdiv, PkEfu, PkControls, PkFmacSlot, PkIaluSlot,
    LgSteps, LgKickInFlight, LgXgkick, LgWaitQ, LgWaitP, LgFdivIssue, LgEfuIssue, LgBranch, LgEbit, LgDT, LgOther,
    BdBuilt, BdMaxPairs, BdPageEnd, BdBranchDelay, BdEbit, BdKick,
    BdRejOther, BdRejUpperFlags, BdRejUnknownUpper, BdRejUnknownLower, BdRejUpperPipe, BdRejFdiv, BdRejEfu,
    BdRejBranch, BdRejXgkick, BdRejQP, BdRejLatency,
#if NW_NOJIT_VU1_KICK_STEP_DIRECT || NW_NOJIT_VU1_QUIET_ENTRY
    KickDirect, QuietEntry, QuietBusy,
#endif
    Count
};
inline constexpr const char* Names[Count] = {
    "try_calls","try_reuse","try_fullpack","fb_notadmitted","fb_memo","fb_pack","fb_build","fb_budget0",
    "pk_kick","pk_branch","pk_ebit","pk_delaybranch","pk_fdiv","pk_efu","pk_controls","pk_fmacslot","pk_ialuslot",
    "lg_steps","lg_kick_inflight","lg_xgkick","lg_waitq","lg_waitp","lg_fdiv_issue","lg_efu_issue","lg_branch","lg_ebit","lg_dt","lg_other",
    "bd_built","bd_maxpairs","bd_pageend","bd_branchdelay","bd_ebit","bd_kick",
    "bd_rej_other","bd_rej_upperflags","bd_rej_unknownupper","bd_rej_unknownlower","bd_rej_upperpipe","bd_rej_fdiv","bd_rej_efu",
    "bd_rej_branch","bd_rej_xgkick","bd_rej_qp","bd_rej_latency"
#if NW_NOJIT_VU1_KICK_STEP_DIRECT || NW_NOJIT_VU1_QUIET_ENTRY
    ,"kick_direct","quiet_entry","quiet_busy"
#endif
};
inline std::atomic<unsigned long long> counts[Count]{};
[[gnu::always_inline]] inline void Add(unsigned i)
{
    counts[i].store(counts[i].load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}
inline void PackRefusal(const VURegs& v)
{
    if (v.xgkickenable) Add(PkKick);
    if (v.branch) Add(PkBranch);
    if (v.ebit) Add(PkEbit);
    if (v.takedelaybranch) Add(PkDelayBranch);
    if (v.fdiv.enable) Add(PkFdiv);
    if (v.efu.enable) Add(PkEfu);
    if (v.fmaccount > 4 || v.ialucount > 4 || v.fmacreadpos > 3 || v.fmacwritepos > 3 || v.ialureadpos > 3 || v.ialuwritepos > 3)
        Add(PkControls);
    else {
        for (unsigned n = 0; n < v.fmaccount; ++n) {
            const auto& p = v.fmac[(v.fmacreadpos + n) & 3];
            if (p.sCycle > v.cycle || p.Cycle > 16 || p.regupper > 31 || p.reglower > 31 || ((p.xyzwupper | p.xyzwlower) & ~15u)) {
                Add(PkFmacSlot);
                break;
            }
        }
        for (unsigned n = 0; n < v.ialucount; ++n) {
            const auto& p = v.ialu[(v.ialureadpos + n) & 3];
            if (p.sCycle > v.cycle || p.Cycle > 16) { Add(PkIaluSlot); break; }
        }
    }
}
}
#define NW_VU1_FB(i) NWVU1FallbackStats::Add(NWVU1FallbackStats::i)
#else
#define NW_VU1_FB(i) ((void)0)
#endif
