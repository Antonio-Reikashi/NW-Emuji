// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_FUSED_BRANCH
#define NW_NOJIT_VU1_FUSED_BRANCH 0
#endif
#if NW_NOJIT_VU1_FUSED_BRANCH
#if !(defined(NW_NOJIT_VU1_FUSED_PAIRS) && NW_NOJIT_VU1_FUSED_PAIRS)
#error NW_NOJIT_VU1_FUSED_BRANCH requires NW_NOJIT_VU1_FUSED_PAIRS
#endif
#ifndef NW_FUSED_BRANCH_WITH_FUSED_LOWER
#define NW_FUSED_BRANCH_WITH_FUSED_LOWER 1
#endif
#include "NWVU1FusedBranchStages.h"
namespace NWVU1FusedBranch {
using LK = NWVU1FusedLower::Kind;
inline C::Handler SelectLowerFused(NWVU1FusedLower::Selection s, unsigned e)
{
#define NW_FB_LOWER(K) case LK::K: return s.backup ? SelectLowerFusedE<LK::K, true>(e) : SelectLowerFusedE<LK::K, false>(e)
    switch (s.kind) {
    case LK::LQ: return SelectLowerFusedE<LK::LQ, true>(e);
    case LK::SQ: return SelectLowerFusedE<LK::SQ, true>(e);
    NW_FB_LOWER(LQI); NW_FB_LOWER(SQI); NW_FB_LOWER(IADDIU); NW_FB_LOWER(IADDI); NW_FB_LOWER(IADD);
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    NW_FB_LOWER(ISUB); NW_FB_LOWER(IAND); NW_FB_LOWER(IOR); NW_FB_LOWER(ISUBIU);
    NW_FB_LOWER(MTIR); NW_FB_LOWER(ILW); NW_FB_LOWER(ILWR);
    case LK::MFIR: return SelectLowerFusedE<LK::MFIR, true>(e);
    case LK::ISW: return SelectLowerFusedE<LK::ISW, true>(e);
    case LK::ISWR: return SelectLowerFusedE<LK::ISWR, true>(e);
#endif
    default: return nullptr;
    }
#undef NW_FB_LOWER
}
inline C::Handler SelectArithmeticUpper(const Action& a)
{
    using NWVU1CachedArithmetic::Op;
    using NWVU1CachedArithmetic::Broadcast;
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
    if (a.arithmetic.op >= Op::Max && a.arithmetic.op != Op::Clip && !a.arithmetic.fd)
        return NWVU1FusedPairs::UpperSlow;
#endif
    if (a.upper & 0x7e000000u)
        return NWVU1FusedPairs::UpperSlow;
    for (const auto& s : NWVU1FusedPairs::Shapes)
        if (s.op == a.arithmetic.op && s.mask == a.arithmetic.guestMask && s.bc == (a.arithmetic.broadcast != Broadcast::None)) {
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
            if (a.arithmetic.destinationOffset == 0xffffu && s.discard) return s.discard;
#endif
            return s.upper;
        }
    return NWVU1FusedPairs::UpperSlow;
}
template<auto Provider>
inline void BindOne(const P::Plan& plan, C::Block& block, std::array<Action, P::MaxPairs>& actions, unsigned i, bool branch)
{
    auto& r = block.records[i]; auto& a = actions[i];
    const unsigned retired = plan.steps[i].retireCount;
    if (retired > 4 || !Admissible(r, a, branch)) return;
    if (r.handler != Generic<Provider>(retired, r.enqueueFlags & 3)) return;
    C::Handler upper = a.hasArithmetic ? SelectArithmeticUpper(a) : a.upperNop ? NopUpper : LeafUpper;
    C::Handler lower;
    if (branch) lower = SelectLowerLeaf(r.enqueueFlags & 3);
    else if (a.lowerNop) lower = SelectLowerNop(r.enqueueFlags & 3);
    else {
        const auto sel = NWVU1FusedLower::Select(a.lowerLeaf, a.lower);
        lower = sel.kind != LK::None ? SelectLowerFused(sel, r.enqueueFlags & 3) : SelectLowerLeaf(r.enqueueFlags & 3);
#if (defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED) || (defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS)
        if (!lower) lower = SelectLowerLeaf(r.enqueueFlags & 3);
#endif
    }
    const C::Handler setup = branch ? SelectSetup<Provider, true>(retired) : SelectSetup<Provider, false>(retired);
    if (!upper || !lower || !setup) return;
    a.upperTail = upper; a.lowerTail = lower; r.handler = setup;
#if NW_NOJIT_VU1_FUSED_UARCH
    C::BindUarchRecord(r,a);
#endif
}
template<auto Provider>
inline void Bind(const P::Plan& plan, C::Block& block, std::array<Action, P::MaxPairs>& actions)
{
    if (!block.ownedHeaders || !block.ownedControls || block.count < 2) return;
    const unsigned d = block.count - 1, b = d - 1;
    if (!(block.records[b].enqueueFlags & 0x40u) || !(block.records[d].mathIndex & NW_VU1_DELAY_BIT)) return;
    BindOne<Provider>(plan, block, actions, b, true);
    BindOne<Provider>(plan, block, actions, d, false);
}
}
#endif
