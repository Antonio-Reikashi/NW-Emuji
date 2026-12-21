// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if (defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER) || (defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED) || (defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS)
#include "NWVU1FusedPairs2.h"
#else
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

template<LK Kind,unsigned Enqueue,bool Backup>
[[gnu::noinline]] static void Lower(C::Context& c,const C::Record* r){
    auto& v=*c.vu;
#if NW_NOJIT_VU1_FUSED_UARCH
    const bool deferred=r->hot.deferred;
    if(!deferred){v.code=r->hot.lowerCode;v.cycle=c.base+r->issueOffset;}
    else if constexpr(UarchNeedsCycle<Kind,Backup>)v.cycle=c.base+r->issueOffset;
    RunUarchLower<Kind,Backup>(v,r);
#else
    const auto& a=*static_cast<const Action*>(r->action);
    v.code=a.lower;
    NWVU1FusedLower::Run<Kind,Backup>(v,a.lower);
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
template<auto Provider,unsigned Retired,unsigned Kind>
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
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.upper(c,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->upperTail(c,r);
#endif
}
#endif
template<auto Provider,unsigned Retired,unsigned Kind=4>
[[gnu::noinline]] static void Setup(C::Context& c,const C::Record* r){
    static_assert(std::endian::native==std::endian::little);
    static_assert(offsetof(C::Context,pending)==offsetof(C::Context,unbounded)+1);
    u16 mode;std::memcpy(&mode,&c.unbounded,sizeof mode);
    if(mode!=1){
#if defined(NW_NOJIT_VU1_FUSED_PENDING) && NW_NOJIT_VU1_FUSED_PENDING
        if(mode&0xffu){[[clang::musttail]] return SetupPending<Provider,Retired,Kind>(c,r);}
#endif
        const auto fallback=C::selectSimple<Provider,Retired,Kind>(r->enqueueFlags&3);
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
struct Shape {Op op;u8 mask;bool bc;unsigned lowers;C::Handler upper;
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    C::Handler discard{};
#endif
};
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
#define NW_FUSED_ROW(O,M,B) {Op::O,M,B,Memory|Integer|NopLower,Upper<Op::O,M,B,false>,Upper<Op::O,M,B,true>}
#else
#define NW_FUSED_ROW(O,M,B) {Op::O,M,B,Memory|Integer|NopLower,Upper<Op::O,M,B>}
#endif
#define NW_FUSED_MASK(O,M) NW_FUSED_ROW(O,M,false),NW_FUSED_ROW(O,M,true)
#define NW_FUSED_OP(O) NW_FUSED_MASK(O,15),NW_FUSED_MASK(O,14),NW_FUSED_MASK(O,7),NW_FUSED_MASK(O,1)
inline constexpr Shape Shapes[]={NW_FUSED_OP(Add),NW_FUSED_OP(Subtract),NW_FUSED_OP(Multiply),NW_FUSED_OP(Madd),NW_FUSED_OP(Msub)
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
#define NW_MISC_ROW(O,M,B) {Op::O,M,B,Memory|Integer|NopLower,UpperMisc<Op::O,M,B>}
#define NW_MISC_UNARY(O) NW_MISC_ROW(O,15,false),NW_MISC_ROW(O,14,false),NW_MISC_ROW(O,7,false),NW_MISC_ROW(O,1,false)
#define NW_MISC_BINARY(O) NW_MISC_UNARY(O),NW_MISC_ROW(O,15,true),NW_MISC_ROW(O,14,true),NW_MISC_ROW(O,7,true),NW_MISC_ROW(O,1,true)
    ,NW_MISC_BINARY(Max),NW_MISC_BINARY(Mini),NW_MISC_UNARY(Ftoi0),NW_MISC_UNARY(Ftoi4)
    ,NW_MISC_UNARY(Ftoi12),NW_MISC_UNARY(Ftoi15),NW_MISC_UNARY(Itof0),NW_MISC_UNARY(Itof4)
    ,NW_MISC_UNARY(Itof12),NW_MISC_UNARY(Itof15),NW_MISC_UNARY(Abs),NW_MISC_UNARY(Clip)
#undef NW_MISC_BINARY
#undef NW_MISC_UNARY
#undef NW_MISC_ROW
#endif
};
#undef NW_FUSED_OP
#undef NW_FUSED_MASK
#undef NW_FUSED_ROW
static_assert(std::size(Shapes)<=128);
template<LK Kind,bool Backup> inline C::Handler SelectLower(unsigned e){
    switch(e){case 0:return Lower<Kind,0,Backup>;case 1:return Lower<Kind,1,Backup>;
        case 2:return Lower<Kind,2,Backup>;case 3:return Lower<Kind,3,Backup>;default:return nullptr;}
}
inline C::Handler SelectLower(NWVU1FusedLower::Selection s,unsigned e){
#define NW_FUSED_LOWER(K) case LK::K:return s.backup?SelectLower<LK::K,true>(e):SelectLower<LK::K,false>(e)
    switch(s.kind){
    case LK::LQ:return SelectLower<LK::LQ,true>(e);
    case LK::SQ:return SelectLower<LK::SQ,true>(e);
#if defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER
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
template<auto Provider> inline void Bind(const P::Plan& plan,C::Block& block,
    std::array<Action,P::MaxPairs>& actions){
    if(!block.ownedHeaders||!block.ownedControls)return;
#if NW_NOJIT_VU1_FUSED_UARCH
    block.uarchBegin=BeginUarch;
#endif
    for(unsigned i=0;i+1<block.count;++i){
        auto& r=block.records[i];auto& a=actions[i];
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
            s.bc==(a.arithmetic.broadcast!=Broadcast::None)&&(s.lowers&(1u<<unsigned(lower.kind)))){
            a.upperTail=s.upper;
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
            if(a.arithmetic.destinationOffset==0xffffu&&s.discard)a.upperTail=s.discard;
#endif
            a.lowerTail=SelectLower(lower,r.enqueueFlags&3);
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

#endif
