// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_FUSED_FDIV
#define NW_NOJIT_VU1_FUSED_FDIV 0
#endif
#if NW_NOJIT_VU1_FUSED_FDIV
#if !(defined(NW_NOJIT_VU1_FUSED_BRANCH) && NW_NOJIT_VU1_FUSED_BRANCH)
#error NW_NOJIT_VU1_FUSED_FDIV reuses the NW_NOJIT_VU1_FUSED_BRANCH upper stages
#endif
#if !(NW_NOJIT_VU1_CACHED_FDIV_EFU && NW_NOJIT_VU1_PLANNED_STALL && NW_NOJIT_VU1_PENDING_LIVE_EXIT && \
      NW_NOJIT_VU1_PENDING_LIVE_INLINE && NW_NOJIT_VU1_LEAN_PAIR && NW_NOJIT_VU1_LEAN5) || NW_NOJIT_VU1_PENDING_QP
#error NW_NOJIT_VU1_FUSED_FDIV mirrors one exact pair<> configuration (see header comment)
#endif
namespace NWVU1FusedFdiv {
namespace C = NWVU1CachedCommands;
namespace P = NWVU1CachedPipeline;
using Action = NWVU1CachedPair::Action;

template<unsigned Enqueue, bool Efu, bool Issue>
[[gnu::noinline]] static void Lower(C::Context& c, const C::Record* r)
{
    static_assert(!(Enqueue & 2), "FDIV/EFU records never enqueue IALU (Compile refuses them)");
    auto& v = *c.vu; const auto& a = *static_cast<const Action*>(r->action);
    v.code = a.lower;
    a.lowerLeaf();
    if constexpr (Enqueue & 1) {
        const unsigned s = r->fmacSlot;
        auto& slot = v.fmac[s];
        slot.macflag = v.macflag; slot.statusflag = v.statusflag; slot.clipflag = v.clipflag;
        c.lastWriter[s] = r; c.lastBase[s] = c.base;
    }
    if constexpr (Issue) {
        if constexpr (!Efu) {
            v.fdiv.enable = 1; v.fdiv.sCycle = v.cycle; v.fdiv.Cycle = u32(r->ialuCycle);
            v.fdiv.reg.F = v.q.F; v.fdiv.statusflag = v.statusflag;
            c.pending |= 1u;
        } else {
            v.efu.enable = 1; v.efu.sCycle = v.cycle; v.efu.Cycle = u32(r->ialuCycle); v.efu.reg.UL = v.p.UL;
            c.pending |= 2u;
        }
    }
    c.last = r;
    const auto* next = r + 1;
    [[clang::musttail]] return next->handler(c, next);
}

template<auto Provider, unsigned Retired>
inline C::Handler Generic(unsigned enqueue) { return C::select<Retired, Provider, true, true>(enqueue); }

template<auto Provider, unsigned Retired, bool Efu, bool Planned>
[[gnu::noinline]] static void SetupPending(C::Context& c, const C::Record* r)
{
    auto& v = *c.vu;
    if constexpr (Planned) {
        if constexpr (Efu) { if (v.efu.enable) v.efu.Cycle -= 1; }
    } else {
        if (c.pending & (Efu ? 2u : 1u)) { C::finish(c, P::Reason::Budget); return; }
    }
    const u64 stepCycle = c.base + r->issueOffset;
    const bool matureQ = (c.pending & 1u) && (stepCycle - v.fdiv.sCycle) >= v.fdiv.Cycle;
    const bool matureP = (c.pending & 2u) && (stepCycle - v.efu.sCycle) >= v.efu.Cycle;
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter, c.pending, false);
#endif
    v.cycle = stepCycle;
    for (unsigned n = 0; n < Retired; ++n)
        
#if NW_NOJIT_VU1_FUSED_UARCH
        C::PublishUarch(v,r,n,(r->mathIndex >> (NW_VU1_PAIR_BITS + 2 * n)) & 3u);
#else
        P::PublishPrepared(v, (r->firstRetire + n) & 3, (r->mathIndex >> (NW_VU1_PAIR_BITS + 2 * n)) & 3u);
#endif
    if (matureQ) {
        v.fdiv.enable = 0; v.VI[REG_Q].UL = v.fdiv.reg.UL;
        v.VI[REG_STATUS_FLAG].UL = (v.VI[REG_STATUS_FLAG].UL & 0xFCF) | (v.fdiv.statusflag & 0xC30);
        c.pending &= u8(~1u);
    }
    if (matureP) { v.efu.enable = 0; v.VI[REG_P].UL = v.efu.reg.UL; c.pending &= u8(~2u); }
    if (v.VIBackupCycles) v.VIBackupCycles -= std::min(r->backupDelta, v.VIBackupCycles);
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.upper(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->upperTail(c, r);
#endif
}
template<auto Provider, unsigned Retired, bool Efu, bool Planned>
[[gnu::noinline]] static void Setup(C::Context& c, const C::Record* r)
{
    static_assert(std::endian::native == std::endian::little);
    static_assert(offsetof(C::Context, pending) == offsetof(C::Context, unbounded) + 1);
    u16 mode; std::memcpy(&mode, &c.unbounded, sizeof mode);
    if (mode != 1) {
        if (mode & 0xffu) { [[clang::musttail]] return SetupPending<Provider, Retired, Efu, Planned>(c, r); }
        const auto fallback = Generic<Provider, Retired>(r->enqueueFlags & 3);
        [[clang::musttail]] return fallback(c, r);
    }
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter, 0, false);
#endif
    auto& v = *c.vu;
    v.cycle = c.base + r->issueOffset;
    for (unsigned n = 0; n < Retired; ++n)
        
#if NW_NOJIT_VU1_FUSED_UARCH
        C::PublishUarch(v,r,n,(r->mathIndex >> (NW_VU1_PAIR_BITS + 2 * n)) & 3u);
#else
        P::PublishPrepared(v, (r->firstRetire + n) & 3, (r->mathIndex >> (NW_VU1_PAIR_BITS + 2 * n)) & 3u);
#endif
    if (v.VIBackupCycles) v.VIBackupCycles -= std::min(r->backupDelta, v.VIBackupCycles);
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.upper(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->upperTail(c, r);
#endif
}
template<auto Provider, bool Efu, bool Planned>
inline C::Handler SelectSetup(unsigned retired)
{
    switch (retired) {
    case 0: return Setup<Provider, 0, Efu, Planned>;
    case 1: return Setup<Provider, 1, Efu, Planned>;
    case 2: return Setup<Provider, 2, Efu, Planned>;
    case 3: return Setup<Provider, 3, Efu, Planned>;
    case 4: return Setup<Provider, 4, Efu, Planned>;
    default: return nullptr;
    }
}
template<bool Efu, bool Issue>
inline C::Handler SelectLower(unsigned e)
{
    switch (e) { case 0: return Lower<0, Efu, Issue>; case 1: return Lower<1, Efu, Issue>; default: return nullptr; }
}
inline C::Handler SelectLower(unsigned e, bool efu, bool issue)
{
    if (!efu) return issue ? SelectLower<false, true>(e) : SelectLower<false, false>(e);
    return issue ? SelectLower<true, true>(e) : SelectLower<true, false>(e);
}

inline bool Admissible(const C::Record& r, const Action& a)
{
    const unsigned kind = r.enqueueFlags & 0x30u;
    if (kind != 0x10u && kind != 0x20u) return false;
    if (r.enqueueFlags & 0x40u) return false;
    if (r.mathIndex & NW_VU1_DELAY_BIT) return false;
    if (r.enqueueFlags & 2u) return false;
    if (!a.simple || a.immediate || !a.lowerLeaf || a.lowerNop) return false;
    if (!a.hasArithmetic && !a.upperNop && !a.upperLeaf) return false;
    return true;
}
template<auto Provider>
inline void BindOne(const P::Plan& plan, C::Block& block, std::array<Action, P::MaxPairs>& actions, unsigned i)
{
    auto& r = block.records[i]; auto& a = actions[i];
    const unsigned retired = plan.steps[i].retireCount;
    if (retired > 4 || !Admissible(r, a)) return;
    if (r.handler != NWVU1FusedBranch::Generic<Provider>(retired, r.enqueueFlags & 3)) return;
    const bool efu = (r.enqueueFlags & 0x20u) != 0, issue = (r.enqueueFlags & 0x80u) != 0;
    const bool planned = (r.mathIndex & NW_VU1_STALL_BIT) != 0;
    const C::Handler upper = a.hasArithmetic ? NWVU1FusedBranch::SelectArithmeticUpper(a) :
        a.upperNop ? NWVU1FusedBranch::NopUpper : NWVU1FusedBranch::LeafUpper;
    const C::Handler lower = SelectLower(r.enqueueFlags & 3, efu, issue);
    const C::Handler setup = efu ? (planned ? SelectSetup<Provider, true, true>(retired) : SelectSetup<Provider, true, false>(retired)) :
        (planned ? SelectSetup<Provider, false, true>(retired) : SelectSetup<Provider, false, false>(retired));
    if (!upper || !lower || !setup) return;
    a.upperTail = upper; a.lowerTail = lower; r.handler = setup;
#if NW_NOJIT_VU1_FUSED_UARCH
    C::BindUarchRecord(r,a);
#endif
}
template<auto Provider>
inline void Bind(const P::Plan& plan, C::Block& block, std::array<Action, P::MaxPairs>& actions)
{
    if (!block.ownedHeaders || !block.ownedControls) return;
    for (unsigned i = 0; i < block.count; ++i)
        BindOne<Provider>(plan, block, actions, i);
}
}
#endif
