// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_FUSED_BRANCH
#define NW_NOJIT_VU1_FUSED_BRANCH 0
#endif
#if NW_NOJIT_VU1_FUSED_BRANCH
#if !(NW_NOJIT_VU1_LEAN2 && NW_NOJIT_VU1_LEAN3 && NW_NOJIT_VU1_LEAN4 && NW_NOJIT_VU1_LEAN5 && NW_NOJIT_VU1_LEAN_PAIR && \
      NW_NOJIT_VU1_PENDING_LIVE_INLINE && NW_NOJIT_VU1_DEFERRED_CONTROLS && NW_NOJIT_VU1_DEFERRED_HEADERS && \
      NW_NOJIT_VU1_CACHED_BRANCH && NW_NOJIT_VU1_TRUSTED_PAIR && NW_NOJIT_VU1_SKIP_NOP && NW_NOJIT_VU1_BLOCK_CHAIN) || \
    NW_NOJIT_VU1_PENDING_QP || NW_NOJIT_VU1_SCHEDULED_FLAGS2 || NW_NOJIT_VU1_STATIC_FLAGS || \
    NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_CACHED_BLOCK_DIAGNOSTICS || NW_NOJIT_VU1_FAST_LOWER
#error NW_NOJIT_VU1_FUSED_BRANCH mirrors one exact pair<> configuration (see header comment)
#endif
#include <algorithm>
#include <cstring>
namespace NWVU1FusedBranch {
namespace C = NWVU1CachedCommands;
namespace P = NWVU1CachedPipeline;
using Action = NWVU1CachedPair::Action;

template<auto Provider, unsigned R>
inline C::Handler Generic(unsigned enqueue) { return C::select<R, Provider, true, true>(enqueue); }
template<auto Provider>
inline C::Handler Generic(unsigned retired, unsigned enqueue)
{
    switch (retired) {
    case 0: return Generic<Provider, 0>(enqueue);
    case 1: return Generic<Provider, 1>(enqueue);
    case 2: return Generic<Provider, 2>(enqueue);
    case 3: return Generic<Provider, 3>(enqueue);
    case 4: return Generic<Provider, 4>(enqueue);
    default: return nullptr;
    }
}

template<unsigned Enqueue>
[[gnu::always_inline]] inline void Finish(C::Context& c, VURegs& v, const C::Record* r)
{
    if constexpr (Enqueue & 1) {
        const unsigned s = r->fmacSlot;
        auto& slot = v.fmac[s];
        slot.macflag = v.macflag; slot.statusflag = v.statusflag; slot.clipflag = v.clipflag;
        c.lastWriter[s] = r; c.lastBase[s] = c.base;
    }
    if constexpr (Enqueue & 2) {
        auto& slot = v.ialu[(r->enqueueFlags >> 2) & 3];
        static_assert(sizeof(slot.reg) == sizeof(r->ialuReg));
        std::memcpy(&slot.reg, &r->ialuReg, sizeof(slot.reg));
        slot.sCycle = v.cycle; slot.Cycle = u32(r->ialuCycle);
    }
    c.last = r;
    if (v.branch > 0) {
        if (v.branch-- == 1) { v.VI[REG_TPC].UL = v.branchpc; c.takenPC = v.branchpc; c.taken = true; }
    }
}

template<unsigned Enqueue>
[[gnu::noinline]] static void LowerLeaf(C::Context& c, const C::Record* r)
{
    auto& v = *c.vu; const auto& a = *static_cast<const Action*>(r->action);
    v.code = a.lower;
    a.lowerLeaf();
    Finish<Enqueue>(c, v, r);
    const auto* next = r + 1;
    [[clang::musttail]] return next->handler(c, next);
}
template<unsigned Enqueue>
[[gnu::noinline]] static void LowerNop(C::Context& c, const C::Record* r)
{
    auto& v = *c.vu;
#if NW_NOJIT_VU1_FUSED_UARCH
    v.code=r->hot.lowerCode;
#else
    const auto& a=*static_cast<const Action*>(r->action);v.code=a.lower;
#endif
    Finish<Enqueue>(c, v, r);
    const auto* next = r + 1;
    [[clang::musttail]] return next->handler(c, next);
}
#if NW_FUSED_BRANCH_WITH_FUSED_LOWER
template<NWVU1FusedLower::Kind K, unsigned Enqueue, bool Backup>
[[gnu::noinline]] static void LowerFused(C::Context& c, const C::Record* r)
{
    auto& v = *c.vu;
#if NW_NOJIT_VU1_FUSED_UARCH
    v.code=r->hot.lowerCode;
    NWVU1FusedLower::Run<K,Backup>(v,r->hot.lowerCode);
#else
    const auto& a=*static_cast<const Action*>(r->action);v.code=a.lower;
    NWVU1FusedLower::Run<K, Backup>(v, a.lower);
#endif
    Finish<Enqueue>(c, v, r);
    const auto* next = r + 1;
    [[clang::musttail]] return next->handler(c, next);
}
#endif

[[gnu::noinline]] static void NopUpper(C::Context& c, const C::Record* r)
{
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.lower(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->lowerTail(c, r);
#endif
}
[[gnu::noinline]] static void LeafUpper(C::Context& c, const C::Record* r)
{
    auto& v = *c.vu; const auto& a = *static_cast<const Action*>(r->action);
    v.code = a.upper;
    a.upperLeaf();
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.lower(c,r);
#else
    [[clang::musttail]] return a.lowerTail(c, r);
#endif
}

template<auto Provider, unsigned Retired, bool Branch>
[[gnu::noinline]] static void SetupPending(C::Context& c, const C::Record* r)
{
    auto& v = *c.vu;
    const u64 stepCycle = c.base + r->issueOffset;
    const bool matureQ = (c.pending & 1u) && (stepCycle - v.fdiv.sCycle) >= v.fdiv.Cycle;
    const bool matureP = (c.pending & 2u) && (stepCycle - v.efu.sCycle) >= v.efu.Cycle;
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter, c.pending, false);
#endif
    v.cycle = stepCycle;
    if constexpr (Branch) v.VI[REG_TPC].UL = r->bytePC + 8;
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
template<auto Provider, unsigned Retired, bool Branch>
[[gnu::noinline]] static void Setup(C::Context& c, const C::Record* r)
{
    static_assert(std::endian::native == std::endian::little);
    static_assert(offsetof(C::Context, pending) == offsetof(C::Context, unbounded) + 1);
    u16 mode; std::memcpy(&mode, &c.unbounded, sizeof mode);
    if (mode != 1) {
        if (mode & 0xffu) { [[clang::musttail]] return SetupPending<Provider, Retired, Branch>(c, r); }
        const auto fallback = Generic<Provider, Retired>(r->enqueueFlags & 3);
        [[clang::musttail]] return fallback(c, r);
    }
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter, 0, false);
#endif
    auto& v = *c.vu;
    v.cycle = c.base + r->issueOffset;
    if constexpr (Branch) v.VI[REG_TPC].UL = r->bytePC + 8;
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
template<auto Provider, bool Branch>
inline C::Handler SelectSetup(unsigned retired)
{
    switch (retired) {
    case 0: return Setup<Provider, 0, Branch>;
    case 1: return Setup<Provider, 1, Branch>;
    case 2: return Setup<Provider, 2, Branch>;
    case 3: return Setup<Provider, 3, Branch>;
    case 4: return Setup<Provider, 4, Branch>;
    default: return nullptr;
    }
}
inline C::Handler SelectLowerLeaf(unsigned e)
{
    switch (e) { case 0: return LowerLeaf<0>; case 1: return LowerLeaf<1>; case 2: return LowerLeaf<2>; case 3: return LowerLeaf<3>; default: return nullptr; }
}
inline C::Handler SelectLowerNop(unsigned e)
{
    switch (e) { case 0: return LowerNop<0>; case 1: return LowerNop<1>; case 2: return LowerNop<2>; case 3: return LowerNop<3>; default: return nullptr; }
}
#if NW_FUSED_BRANCH_WITH_FUSED_LOWER
template<NWVU1FusedLower::Kind K, bool B>
inline C::Handler SelectLowerFusedE(unsigned e)
{
    switch (e) { case 0: return LowerFused<K, 0, B>; case 1: return LowerFused<K, 1, B>; case 2: return LowerFused<K, 2, B>; case 3: return LowerFused<K, 3, B>; default: return nullptr; }
}
#endif

inline bool Admissible(const C::Record& r, const Action& a, bool branch)
{
    if (r.enqueueFlags & 0xB0u) return false;
    if (r.mathIndex & NW_VU1_STALL_BIT) return false;
    if (bool(r.enqueueFlags & 0x40u) != branch) return false;
    if (!branch && !(r.mathIndex & NW_VU1_DELAY_BIT)) return false;
    if (!a.simple || a.immediate || !a.lowerLeaf) return false;
    if (!a.hasArithmetic && !a.upperNop && !a.upperLeaf) return false;
    if (branch && a.lowerNop) return false;
    return true;
}
}
#endif
