// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_NOJIT_VU1_CACHED_BLOCKS
#define NW_NOJIT_VU1_CACHED_BLOCKS 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_LOI
#define NW_NOJIT_VU1_CACHED_LOI 0
#endif
#if NW_NOJIT_VU1_CACHED_BLOCKS
#ifndef NW_VU1_CACHED_PAIR_DEFINED
#define NW_VU1_CACHED_PAIR_DEFINED
#include "NWVU1CachedTail.h"
#ifndef NW_VU1_UPPER_REJECT
#if defined(NW_NOJIT_VU1_ADMIT_MBIT) && NW_NOJIT_VU1_ADMIT_MBIT
#define NW_VU1_UPPER_REJECT (0x5e000000u & ~(NW_NOJIT_VU1_CACHED_EBIT ? 0x40000000u : 0u))
#else
#define NW_VU1_UPPER_REJECT (0x7e000000u & ~(NW_NOJIT_VU1_CACHED_EBIT ? 0x40000000u : 0u))
#endif
#endif
#include "NWVU1FastLower.h"
#include <cstdint>
#if defined(NW_NOJIT_VU1_FUSED_PAIRS) && NW_NOJIT_VU1_FUSED_PAIRS
namespace NWVU1CachedCommands {struct Context;struct Record;}
#endif
namespace NWVU1CachedPair {
using Leaf = void (*)();
struct Action {
    std::uint32_t upper{}, lower{};
    Leaf upperLeaf{}, lowerLeaf{};
    NWVU1CachedArithmetic::Packet arithmetic{};
    std::uint8_t saveVF{};
    bool saveClip{}, discardLower{}, hasArithmetic{};
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP
    bool upperNop{}, lowerNop{};
#endif
#if defined(NW_NOJIT_VU1_LEAN3) && NW_NOJIT_VU1_LEAN3
    bool simple{};
#endif
#if NW_NOJIT_VU1_CACHED_LOI
    bool immediate{};
#endif
#if defined(NW_NOJIT_VU1_FAST_LOWER) && NW_NOJIT_VU1_FAST_LOWER
    std::uint8_t lowerKind{};
    NWVU1FastLower::Fields lowerFields{};
#endif
#if defined(NW_NOJIT_VU1_FUSED_PAIRS) && NW_NOJIT_VU1_FUSED_PAIRS
    using Stage=void(*)(NWVU1CachedCommands::Context&,const NWVU1CachedCommands::Record*);
    Stage upperTail{},lowerTail{};
#endif
};

inline bool Prepare(std::uint32_t lower, std::uint32_t upper,
    const _VURegsNum& up, const _VURegsNum& lo,
    Leaf upperLeaf, Leaf lowerLeaf, bool known, Action& output)
{
#if NW_NOJIT_VU1_CACHED_LOI
    const bool immediate=(upper&0x80000000u)!=0;
    if(!known||!upperLeaf||(!immediate&&!lowerLeaf)||(upper&NW_VU1_UPPER_REJECT))
        return false;
#else
    if (!known || !upperLeaf || !lowerLeaf || (upper & 0xfe000000u))
        return false;
#endif
    Action p{};
    p.upper = upper;
    p.lower = lower;
    p.upperLeaf = upperLeaf;
    p.lowerLeaf = lowerLeaf;
#if NW_NOJIT_VU1_CACHED_LOI
    p.immediate=immediate;
    if(immediate){
        p.lowerLeaf=nullptr;
        p.hasArithmetic=NWVU1CachedArithmetic::Prepare(upper,upperLeaf,p.arithmetic);
        output=p;return true;
    }
#endif
    if (up.VFwrite) {
        p.discardLower = lo.VFwrite == up.VFwrite;
        if (lo.VFread0 == up.VFwrite || lo.VFread1 == up.VFwrite)
            p.saveVF = up.VFwrite;
    }
    constexpr std::uint32_t Clip = 1u << REG_CLIP_FLAG;
    if (up.VIwrite & Clip) {
        p.discardLower = p.discardLower || (lo.VIwrite & Clip);
        p.saveClip = (lo.VIread & Clip) != 0;
    }
    p.hasArithmetic = NWVU1CachedArithmetic::Prepare(upper, upperLeaf, p.arithmetic);
    output = p;
    return true;
}

#ifndef NW_NOJIT_VU1_TRUSTED_PAIR
#define NW_NOJIT_VU1_TRUSTED_PAIR 0
#endif
inline bool StaticOK(const Action& p)
{
#if NW_NOJIT_VU1_CACHED_LOI
    if(p.immediate!=((p.upper&0x80000000u)!=0)||
       (p.immediate&&(p.saveVF||p.saveClip||p.discardLower||p.lowerLeaf)))return false;
#endif
    if (p.saveVF > 31 ||
#if NW_NOJIT_VU1_CACHED_LOI
        (!p.immediate&&!p.lowerLeaf) ||
#else
        !p.lowerLeaf ||
#endif
        (!p.hasArithmetic && !p.upperLeaf) ||
        (p.hasArithmetic && (!p.arithmetic.execute ||
            p.arithmetic.originalCode != p.upper || p.arithmetic.legacy != p.upperLeaf)))
        return false;
    return true;
}
[[gnu::always_inline]] inline bool Execute(VURegs& vu, const Action& p,
    NWVU1CachedArithmetic::Context& arithmetic)
{
#if NW_NOJIT_VU1_TRUSTED_PAIR
    (void)arithmetic;
#else
    if (!arithmetic.admitted || arithmetic.vu != &vu || !StaticOK(p))
        return false;
#endif
#if defined(NW_NOJIT_VU1_LEAN3) && NW_NOJIT_VU1_LEAN3
    if (p.simple) {
        vu.code = p.upper;
        if (p.hasArithmetic) {
#if defined(NW_NOJIT_VU1_LEAN4) && NW_NOJIT_VU1_LEAN4 && NW_NOJIT_VU1_TRUSTED_PAIR
            if (p.arithmetic.execute(arithmetic, p.arithmetic) ==
                NWVU1CachedArithmetic::Route::Rejected)
                return false;
#else
            if (NWVU1CachedArithmetic::Execute(arithmetic, p.arithmetic) ==
                NWVU1CachedArithmetic::Route::Rejected)
                return false;
#endif
        } else {
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP
            if (!p.upperNop)
#endif
            p.upperLeaf();
        }
        vu.code = p.lower;
#if defined(NW_NOJIT_VU1_FAST_LOWER) && NW_NOJIT_VU1_FAST_LOWER
        if (p.lowerKind) {
            NWVU1FastLower::Execute(vu, static_cast<NWVU1FastLower::Kind>(p.lowerKind), p.lowerFields);
            return true;
        }
#endif
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP
        if (!p.lowerNop)
#endif
        p.lowerLeaf();
        return true;
    }
#endif
    const unsigned saveVF = p.saveVF;
    const bool saveClip = p.saveClip;
    const bool discardLower = p.discardLower;
    VECTOR oldVF, newVF;
    REG_VI oldClip, newClip;
    if (saveVF)
        oldVF = vu.VF[saveVF];
    if (saveClip)
        oldClip = vu.VI[REG_CLIP_FLAG];
    vu.code = p.upper;
    if (p.hasArithmetic) {
        if (NWVU1CachedArithmetic::Execute(arithmetic, p.arithmetic) ==
            NWVU1CachedArithmetic::Route::Rejected)
            return false;
    } else {
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP
        if (!p.upperNop)
#endif
        p.upperLeaf();
    }
#if NW_NOJIT_VU1_CACHED_LOI
    if(p.immediate){
        vu.VI[REG_I].UL=p.lower;
        return true;
    }
#endif
    if (!discardLower) {
        if (saveVF) {
            newVF = vu.VF[saveVF];
            vu.VF[saveVF] = oldVF;
        }
        if (saveClip) {
            newClip = vu.VI[REG_CLIP_FLAG];
            vu.VI[REG_CLIP_FLAG] = oldClip;
        }
        vu.code = p.lower;
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP
        if (!p.lowerNop)
#endif
        p.lowerLeaf();
        if (saveVF)
            vu.VF[saveVF] = newVF;
        if (saveClip)
            vu.VI[REG_CLIP_FLAG] = newClip;
    }
    return true;
}
}
#endif
#endif
