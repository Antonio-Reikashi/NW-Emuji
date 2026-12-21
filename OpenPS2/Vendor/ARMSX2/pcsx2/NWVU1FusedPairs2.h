// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_FUSED_PAIRS
#define NW_NOJIT_VU1_FUSED_PAIRS 0
#endif
#if NW_NOJIT_VU1_FUSED_PAIRS
#include "NWVU1FusedLower.h"
#include "NWVUFlagCommit.h"
#include "NWVU1UpperMisc.h"
#ifndef NW_NOJIT_VU_NORMAL_ALLMASKS
#define NW_NOJIT_VU_NORMAL_ALLMASKS 1
#endif
#include "../../../StaticArithmetic/NWStaticVuNormalAllMasks.h"
namespace NWVU1FusedPairs {
namespace C=NWVU1CachedCommands;
namespace P=NWVU1CachedPipeline;
using Action=NWVU1CachedPair::Action;
using NWVU1CachedArithmetic::Op;
using NWVU1CachedArithmetic::Packet;
using NWVU1CachedArithmetic::Broadcast;
using LK=NWVU1FusedLower::Kind;
#if NW_NOJIT_VU1_FUSED_UARCH
#include "NWVU1FusedUarchLower.inl"
#endif
[[gnu::always_inline]] inline NWVU1CachedArithmetic::Context& Arithmetic(C::Context& c){
    return static_cast<NWVU1CachedRunner::Invocation*>(c.arithmeticUser)->job->arithmetic;
}
[[gnu::noinline,gnu::cold]] static void UpperSlow(C::Context& c,const C::Record* r){
#if NW_NOJIT_VU1_FUSED_UARCH
    C::RecoverUarch(c,r);
    c.vu->cycle=c.base+r->issueOffset;
#endif
    const auto& a=*static_cast<const Action*>(r->action);
    if(a.arithmetic.execute(Arithmetic(c),a.arithmetic)==NWVU1CachedArithmetic::Route::Rejected){
        auto& v=*c.vu;v.code=a.upper;
        C::MaterializeHeaders(c);
        C::controls(v,c.last?u16(c.last->controls>>16):c.pendingControls);
        C::Progress(c);c.result={P::Reason::ActionFault,c.completed};return;
    }
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.lower(c,r);
#else
    [[clang::musttail]] return a.lowerTail(c,r);
#endif
}
#if NW_NOJIT_VU1_FUSED_UARCH
inline void BeginUarch(C::Context& c){
    auto& a=Arithmetic(c);
    c.uarchDiscarded=a.discarded;
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    c.uarchReady=a.leanReady&&a.vu==c.vu;
#else
    c.uarchReady=a.vu==c.vu&&a.normalEligible&&NWStaticVuNormalAllMasks::EnabledInThisBuild()&&
        NWStaticVuNormalAllMasks::Detail::Permitted(*a.policy);
#endif
}
#endif
#include "NWVU1FusedUpper.inl"
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS && NWCACHED_CROSS_EXACT && defined(NW_NOJIT_VU1_CROSS_WIDE) && NW_NOJIT_VU1_CROSS_WIDE && defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
#include "NWVU1FusedCross.inl"
#endif
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
template<Op O,unsigned M,bool BC>
[[gnu::noinline]] static void UpperMisc(C::Context& c,const C::Record* r){
#if NW_NOJIT_VU1_FUSED_UARCH
    const auto& p=r->hot;
#else
    const auto& p=static_cast<const Action*>(r->action)->arithmetic;
#endif
    NWVU1UpperMisc::Run<O,M,BC>(*c.vu,p);
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::MiscAccept);
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.lower(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->lowerTail(c,r);
#endif
}
#endif

template<LK Kind,unsigned Enqueue,bool Backup,unsigned M=15>
[[gnu::noinline]] static void Lower(C::Context& c,const C::Record* r){
    auto& v=*c.vu;
#if NW_NOJIT_VU1_FUSED_UARCH
    const bool deferred=r->hot.deferred;
    if(!deferred){v.code=r->hot.lowerCode;v.cycle=c.base+r->issueOffset;}
    else if constexpr(UarchNeedsCycle<Kind,Backup>)v.cycle=c.base+r->issueOffset;
    RunUarchLower<Kind,Backup,M>(v,r);
#else
    const auto& a=*static_cast<const Action*>(r->action);
    v.code=a.lower;
    NWVU1FusedLower::Run<Kind,Backup,M>(v,a.lower);
#endif
    if constexpr(Enqueue&1){
#if NW_NOJIT_VU1_FUSED_UARCH
        auto& slot=*reinterpret_cast<fmacPipe*>(reinterpret_cast<u8*>(&v)+r->hot.captureOffset);
#else
        const unsigned s=r->fmacSlot;auto& slot=v.fmac[s];
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
        static_assert(offsetof(fmacPipe,statusflag)==offsetof(fmacPipe,macflag)+sizeof(u32));
        static_assert(offsetof(VURegs,statusflag)==offsetof(VURegs,macflag)+sizeof(u32));
        std::memcpy(&slot.macflag,&v.macflag,2*sizeof(u32));slot.clipflag=v.clipflag;
        if(!deferred){c.lastWriter[r->fmacSlot]=r;c.lastBase[r->fmacSlot]=c.base;}
#else
        slot.macflag=v.macflag;slot.statusflag=v.statusflag;slot.clipflag=v.clipflag;
        c.lastWriter[s]=r;c.lastBase[s]=c.base;
#endif
    }
    if constexpr(Enqueue&2){
        auto& slot=v.ialu[(r->enqueueFlags>>2)&3];
        std::memcpy(&slot.reg,&r->ialuReg,sizeof(slot.reg));
#if NW_NOJIT_VU1_FUSED_UARCH
        slot.sCycle=c.base+r->issueOffset;slot.Cycle=u32(r->ialuCycle);
#else
        slot.sCycle=v.cycle;slot.Cycle=u32(r->ialuCycle);
#endif
    }
#if NW_NOJIT_VU1_FUSED_UARCH
    if(deferred){if(r->hot.terminal){[[clang::musttail]] return C::UarchSpanEnd(c,r);}}
    else c.last=r;
#else
    c.last=r;
#endif
    const auto* next=r+1;
    [[clang::musttail]] return next->handler(c,next);
}
#if defined(NW_NOJIT_VU1_FUSED_PENDING) && NW_NOJIT_VU1_FUSED_PENDING
#if !(NW_NOJIT_VU1_LEAN_PAIR && NW_NOJIT_VU1_PENDING_LIVE_INLINE) || NW_NOJIT_VU1_PENDING_QP
#error FUSED_PENDING mirrors the LEAN_PAIR + PENDING_LIVE_INLINE (PENDING_QP OFF) order of pair<>
#endif
template<auto Provider,unsigned Retired,unsigned Kind
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
    ,bool NopUpper=false
#endif
>
[[gnu::noinline]] static void SetupPending(C::Context& c,const C::Record* r){
    auto& v=*c.vu;
    const u64 stepCycle=c.base+r->issueOffset;
    const bool matureQ=(c.pending&1u)&&(stepCycle-v.fdiv.sCycle)>=v.fdiv.Cycle;
    const bool matureP=(c.pending&2u)&&(stepCycle-v.efu.sCycle)>=v.efu.Cycle;
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter,c.pending,false);
#endif
#if !NW_NOJIT_VU1_FUSED_UARCH
    v.cycle=stepCycle;
#endif
    for(unsigned n=0;n<Retired;++n)
#if NW_NOJIT_VU1_FUSED_UARCH
        C::PublishUarch(v,r,n,
#else
        P::PublishPrepared(v,(r->firstRetire+n)&3,
#endif
        Kind<4?Kind:(r->mathIndex>>(NW_VU1_PAIR_BITS+2*n))&3u);
    if(matureQ){
        v.fdiv.enable=0;v.VI[REG_Q].UL=v.fdiv.reg.UL;
        v.VI[REG_STATUS_FLAG].UL=(v.VI[REG_STATUS_FLAG].UL&0xFCF)|(v.fdiv.statusflag&0xC30);
        c.pending&=u8(~1u);
    }
    if(matureP){v.efu.enable=0;v.VI[REG_P].UL=v.efu.reg.UL;c.pending&=u8(~2u);}
    if(v.VIBackupCycles)v.VIBackupCycles-=std::min(r->backupDelta,v.VIBackupCycles);
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
    if constexpr(NopUpper){
#if NW_NOJIT_VU1_FUSED_UARCH
        [[clang::musttail]] return r->hot.lower(c,r);
#else
        const auto& a=*static_cast<const Action*>(r->action);v.code=a.upper;
        [[clang::musttail]] return a.lowerTail(c,r);
#endif
    }
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.upper(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->upperTail(c,r);
#endif
}
#endif
template<auto Provider,unsigned Retired,unsigned Kind=4
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
    ,bool NopUpper=false
#endif
>
[[gnu::noinline]] static void Setup(C::Context& c,const C::Record* r){
    static_assert(std::endian::native==std::endian::little);
    static_assert(offsetof(C::Context,pending)==offsetof(C::Context,unbounded)+1);
    u16 mode;std::memcpy(&mode,&c.unbounded,sizeof mode);
    if(mode!=1){
#if defined(NW_NOJIT_VU1_FUSED_PENDING) && NW_NOJIT_VU1_FUSED_PENDING
        if(mode&0xffu){[[clang::musttail]] return SetupPending<Provider,Retired,Kind
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
            ,NopUpper
#endif
            >(c,r);}
#endif
        const auto fallback=
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
            NopUpper?C::selectPlain<Provider>(Retired,r->enqueueFlags&3):
#endif
            C::selectSimple<Provider,Retired,Kind>(r->enqueueFlags&3);
        [[clang::musttail]] return fallback(c,r);
    }
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter,0,false);
#endif
    auto& v=*c.vu;
#if !NW_NOJIT_VU1_FUSED_UARCH
    v.cycle=c.base+r->issueOffset;
#endif
    for(unsigned n=0;n<Retired;++n)
#if NW_NOJIT_VU1_FUSED_UARCH
        C::PublishUarch(v,r,n,
#else
        P::PublishPrepared(v,(r->firstRetire+n)&3,
#endif
        Kind<4?Kind:(r->mathIndex>>(NW_VU1_PAIR_BITS+2*n))&3u);
    if(v.VIBackupCycles)v.VIBackupCycles-=std::min(r->backupDelta,v.VIBackupCycles);
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
    if constexpr(NopUpper){
#if NW_NOJIT_VU1_FUSED_UARCH
        [[clang::musttail]] return r->hot.lower(c,r);
#else
        const auto& a=*static_cast<const Action*>(r->action);v.code=a.upper;
        [[clang::musttail]] return a.lowerTail(c,r);
#endif
    }
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.upper(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->upperTail(c,r);
#endif
}
constexpr unsigned Memory=(1u<<unsigned(LK::LQ))|(1u<<unsigned(LK::LQI))|
    (1u<<unsigned(LK::SQ))|(1u<<unsigned(LK::SQI));
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
constexpr unsigned Integer=(1u<<unsigned(LK::IADDIU))|(1u<<unsigned(LK::IADDI))|
    (1u<<unsigned(LK::IADD))|(1u<<unsigned(LK::ISUB))|(1u<<unsigned(LK::IAND))|(1u<<unsigned(LK::IOR))|
    (1u<<unsigned(LK::ISUBIU))|(1u<<unsigned(LK::MTIR))|(1u<<unsigned(LK::MFIR))|(1u<<unsigned(LK::ILW))|
    (1u<<unsigned(LK::ILWR))|(1u<<unsigned(LK::ISW))|(1u<<unsigned(LK::ISWR));
#else
constexpr unsigned Integer=(1u<<unsigned(LK::IADDIU))|(1u<<unsigned(LK::IADDI))|
    (1u<<unsigned(LK::IADD));
#endif
#if defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER
constexpr unsigned NopLower=1u<<unsigned(LK::Nop);
#else
constexpr unsigned NopLower=0;
#endif
#if defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED
constexpr u64 MaskedMemory=(1ull<<unsigned(LK::LQMasked))|(1ull<<unsigned(LK::LQIMasked))|
    (1ull<<unsigned(LK::LQDMasked))|(1ull<<unsigned(LK::SQMasked))|
    (1ull<<unsigned(LK::SQIMasked))|(1ull<<unsigned(LK::SQDMasked));
#else
constexpr unsigned MaskedMemory=0;
#endif
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
constexpr u64 MiscLower=((1ull<<(unsigned(LK::MR32)+1))-1)&~((1ull<<unsigned(LK::FCAND))-1);
#else
constexpr unsigned MiscLower=0;
#endif
#if (defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED) || (defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS)
using LowerBits=u64;

#else
using LowerBits=unsigned;
#endif
struct Shape {Op op;u8 mask;bool bc;LowerBits lowers;C::Handler upper;
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    C::Handler discard{};
#endif
};
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
#define NW_FUSED_ROW(O,M,B) {Op::O,M,B,Memory|Integer|NopLower|MaskedMemory|MiscLower,Upper<Op::O,M,B,false>,Upper<Op::O,M,B,true>}
#else
#define NW_FUSED_ROW(O,M,B) {Op::O,M,B,Memory|Integer|NopLower|MaskedMemory|MiscLower,Upper<Op::O,M,B>}
#endif
#define NW_FUSED_MASK(O,M) NW_FUSED_ROW(O,M,false),NW_FUSED_ROW(O,M,true)
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
#define NW_FUSED_ZERO(O) {Op::O,0,false,Memory|Integer|NopLower|MaskedMemory|MiscLower,UpperSlow},{Op::O,0,true,Memory|Integer|NopLower|MaskedMemory|MiscLower,UpperSlow}
#define NW_FUSED_OP(O) NW_FUSED_ZERO(O),NW_FUSED_MASK(O,1),NW_FUSED_MASK(O,2),NW_FUSED_MASK(O,3),NW_FUSED_MASK(O,4),NW_FUSED_MASK(O,5),NW_FUSED_MASK(O,6),NW_FUSED_MASK(O,7),NW_FUSED_MASK(O,8),NW_FUSED_MASK(O,9),NW_FUSED_MASK(O,10),NW_FUSED_MASK(O,11),NW_FUSED_MASK(O,12),NW_FUSED_MASK(O,13),NW_FUSED_MASK(O,14),NW_FUSED_MASK(O,15)
#else
#define NW_FUSED_OP(O) NW_FUSED_MASK(O,15),NW_FUSED_MASK(O,14),NW_FUSED_MASK(O,7),NW_FUSED_MASK(O,1)
#endif
inline constexpr Shape Shapes[]={NW_FUSED_OP(Add),NW_FUSED_OP(Subtract),NW_FUSED_OP(Multiply),NW_FUSED_OP(Madd),NW_FUSED_OP(Msub)
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
#define NW_MISC_ROW(O,M,B) {Op::O,M,B,Memory|Integer|NopLower|MaskedMemory|MiscLower,UpperMisc<Op::O,M,B>}
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
#define NW_MISC_MASKS(O,B) NW_MISC_ROW(O,0,B),NW_MISC_ROW(O,1,B),NW_MISC_ROW(O,2,B),NW_MISC_ROW(O,3,B),NW_MISC_ROW(O,4,B),NW_MISC_ROW(O,5,B),NW_MISC_ROW(O,6,B),NW_MISC_ROW(O,7,B),NW_MISC_ROW(O,8,B),NW_MISC_ROW(O,9,B),NW_MISC_ROW(O,10,B),NW_MISC_ROW(O,11,B),NW_MISC_ROW(O,12,B),NW_MISC_ROW(O,13,B),NW_MISC_ROW(O,14,B),NW_MISC_ROW(O,15,B)
#define NW_MISC_UNARY(O) NW_MISC_MASKS(O,false)
#define NW_MISC_BINARY(O) NW_MISC_MASKS(O,false),NW_MISC_MASKS(O,true)
#else
#define NW_MISC_UNARY(O) NW_MISC_ROW(O,15,false),NW_MISC_ROW(O,14,false),NW_MISC_ROW(O,7,false),NW_MISC_ROW(O,1,false)
#define NW_MISC_BINARY(O) NW_MISC_UNARY(O),NW_MISC_ROW(O,15,true),NW_MISC_ROW(O,14,true),NW_MISC_ROW(O,7,true),NW_MISC_ROW(O,1,true)
#endif
    ,NW_MISC_BINARY(Max),NW_MISC_BINARY(Mini),NW_MISC_UNARY(Ftoi0),NW_MISC_UNARY(Ftoi4)
    ,NW_MISC_UNARY(Ftoi12),NW_MISC_UNARY(Ftoi15),NW_MISC_UNARY(Itof0),NW_MISC_UNARY(Itof4)
    ,NW_MISC_UNARY(Itof12),NW_MISC_UNARY(Itof15),NW_MISC_UNARY(Abs),NW_MISC_UNARY(Clip)
#undef NW_MISC_MASKS
#undef NW_MISC_BINARY
#undef NW_MISC_UNARY
#undef NW_MISC_ROW
#endif
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS && NWCACHED_CROSS_EXACT
#if defined(NW_NOJIT_VU1_CROSS_WIDE) && NW_NOJIT_VU1_CROSS_WIDE && defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
#define NW_CROSS_ROW(O,S,M) {Op::O,M,false,Memory|Integer|NopLower|MaskedMemory|MiscLower,UpperCross<S,M>}
#else
#define NW_CROSS_ROW(O,S,M) {Op::O,M,false,Memory|Integer|NopLower|MaskedMemory|MiscLower,UpperSlow}
#endif
#define NW_CROSS_SLOW(O,M) {Op::O,M,false,Memory|Integer|NopLower|MaskedMemory|MiscLower,UpperSlow}
#define NW_CROSS_ROWS(O,S) NW_CROSS_SLOW(O,0),NW_CROSS_SLOW(O,1),NW_CROSS_ROW(O,S,2),NW_CROSS_SLOW(O,3),NW_CROSS_ROW(O,S,4),NW_CROSS_SLOW(O,5),NW_CROSS_ROW(O,S,6),NW_CROSS_SLOW(O,7),NW_CROSS_ROW(O,S,8),NW_CROSS_SLOW(O,9),NW_CROSS_ROW(O,S,10),NW_CROSS_SLOW(O,11),NW_CROSS_ROW(O,S,12),NW_CROSS_SLOW(O,13),NW_CROSS_ROW(O,S,14),NW_CROSS_SLOW(O,15)
    ,NW_CROSS_ROWS(CrossMul,false),NW_CROSS_ROWS(CrossMsub,true)
#undef NW_CROSS_ROWS
#undef NW_CROSS_SLOW
#undef NW_CROSS_ROW
#endif
};
#undef NW_FUSED_ZERO
#undef NW_FUSED_OP
#undef NW_FUSED_MASK
#undef NW_FUSED_ROW
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
static_assert(std::size(Shapes)<=448);
#else
static_assert(std::size(Shapes)<=128);
#endif
template<LK Kind,bool Backup,unsigned M=15> inline C::Handler SelectLower(unsigned e){
    switch(e){case 0:return Lower<Kind,0,Backup,M>;case 1:return Lower<Kind,1,Backup,M>;
        case 2:return Lower<Kind,2,Backup,M>;case 3:return Lower<Kind,3,Backup,M>;default:return nullptr;}
}
#if (defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED) || (defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS)
template<LK K,bool B> inline C::Handler SelectMaskedLower(unsigned e,unsigned mask){
#define NW_FUSED_MASK_LOWER(M) case M:return SelectLower<K,B,M>(e);
    switch(mask){
    NW_FUSED_MASK_LOWER(0) NW_FUSED_MASK_LOWER(1) NW_FUSED_MASK_LOWER(2) NW_FUSED_MASK_LOWER(3)
    NW_FUSED_MASK_LOWER(4) NW_FUSED_MASK_LOWER(5) NW_FUSED_MASK_LOWER(6) NW_FUSED_MASK_LOWER(7)
    NW_FUSED_MASK_LOWER(8) NW_FUSED_MASK_LOWER(9) NW_FUSED_MASK_LOWER(10) NW_FUSED_MASK_LOWER(11)
    NW_FUSED_MASK_LOWER(12) NW_FUSED_MASK_LOWER(13) NW_FUSED_MASK_LOWER(14) NW_FUSED_MASK_LOWER(15)
    }
#undef NW_FUSED_MASK_LOWER
    return nullptr;
}
#endif
inline C::Handler SelectLower(NWVU1FusedLower::Selection s,unsigned e,unsigned mask=15){
#define NW_FUSED_LOWER(K) case LK::K:return s.backup?SelectLower<LK::K,true>(e):SelectLower<LK::K,false>(e)
    switch(s.kind){
    case LK::LQ:return SelectLower<LK::LQ,true>(e);
    case LK::SQ:return SelectLower<LK::SQ,true>(e);
#if (defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER) || (defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER)
    case LK::Nop:return SelectLower<LK::Nop,true>(e);
#endif
    NW_FUSED_LOWER(LQI);NW_FUSED_LOWER(SQI);NW_FUSED_LOWER(IADDIU);NW_FUSED_LOWER(IADDI);
    NW_FUSED_LOWER(IADD);
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    NW_FUSED_LOWER(ISUB);NW_FUSED_LOWER(IAND);NW_FUSED_LOWER(IOR);NW_FUSED_LOWER(ISUBIU);
    NW_FUSED_LOWER(MTIR);NW_FUSED_LOWER(ILW);NW_FUSED_LOWER(ILWR);
    case LK::MFIR:return SelectLower<LK::MFIR,true>(e);
    case LK::ISW:return SelectLower<LK::ISW,true>(e);
    case LK::ISWR:return SelectLower<LK::ISWR,true>(e);
#endif
#if defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED
#define NW_FUSED_MASKED(O) case LK::O##Masked:return s.backup?SelectMaskedLower<LK::O##Masked,true>(e,mask):SelectMaskedLower<LK::O##Masked,false>(e,mask)
    NW_FUSED_MASKED(LQ);NW_FUSED_MASKED(LQI);NW_FUSED_MASKED(LQD);
    NW_FUSED_MASKED(SQ);NW_FUSED_MASKED(SQI);NW_FUSED_MASKED(SQD);
#undef NW_FUSED_MASKED
#endif
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
    NW_FUSED_LOWER(FCAND);NW_FUSED_LOWER(FCOR);NW_FUSED_LOWER(FCEQ);NW_FUSED_LOWER(FCSET);NW_FUSED_LOWER(FCGET);
    NW_FUSED_LOWER(FSAND);NW_FUSED_LOWER(FSEQ);NW_FUSED_LOWER(FSOR);NW_FUSED_LOWER(FSSET);
    NW_FUSED_LOWER(FMAND);NW_FUSED_LOWER(FMEQ);NW_FUSED_LOWER(FMOR);
    case LK::MFP:return SelectMaskedLower<LK::MFP,true>(e,mask);
    case LK::MOVE:return SelectMaskedLower<LK::MOVE,true>(e,mask);
    case LK::MR32:return SelectMaskedLower<LK::MR32,true>(e,mask);
#endif
    default:return nullptr;
    }
#undef NW_FUSED_LOWER
}
template<auto Provider> inline C::Handler SelectSetup(unsigned r,unsigned k){
    switch(r){case 0:return Setup<Provider,0>;case 1:switch(k){
        case 0:return Setup<Provider,1,0>;case 1:return Setup<Provider,1,1>;
        case 2:return Setup<Provider,1,2>;case 3:return Setup<Provider,1,3>;default:return nullptr;}
    case 2:return Setup<Provider,2>;case 3:return Setup<Provider,3>;case 4:return Setup<Provider,4>;default:return nullptr;}
}
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
template<auto Provider> inline C::Handler SelectNopSetup(unsigned retired,unsigned kind){
    switch(retired){case 0:return Setup<Provider,0,4,true>;case 1:switch(kind){
    case 0:return Setup<Provider,1,0,true>;case 1:return Setup<Provider,1,1,true>;
    case 2:return Setup<Provider,1,2,true>;case 3:return Setup<Provider,1,3,true>;default:return nullptr;}
    case 2:return Setup<Provider,2,4,true>;case 3:return Setup<Provider,3,4,true>;
    case 4:return Setup<Provider,4,4,true>;default:return nullptr;}
}
#endif
template<auto Provider> inline void Bind(const P::Plan& plan,C::Block& block,
    std::array<Action,P::MaxPairs>& actions){
    if(!block.ownedHeaders||!block.ownedControls)return;
#if NW_NOJIT_VU1_FUSED_UARCH
    block.uarchBegin=BeginUarch;
#endif
    for(unsigned i=0;i+1<block.count;++i){
        auto& r=block.records[i];auto& a=actions[i];
#if defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER
        if(a.simple&&a.upperNop&&!a.hasArithmetic&&!a.immediate&&!a.discardLower&&!a.saveVF&&!a.saveClip&&
           !(a.upper&0x7e000000u)&&!(r.enqueueFlags&0xf0)&&!(r.mathIndex&NW_VU1_FLOW_BITS_RAW)&&
           r.handler==C::selectPlain<Provider>(plan.steps[i].retireCount,r.enqueueFlags&3)){
            const auto lower=a.lowerNop?NWVU1FusedLower::Selection{LK::Nop,true}:NWVU1FusedLower::Select(a.lowerLeaf,a.lower);
            if(auto tail=SelectLower(lower,r.enqueueFlags&3,(a.lower>>21)&15)){
                a.lowerTail=tail;r.handler=SelectNopSetup<Provider>(plan.steps[i].retireCount,(r.mathIndex>>NW_VU1_PAIR_BITS)&3);
#if NW_NOJIT_VU1_FUSED_UARCH
                C::BindUarchRecord(r,a);r.hot.deferred=true;
#endif
            }
            continue;
        }
#endif
#if defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER
        if(!a.simple||!a.hasArithmetic||a.immediate||a.discardLower||a.saveVF||a.saveClip||
#else
        if(!a.simple||!a.hasArithmetic||a.lowerNop||a.immediate||a.discardLower||a.saveVF||a.saveClip||
#endif
           (a.upper&0x7e000000u)||(r.enqueueFlags&0xf0)||(r.mathIndex&NW_VU1_FLOW_BITS_RAW))continue;
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
        if(a.arithmetic.op>=Op::Max&&a.arithmetic.op!=Op::Clip&&!a.arithmetic.fd)continue;
#endif
        const auto generic=C::selectSimple<Provider>(plan.steps[i].retireCount,r.enqueueFlags&3,(r.mathIndex>>NW_VU1_PAIR_BITS)&3);
        if(r.handler!=generic)continue;
#if defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER
        const auto lower=a.lowerNop?NWVU1FusedLower::Selection{LK::Nop,true}:NWVU1FusedLower::Select(a.lowerLeaf,a.lower);
#else
        const auto lower=NWVU1FusedLower::Select(a.lowerLeaf,a.lower);
#endif
        if(lower.kind==LK::None)continue;
        for(const auto& s:Shapes)if(s.op==a.arithmetic.op&&s.mask==a.arithmetic.guestMask&&
            s.bc==(a.arithmetic.broadcast!=Broadcast::None)&&(s.lowers&(LowerBits(1)<<unsigned(lower.kind)))){
            a.upperTail=s.upper;
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
            if(a.arithmetic.destinationOffset==0xffffu&&s.discard)a.upperTail=s.discard;
#endif
            a.lowerTail=SelectLower(lower,r.enqueueFlags&3,(a.lower>>21)&15);
            r.handler=SelectSetup<Provider>(plan.steps[i].retireCount,(r.mathIndex>>NW_VU1_PAIR_BITS)&3);
#if NW_NOJIT_VU1_FUSED_UARCH
            C::BindUarchRecord(r,a);r.hot.deferred=true;
#endif
            break;
        }
    }
#if NW_NOJIT_VU1_FUSED_UARCH
    C::PlanUarchSpans(block);
#endif
}
}
#endif
