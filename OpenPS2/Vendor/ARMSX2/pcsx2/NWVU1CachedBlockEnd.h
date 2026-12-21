// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_BLOCK_END_HANDLER
#define NW_NOJIT_VU1_BLOCK_END_HANDLER 0
#endif
#if NW_NOJIT_VU1_BLOCK_END_HANDLER
#if !(NW_NOJIT_VU1_LEAN5 && NW_NOJIT_VU1_SKIP_NOP) || NW_NOJIT_VU1_STATIC_FLAGS || NW_NOJIT_VU1_SCHEDULED_FLAGS2
#error Block end handlers require LEAN5, SKIP_NOP and unscheduled flag publications
#endif

#if defined(NW_NOJIT_VU1_BLOCKEND_PENDING) && NW_NOJIT_VU1_BLOCKEND_PENDING && \
    (!(NW_NOJIT_VU1_LEAN_PAIR && NW_NOJIT_VU1_PENDING_LIVE_INLINE) || NW_NOJIT_VU1_PENDING_QP)
#error BLOCKEND_PENDING mirrors the LEAN_PAIR + PENDING_LIVE_INLINE (PENDING_QP OFF) order of pair<>
#endif
namespace NWVU1CachedBlockEnd {
namespace C = NWVU1CachedCommands;
namespace P = NWVU1CachedPipeline;
using Action = NWVU1CachedPair::Action;

static_assert(sizeof(C::Handler) == sizeof(u64));
template<unsigned Retired, unsigned Kind, bool Branch, bool Delay
#if NW_NOJIT_VU1_CACHED_EBIT
    , bool Ebit = false
#endif
>
static void Run(C::Context& c, const C::Record* r)
{
#if defined(NW_NOJIT_VU1_BLOCKEND_PENDING) && NW_NOJIT_VU1_BLOCKEND_PENDING
    if (!c.unbounded) {
        const auto fallback = std::bit_cast<C::Handler>(r->ialuCycle);
        [[clang::musttail]] return fallback(c, r);
    }
    bool matureQ = false, matureP = false;
    if (c.pending) {
        const u64 stepCycle = c.base + r->issueOffset;
        matureQ = (c.pending & 1u) && (stepCycle - c.vu->fdiv.sCycle) >= c.vu->fdiv.Cycle;
        matureP = (c.pending & 2u) && (stepCycle - c.vu->efu.sCycle) >= c.vu->efu.Cycle;
    }
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter,c.pending,false);
#endif
#else
    if (!c.unbounded || c.pending) {
        const auto fallback = std::bit_cast<C::Handler>(r->ialuCycle);
        [[clang::musttail]] return fallback(c, r);
    }
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter,0,false);
#endif
#endif
    auto& v = *c.vu;
    v.cycle = c.base + r->issueOffset;
    if constexpr (Branch) v.VI[REG_TPC].UL = r->bytePC + 8;
    for (unsigned n = 0; n < Retired; ++n)
        P::PublishPrepared(v, (r->firstRetire + n) & 3,
            Kind < 4 ? Kind : (r->mathIndex >> (NW_VU1_PAIR_BITS + 2*n)) & 3u);
#if defined(NW_NOJIT_VU1_BLOCKEND_PENDING) && NW_NOJIT_VU1_BLOCKEND_PENDING
    if (matureQ) {
        v.fdiv.enable = 0; v.VI[REG_Q].UL = v.fdiv.reg.UL;
        v.VI[REG_STATUS_FLAG].UL = (v.VI[REG_STATUS_FLAG].UL & 0xFCF) | (v.fdiv.statusflag & 0xC30);
        c.pending &= u8(~1u);
    }
    if (matureP) { v.efu.enable = 0; v.VI[REG_P].UL = v.efu.reg.UL; c.pending &= u8(~2u); }
#endif
    v.VIBackupCycles -= std::min(r->backupDelta, v.VIBackupCycles);
    const auto& a = *static_cast<const Action*>(r->action);
    v.code = a.lower;
    if constexpr (Branch) a.lowerLeaf();
    c.last = r;
    if constexpr (Branch || Delay) {
        if (v.branch > 0 && v.branch-- == 1) {
            v.VI[REG_TPC].UL = v.branchpc;
            c.takenPC = v.branchpc;
            c.taken = true;
        }
    }
    if constexpr (Branch) {
        const auto next = r + 1;
        [[clang::musttail]] return next->handler(c, next);
    } else {
#if NW_NOJIT_VU1_CACHED_EBIT
        if constexpr (Ebit) {
            [[clang::musttail]] return C::endEbit(c, r + 1);
        } else
#endif
        [[clang::musttail]] return C::end(c, r + 1);
    }
}
template<bool Branch, bool Delay
#if NW_NOJIT_VU1_CACHED_EBIT
    , bool Ebit = false
#endif
>
inline C::Handler Select(unsigned retired, unsigned kind)
{
#if NW_NOJIT_VU1_CACHED_EBIT
#define NW_VU1_END_ARGS Branch,Delay,Ebit
#else
#define NW_VU1_END_ARGS Branch,Delay
#endif
    switch (retired) {
    case 0: return Run<0,4,NW_VU1_END_ARGS>;
    case 1:
        switch (kind) {
        case 0: return Run<1,0,NW_VU1_END_ARGS>;
        case 1: return Run<1,1,NW_VU1_END_ARGS>;
        case 2: return Run<1,2,NW_VU1_END_ARGS>;
        default:return Run<1,3,NW_VU1_END_ARGS>;
        }
    case 2: return Run<2,4,NW_VU1_END_ARGS>;
    case 3: return Run<3,4,NW_VU1_END_ARGS>;
    case 4: return Run<4,4,NW_VU1_END_ARGS>;
    default:return nullptr;
    }
#undef NW_VU1_END_ARGS
}
inline bool NopUpper(const Action& a)
{
    return a.simple && a.upperNop && !a.hasArithmetic && !a.immediate &&
        !a.discardLower && !a.saveVF && !a.saveClip;
}
inline void Bind(const P::Plan& plan, C::Block& block,
    const std::array<Action,P::MaxPairs>& actions)
{
    if (!block.ownedHeaders || !block.ownedControls || !block.count) return;
    const unsigned last = block.count - 1;
    const bool delay = last && plan.pairs[last-1].lower.pipe == VUPIPE_BRANCH;
    const auto safe = [&](unsigned i, bool branch) {
        const auto& r = block.records[i];
        return NopUpper(actions[i]) && !(r.enqueueFlags & ~0x40u) &&
            bool(r.enqueueFlags & 0x40u) == branch && !(r.mathIndex & NW_VU1_STALL_BIT);
    };
    if (!safe(last, false) || !actions[last].lowerNop) return;
    if (delay && (!safe(last-1, true) || actions[last-1].lowerNop)) return;
    const auto bind = [&](unsigned i, C::Handler handler) {
        auto& r = block.records[i];
        r.ialuCycle = std::bit_cast<u64>(r.handler);
        r.handler = handler;
    };
#if NW_NOJIT_VU1_CACHED_EBIT
    if (last && (plan.pairs[last-1].upperRaw & 0x40000000u))
        bind(last, Select<false,false,true>(plan.steps[last].retireCount,
            (block.records[last].mathIndex >> NW_VU1_PAIR_BITS) & 3u));
    else
#endif
    bind(last, delay ? Select<false,true>(plan.steps[last].retireCount,
        (block.records[last].mathIndex >> NW_VU1_PAIR_BITS) & 3u) :
        Select<false,false>(plan.steps[last].retireCount,
        (block.records[last].mathIndex >> NW_VU1_PAIR_BITS) & 3u));
    if (delay) bind(last-1, Select<true,false>(plan.steps[last-1].retireCount,
        (block.records[last-1].mathIndex >> NW_VU1_PAIR_BITS) & 3u));
}
}
#endif
