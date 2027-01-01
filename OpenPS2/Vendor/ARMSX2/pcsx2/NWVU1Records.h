// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWVU1RecordsConfig.h"
#if NW_NOJIT_VU1_RECORDS_ALLMASK
#define NW_REC_MORE_MASKS(X,O) X(O,2) X(O,3) X(O,4) X(O,5) X(O,6) X(O,8) X(O,9) X(O,10) X(O,11) X(O,12) X(O,13)
#else
#define NW_REC_MORE_MASKS(X,O)
#endif
#if defined(NW_NOJIT_VU1_MISC_LEAN) && NW_NOJIT_VU1_MISC_LEAN
#define NW_VU1_MISC_MORE_MASKS(X,O) X(O,2) X(O,3) X(O,4) X(O,5) X(O,6) X(O,8) X(O,9) X(O,10) X(O,11) X(O,12) X(O,13)
#endif
#if NW_NOJIT_VU1_RECORDS
#include <memory>
#include <vector>
#if defined(NW_NOJIT_VU1_BUILD_LUT) && NW_NOJIT_VU1_BUILD_LUT
#include <array>
#include <cstdint>
#include <unordered_map>
#endif
#if (defined(NW_NOJIT_VU1_DEAD_FLAGS) && NW_NOJIT_VU1_DEAD_FLAGS) || (defined(NW_NOJIT_VU1_VI_TRIM_WIDE) && NW_NOJIT_VU1_VI_TRIM_WIDE)
#include <unordered_set>
#endif
#include "NWVU1RecordsDecode.h"
#include "NWVU1RecordsData.h"
#include "NWVU1MoveNeon.h"
#if NW_NOJIT_VU1_RECORDS_FAST
#if defined(NW_NOJIT_VU1_FUSED_BRANCH) && NW_NOJIT_VU1_FUSED_BRANCH
#include "NWVU1FusedBranch.h"
#endif
#if defined(NW_NOJIT_VU1_FUSED_FDIV) && NW_NOJIT_VU1_FUSED_FDIV
#include "NWVU1FusedFdiv.h"
#endif
#if NW_NOJIT_VU1_FAST_UPPER2
#include "NWVU1Upper2.h"
#endif
#endif
namespace NWVU1Records {
namespace C=NWVU1CachedCommands;
namespace P=NWVU1CachedPipeline;
namespace A=NWVU1CachedArithmetic;
using Action=NWVU1CachedPair::Action;
using A::Op;using A::Packet;using A::Broadcast;
using LK=NWVU1FusedLower::Kind;
using NWVU1FusedPairs::Arithmetic;
#if NW_NOJIT_VU1_RECORDS_COVERAGE || NW_NOJIT_VU1_RECORDS_KICK
inline void CountRecord(const Record& r){
#if NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Records);
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Kinds+r.reserved);
#endif
}
#endif
[[gnu::always_inline]] inline void Next(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto* next=r+1;
#if NW_NOJIT_VU1_RECORDS_COVERAGE || NW_NOJIT_VU1_RECORDS_KICK
    CountRecord(*next);
#endif
    [[clang::musttail]] return next->handler(c,reinterpret_cast<const C::Record*>(next));
}
[[gnu::always_inline]] inline u8 Age(const Context& c,u16 encoded){
    const unsigned start=(encoded&256u)?c.recordsBackup:4u;
    return u8(start-std::min(start,unsigned(encoded&255u)));
}
[[gnu::noinline,gnu::cold]] static void UpperSlow(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& p=*static_cast<const Packet*>(r->body);
    p.execute(Arithmetic(c),p);
    [[clang::musttail]] return Next(c,cursor);
}
#include "NWVU1RecordsUpper.inl"
#if NW_NOJIT_VU1_UPPER_MISC_PACKETS
template<Op O,unsigned M,bool BC>
static void Misc(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    NWVU1UpperMisc::Run<O,M,BC>(*c.vu,*static_cast<const Packet*>(r->body));
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::MiscAccept);
#endif
    [[clang::musttail]] return Next(c,cursor);
}
#endif
template<unsigned Kind>
static void Publish(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    P::PublishPrepared(*c.vu,r->slot,Kind);
    [[clang::musttail]] return Next(c,cursor);
}
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
template<unsigned Kind>
static void PublishSoft(Context& c,const C::Record* cursor){
    [[clang::musttail]] return Publish<Kind>(c,cursor);
}
#endif
static void Capture(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    auto& v=*c.vu;auto& s=v.fmac[r->slot];
    s.macflag=v.macflag;s.statusflag=v.statusflag;s.clipflag=v.clipflag;
    [[clang::musttail]] return Next(c,cursor);
}
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
static void CaptureSoft(Context& c,const C::Record* cursor){
    [[clang::musttail]] return Capture(c,cursor);
}
#endif
static void Ialu(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& p=*static_cast<const C::Record*>(r->body);
    auto& slot=c.vu->ialu[r->slot];
    std::memcpy(&slot.reg,&p.ialuReg,sizeof slot.reg);
    slot.sCycle=c.base+r->cycleOff;slot.Cycle=u32(p.ialuCycle);
    [[clang::musttail]] return Next(c,cursor);
}
template<LK Kind,bool Backup>
static void Lower(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    auto& v=*c.vu;
    if constexpr(Backup){v.cycle=c.base+r->cycleOff;v.VIBackupCycles=Age(c,r->age);}
    NWVU1FusedLower::Run<Kind,Backup>(v,u32(r->aux));
    [[clang::musttail]] return Next(c,cursor);
}
template<Extra Kind,unsigned M=0>
static void LowerExtra(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    auto& v=*c.vu;const u32 code=u32(r->aux);
    if constexpr(Kind==Extra::LQ||Kind==Extra::SQ){
        const auto f=NWVU1FastLower::Decode(code);
        NWVU1FastLower::Execute(v,Kind==Extra::LQ?NWVU1FastLower::LQ:NWVU1FastLower::SQ,f);
    }else if constexpr(Kind==Extra::Mfp){
        const unsigned ft=(code>>16)&31u;
        if(ft){
            const uint32x4_t mask={M&8?~0u:0u,M&4?~0u:0u,M&2?~0u:0u,M&1?~0u:0u};
            vst1q_u32(v.VF[ft].UL,vbslq_u32(mask,vdupq_n_u32(v.VI[REG_P].UL),vld1q_u32(v.VF[ft].UL)));
        }
    }else if((code>>16)&31)NWVU1MoveNeon::Run<Kind==Extra::Rotate,M>(v,code);
    [[clang::musttail]] return Next(c,cursor);
}
template<BranchKind K>
static void Branch(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& pair=*static_cast<const C::Record*>(r->body);
    auto& v=*c.vu;const u32 code=u32(r->aux);
    v.VIBackupCycles=Age(c,r->age);v.VI[REG_TPC].UL=pair.bytePC+8;
    const unsigned is=(code>>11)&15u,it=(code>>16)&15u;
    u32 target;
    bool take=true;
    if constexpr(K==BranchKind::Jr||K==BranchKind::Jalr)target=v.VI[is].US[0]*8u;
    else {
        const s32 imm=s32(code<<21)>>21;
        target=(pair.bytePC+8+imm*8)&0x3fffu;
        if constexpr(K!=BranchKind::B&&K!=BranchKind::Bal){
            s16 src=v.VI[is].US[0],dst=v.VI[it].US[0];
            if(v.VIBackupCycles>2){
                if(v.VIRegNumber==is)src=s16(v.VIOldValue);
                if(v.VIRegNumber==it)dst=s16(v.VIOldValue);
            }
            if constexpr(K==BranchKind::Eq)take=src==dst;
            if constexpr(K==BranchKind::Ne)take=src!=dst;
            if constexpr(K==BranchKind::Ltz)take=src<0;
            if constexpr(K==BranchKind::Gtz)take=src>0;
            if constexpr(K==BranchKind::Lez)take=src<=0;
            if constexpr(K==BranchKind::Gez)take=src>=0;
        }
    }
    if constexpr(K==BranchKind::Bal||K==BranchKind::Jalr)
        if(it)v.VI[it].US[0]=u16((pair.bytePC+16)/8);
    if(take){v.branchpc=target;v.branch=1;}
    [[clang::musttail]] return Next(c,cursor);
}
inline Handler SelectBranchRecord(BranchKind k){
#define NW_RB(K) case BranchKind::K:return Branch<BranchKind::K>;
    switch(k){NW_RB(Eq) NW_RB(Ne) NW_RB(Ltz) NW_RB(Gtz) NW_RB(Lez)
        NW_RB(Gez) NW_RB(B) NW_RB(Bal) NW_RB(Jr) NW_RB(Jalr) default:return nullptr;}
#undef NW_RB
}
#if NW_NOJIT_VU1_RECORDS_KICK
[[gnu::always_inline]] inline void Jump(Context& c,const C::Record* cursor){
    const auto* next=reinterpret_cast<const Record*>(cursor);
    CountRecord(*next);
    [[clang::musttail]] return next->handler(c,reinterpret_cast<const C::Record*>(next));
}
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
inline bool KickSyncPair(const Action& a){
    if(a.immediate)return false;
    const u32 code=a.lower;
    if(!(code>>31))return (code>>25)==0x01u||(code>>25)==0x05u;
    const u32 funct=code&0x3fu,index=(code>>6)&31u;
    if(funct<0x3cu)return false;
    switch(funct&3u){
    case 0:return index==27u;
    case 1:return index==13u;
    case 3:return index==13u||index==15u;
    default:return false;
    }
}
#endif
static void KickCheckpoint(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);auto& v=*c.vu;
    v.cycle=c.base+r->cycleOff;v.VIBackupCycles=Age(c,r->age);
    _vuXGKICKTransfer((v.cycle-v.xgkicklastcycle)-1,false);
    if(!v.xgkickenable){
        const auto* next=c.block->operationRecords->records.data()+r->aux;
        [[clang::musttail]] return Jump(c,reinterpret_cast<const C::Record*>(next));
    }
    [[clang::musttail]] return Next(c,cursor);
}
static void KickLeaf(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& a=*static_cast<const Action*>(r->body);
    c.vu->cycle=c.base+r->cycleOff;c.vu->code=a.lower;a.lowerLeaf();
    const auto* next=c.block->operationRecords->kickRecords.data()+r->aux;
    [[clang::musttail]] return Jump(c,reinterpret_cast<const C::Record*>(next));
}
#endif
static void EfuAdjust(Context& c,const C::Record* cursor){
    c.vu->efu.Cycle-=1;
    [[clang::musttail]] return Next(c,cursor);
}
template<bool Efu>
static void RetirePipe(Context& c,const C::Record* cursor){
    auto& v=*c.vu;
    if constexpr(Efu){v.efu.enable=0;v.VI[REG_P].UL=v.efu.reg.UL;c.pending&=u8(~2u);}
    else {
        v.fdiv.enable=0;v.VI[REG_Q].UL=v.fdiv.reg.UL;
        v.VI[REG_STATUS_FLAG].UL=(v.VI[REG_STATUS_FLAG].UL&0xFCF)|(v.fdiv.statusflag&0xC30);
        c.pending&=u8(~1u);
    }
    [[clang::musttail]] return Next(c,cursor);
}
template<bool Efu>
static void PipeLeaf(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& a=*static_cast<const Action*>(r->body);
    c.vu->cycle=c.base+r->cycleOff;c.vu->code=a.lower;a.lowerLeaf();
    [[clang::musttail]] return Next(c,cursor);
}
template<bool Efu>
static void IssuePipe(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);auto& v=*c.vu;
    if constexpr(Efu){
        v.efu.enable=1;v.efu.sCycle=c.base+r->cycleOff;v.efu.Cycle=u32(r->aux);v.efu.reg.UL=v.p.UL;c.pending|=2u;
    }else{
        v.fdiv.enable=1;v.fdiv.sCycle=c.base+r->cycleOff;v.fdiv.Cycle=u32(r->aux);
        v.fdiv.reg.F=v.q.F;v.fdiv.statusflag=v.statusflag;c.pending|=1u;
    }
    [[clang::musttail]] return Next(c,cursor);
}
inline bool PendingKey(const VURegs& v,u32& key){
    key=0;
    const auto add=[&](const auto& p,unsigned shift,unsigned enable){
        if(!p.enable)return true;
        if(p.enable!=1||!p.Cycle||p.sCycle>v.cycle||p.sCycle>~u64(0)-p.Cycle)return false;
        const u64 deadline=p.sCycle+p.Cycle;
        const u64 remaining=deadline>v.cycle?deadline-v.cycle:0;
        if(remaining>63)return false;
        key|=enable|(u32(remaining)<<shift);return true;
    };
    return add(v.fdiv,16,1u<<28)&&add(v.efu,22,1u<<29);
}
static void Terminal(Context& rc,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    auto& c=rc;auto& v=*c.vu;const auto& stream=*c.block->operationRecords;
    v.cycle=c.base+r->cycleOff;v.VIBackupCycles=Age(rc,stream.finalAge);
    v.code=u32(r->aux);
    if(stream.branch&&v.branch>0&&v.branch--==1){c.takenPC=v.branchpc;c.taken=true;}
    for(unsigned s=0;s<4;++s)if(const auto* w=stream.writers[s]){
        c.lastWriter[s]=w;c.lastBase[s]=c.base;
    }
    c.last=&c.block->records[c.block->count-1];
#if NW_NOJIT_VU1_RECORDS_EBIT
    if(stream.ebit){
        v.ebit=1;
        [[clang::musttail]] return C::endEbit(c,&c.block->records[c.block->count]);
    }
#endif
    [[clang::musttail]] return C::end(c,&c.block->records[c.block->count]);
}
#if NW_NOJIT_VU1_RECORDS_COVERAGE
static void PreparedUpper(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& packet=*static_cast<const Packet*>(r->body);
    c.vu->cycle=c.base+r->cycleOff;c.vu->VIBackupCycles=Age(c,r->age);
    packet.execute(Arithmetic(c),packet);
    [[clang::musttail]] return Next(c,cursor);
}
static void ExactLower(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& a=*static_cast<const Action*>(r->body);
    c.vu->cycle=c.base+r->cycleOff;c.vu->VIBackupCycles=Age(c,r->age);
    c.vu->code=a.lower;a.lowerLeaf();
    [[clang::musttail]] return Next(c,cursor);
}
static void Loi(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    c.vu->VI[REG_I].UL=u32(r->aux);
    [[clang::musttail]] return Next(c,cursor);
}
static void MarkEbit(Context& c,const C::Record* cursor){
    c.vu->ebit=1;
    [[clang::musttail]] return Next(c,cursor);
}
[[gnu::noinline,gnu::cold]] inline void StopPrefix(Context& c,unsigned n,u16 age){
    for(unsigned j=0;j<n;++j){const auto& pair=c.block->records[j];
        if(pair.enqueueFlags&1){c.lastWriter[pair.fmacSlot]=&pair;c.lastBase[pair.fmacSlot]=c.base;}
    }
    if(n){c.last=&c.block->records[n-1];c.vu->cycle=c.base+c.last->issueOffset;}
    c.vu->VIBackupCycles=Age(c,age);c.recordsStopped=true;
    C::finish(c,P::Reason::Budget);
}
static void BudgetCheck(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& pair=*static_cast<const C::Record*>(r->body);
    if(!c.unbounded&&(u64(r->cycleOff)>=c.budget||((pair.enqueueFlags&0x40u)&&pair.issueOffset>=c.budget))){
        const unsigned n=unsigned(&pair-c.block->records.data());
        if(n)c.vu->code=u32(r->aux);
        StopPrefix(c,n,r->age);return;
    }
#if NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Pairs);
#endif
    [[clang::musttail]] return Next(c,cursor);
}
#endif
inline void Enter(C::Context& c,const C::Record* r){
    const auto& stream=*c.block->operationRecords;
    const auto& a=Arithmetic(c);
    u32 key;
#if defined(NW_NOJIT_VU1_KICK_ENTRY_SETTLE) && NW_NOJIT_VU1_KICK_ENTRY_SETTLE && NW_NOJIT_VU1_RECORDS_KICK
    if(stream.issuesKick&&c.vu->xgkickenable)
        _vuXGKICKTransfer(s32((c.base+c.block->records[0].issueOffset-c.vu->xgkicklastcycle)-1),false);
#endif
    if(c.deferredHeaders&&c.deferredControls&&
#if !NW_NOJIT_VU1_RECORDS_COVERAGE
       c.unbounded&&
#endif
       a.admitted&&a.vu==c.vu&&
       PendingKey(*c.vu,key)&&
       key==stream.pendingKey
#if NW_NOJIT_VU1_RECORDS_KICK
       &&!(stream.issuesKick&&c.vu->xgkickenable)
#endif
       ){
#if NW_NOJIT_VU1_RECORDS_FAST
        if(stream.shortFused&&c.unbounded&&!c.vu->xgkickenable){
#if NW_NOJIT_VU1_RECORDS_STATS
            NWVU1RecordsStats::Add(NWVU1RecordsStats::OtherShortFused);
#endif
            c.block=stream.shortFused.get();
            [[clang::musttail]] return c.block->records[0].handler(c,&c.block->records[0]);
        }
#endif
    #if NW_NOJIT_VU1_RECORDS_STATS
        using namespace NWVU1RecordsStats;
        Add(V2);
#if !NW_NOJIT_VU1_RECORDS_COVERAGE
        Add(Pairs,c.block->count);
#if !NW_NOJIT_VU1_RECORDS_KICK
#if NW_NOJIT_VU1_RECORDS_FAST
        if(a.leanReady){
            Add(Records,stream.fast.size());
            for(unsigned i=0;i<KindCount;++i)Add(Kinds+i,stream.fastKindCounts[i]);
        }else
#endif
#if NW_NOJIT_VU1_RECORDS_FAST
        {
#endif
        Add(Records,stream.records.size());
        for(unsigned i=0;i<KindCount;++i)Add(Kinds+i,stream.kindCounts[i]);
#if NW_NOJIT_VU1_RECORDS_FAST
        }
#endif
#endif
#endif
#endif
        c.recordsBackup=c.vu->VIBackupCycles;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        c.recordsStopped=false;
#endif
#if NW_NOJIT_VU1_RECORDS_FAST
        if(a.leanReady){
            RunFast(c);
#if NW_NOJIT_VU1_RECORDS_COVERAGE
            if(c.recordsStopped)return;
#endif
#if NW_NOJIT_VU1_RECORDS_EBIT
            if(
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
                c.block->operationRecords->ebit
#else
                stream.ebit
#endif
                ){[[clang::musttail]] return C::endEbit(c,&c.block->records[c.block->count]);}
#endif
            [[clang::musttail]] return C::end(c,&c.block->records[c.block->count]);
        }
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
        const auto* first=(c.vu->xgkickenable?stream.kickRecords:stream.records).data();
        CountRecord(*first);
        [[clang::musttail]] return first->handler(c,reinterpret_cast<const C::Record*>(first));
#else
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        CountRecord(stream.records[0]);
#endif
        [[clang::musttail]] return stream.records[0].handler(c,reinterpret_cast<const C::Record*>(stream.records.data()));
#endif
    }
#if NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(
#if NW_NOJIT_VU1_RECORDS_KICK
        c.unbounded&&stream.issuesKick&&c.vu->xgkickenable?NWVU1RecordsStats::Kick:
#endif
        !c.unbounded?NWVU1RecordsStats::Bounded:
        (c.vu->fdiv.enable||c.vu->efu.enable)?NWVU1RecordsStats::Pending:
        !(c.deferredHeaders&&c.deferredControls)?NWVU1RecordsStats::OtherEntryHeaders:
        !(a.admitted&&a.vu==c.vu)?NWVU1RecordsStats::OtherEntryArithmetic:NWVU1RecordsStats::OtherEntryKey);
#endif
    [[clang::musttail]] return stream.fallback(c,r);
}
inline bool SamePacket(const Packet& a,const Packet& b){
    return a.execute==b.execute&&a.legacy==b.legacy&&a.originalCode==b.originalCode&&
        a.fs==b.fs&&a.ft==b.ft&&a.fd==b.fd&&a.guestMask==b.guestMask&&
        a.op==b.op&&a.destination==b.destination&&a.broadcast==b.broadcast&&
        a.operandOffset==b.operandOffset&&a.destinationOffset==b.destinationOffset;
}
inline Handler SelectUpper(const Action& a){
    Packet fresh{};
    if(!a.hasArithmetic||!A::Prepare(a.upper,a.upperLeaf,fresh)||!SamePacket(a.arithmetic,fresh))return nullptr;
    const auto& p=a.arithmetic;
#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB && NW_NOJIT_VU1_RECORDS_COVERAGE
    if((p.op==Op::Add||p.op==Op::Subtract)&&NWVU1NormalExactAddSub())return PreparedUpper;
#endif
#define NW_REC_UPPER(O,M) if(p.op==Op::O&&p.guestMask==M)return p.broadcast==Broadcast::None? \
    (p.destinationOffset==0xffffu?Upper<Op::O,M,false,true>:Upper<Op::O,M,false,false>): \
    (p.destinationOffset==0xffffu?Upper<Op::O,M,true,true>:Upper<Op::O,M,true,false>);
#define NW_REC_MASKS(O) NW_REC_UPPER(O,15) NW_REC_UPPER(O,14) NW_REC_UPPER(O,7) NW_REC_UPPER(O,1) NW_REC_MORE_MASKS(NW_REC_UPPER,O)
    NW_REC_MASKS(Add) NW_REC_MASKS(Subtract) NW_REC_MASKS(Multiply) NW_REC_MASKS(Madd) NW_REC_MASKS(Msub)
#undef NW_REC_MASKS
#undef NW_REC_UPPER
#if NW_NOJIT_VU1_UPPER_MISC_PACKETS
#if defined(NW_NOJIT_VU1_CROSS_VF0) && NW_NOJIT_VU1_CROSS_VF0 && NW_NOJIT_VU1_RECORDS_COVERAGE
    if(!p.fd&&p.op>=Op::Max&&p.op!=Op::Clip)return nullptr;
#else
    if(!p.fd&&p.op!=Op::Clip)return nullptr;
#endif
#define NW_REC_MISC(O,M) if(p.op==Op::O&&p.guestMask==M)return p.broadcast==Broadcast::None?Misc<Op::O,M,false>:Misc<Op::O,M,true>;
#if defined(NW_NOJIT_VU1_MISC_LEAN) && NW_NOJIT_VU1_MISC_LEAN
#define NW_REC_MASKS(O) NW_REC_MISC(O,15) NW_REC_MISC(O,14) NW_REC_MISC(O,7) NW_REC_MISC(O,1) NW_VU1_MISC_MORE_MASKS(NW_REC_MISC,O)
#else
#define NW_REC_MASKS(O) NW_REC_MISC(O,15) NW_REC_MISC(O,14) NW_REC_MISC(O,7) NW_REC_MISC(O,1)
#endif
    NW_REC_MASKS(Max) NW_REC_MASKS(Mini) NW_REC_MASKS(Ftoi0) NW_REC_MASKS(Ftoi4)
    NW_REC_MASKS(Ftoi12) NW_REC_MASKS(Ftoi15) NW_REC_MASKS(Itof0) NW_REC_MASKS(Itof4)
    NW_REC_MASKS(Itof12) NW_REC_MASKS(Itof15) NW_REC_MASKS(Abs) NW_REC_MASKS(Clip)
#undef NW_REC_MASKS
#undef NW_REC_MISC
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    return PreparedUpper;
#endif
    return nullptr;
}
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
#define NW_RFL_V1
#include "NWVU1RecordsFlagLowers.h"
#undef NW_RFL_V1
#endif
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_RC2_V1
#include "NWVU1RecordsCover2.h"
#undef NW_RC2_V1
#endif
inline Handler SelectLower(const Action& a,bool& backup){
    backup=false;if(a.lowerNop)return nullptr;
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
    if(SelectFlagLower(a.lowerLeaf,a.lower)!=FlagLower::None){
        backup=NWVU1GetVIBackupLeaf(a.lowerLeaf,a.lower).reg!=0;
        return FlagLowerExact;
    }
#endif
    const auto s=NWVU1FusedLower::Select(a.lowerLeaf,a.lower);
    if(!s.backup)return nullptr;
    backup=NWVU1GetVIBackupLeaf(a.lowerLeaf,a.lower).reg!=0;
#define NW_REC_LOWER(K) case LK::K:return backup?Lower<LK::K,true>:Lower<LK::K,false>;
    switch(s.kind){
    NW_REC_LOWER(LQ) NW_REC_LOWER(LQI) NW_REC_LOWER(SQ) NW_REC_LOWER(SQI)
    NW_REC_LOWER(IADDIU) NW_REC_LOWER(IADDI) NW_REC_LOWER(IADD) NW_REC_LOWER(ISUB)
    NW_REC_LOWER(IAND) NW_REC_LOWER(IOR) NW_REC_LOWER(ISUBIU) NW_REC_LOWER(MTIR)
    NW_REC_LOWER(MFIR) NW_REC_LOWER(ILW) NW_REC_LOWER(ILWR) NW_REC_LOWER(ISW) NW_REC_LOWER(ISWR)
    default:break;
    }
#undef NW_REC_LOWER
    const auto e=SelectExtra(a.lowerLeaf,a.lower);
    if(e==Extra::LQ)return LowerExtra<Extra::LQ>;
    if(e==Extra::SQ)return LowerExtra<Extra::SQ>;
#define NW_REC_MOVE(M) case M:return e==Extra::Move?LowerExtra<Extra::Move,M>:e==Extra::Rotate?LowerExtra<Extra::Rotate,M>:LowerExtra<Extra::Mfp,M>;
    if(e==Extra::Move||e==Extra::Rotate||e==Extra::Mfp)switch((a.lower>>21)&15){
        NW_REC_MOVE(0) NW_REC_MOVE(1) NW_REC_MOVE(2) NW_REC_MOVE(3)
        NW_REC_MOVE(4) NW_REC_MOVE(5) NW_REC_MOVE(6) NW_REC_MOVE(7)
        NW_REC_MOVE(8) NW_REC_MOVE(9) NW_REC_MOVE(10) NW_REC_MOVE(11)
        NW_REC_MOVE(12) NW_REC_MOVE(13) NW_REC_MOVE(14) NW_REC_MOVE(15)
    }
#undef NW_REC_MOVE
#if NW_NOJIT_VU1_RECORDS_COVER2
    if(SelectCover2(a.lowerLeaf,a.lower)!=Cover2::None)return Cover2Exact;
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    if(IsCoverageLeaf(a.lowerLeaf,a.lower))return ExactLower;
#endif
    return nullptr;
}
#if NW_NOJIT_VU1_RECORDS_COVER3
#define NW_RC3_V1
#include "NWVU1RecordsCover3.h"
#undef NW_RC3_V1
#endif
#if NW_NOJIT_VU1_RECORDS_FAST
#include "NWVU1RecordsFast.inl"
#endif
#if NW_NOJIT_VU1_RECORDS_COVER2
inline bool EarlyCover2(const Action& a){
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
    switch(SelectCover2(a.lowerLeaf,a.lower)){
    case Cover2::LQ:case Cover2::SQ:case Cover2::RINIT:case Cover2::RGET:case Cover2::RNEXT:case Cover2::RXOR:case Cover2::Nop:return true;
    default:return false;
    }
#else
    (void)a;return false;
#endif
}
#endif
inline bool EarlyMemory(Handler upper){
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
    const auto& table=BindLUT::Table();
    const auto it=table.find(reinterpret_cast<std::uintptr_t>(upper));
    return it!=table.end()&&it->second.kind==BindLUT::Kind::Misc;
#else
    (void)upper;return false;
#endif
}
inline std::unique_ptr<Stream> Prepare(const P::Plan& plan,C::Block& block,
    const std::array<Action,P::MaxPairs>& actions,const VURegs& input,bool keepPending=false
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    ,bool liveness=true
#endif
    ){
#if NW_NOJIT_VU1_RECORDS_STATS
    using namespace NWVU1RecordsStats;
    block.recordsReason=Other;
    const auto refuse=[&](unsigned reason)->std::unique_ptr<Stream>{block.recordsReason=reason;return {};};
#define NW_REC_REFUSE(reason) refuse(reason)
#else
#define NW_REC_REFUSE(reason) {}
#endif
    if(!block.ownedHeaders||!block.ownedControls||!block.count)return NW_REC_REFUSE(NWVU1RecordsStats::OtherOwned);
#if NW_NOJIT_VU1_RECORDS_STATS && !NW_NOJIT_VU1_RECORDS_KICK
    if(input.xgkickenable||(plan.entry.words[0]&P::KickFlight))return NW_REC_REFUSE(Kick);
    for(unsigned i=0;i<block.count;++i)
        if(plan.pairs[i].lower.pipe==VUPIPE_XGKICK)return NW_REC_REFUSE(Kick);
#endif
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK
#if NW_NOJIT_VU1_RECORDS_EBIT
    if(block.tailSpecial){
        if(block.count<2||block.ebitPair+2u!=block.count||
           block.records[block.count].handler!=C::endEbit||
           !(actions[block.ebitPair].upper&0x40000000u))return NW_REC_REFUSE(Ebit);
    }
#else
    if(block.tailSpecial)return NW_REC_REFUSE(Ebit);
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_EBIT
#if !NW_NOJIT_VU1_RECORDS_KICK
    if(input.xgkickenable||(plan.entry.words[0]&P::KickFlight))return NW_REC_REFUSE(Kick);
#endif
    for(unsigned i=0;i<block.count;++i){
#if !NW_NOJIT_VU1_RECORDS_KICK
        if(plan.pairs[i].lower.pipe==VUPIPE_XGKICK)return NW_REC_REFUSE(Kick);
#endif
        if(actions[i].upper&0x40000000u){
            if(i+2!=block.count||!block.tailSpecial||block.ebitPair!=i||
               (actions[i+1].upper&0x58000000u))return NW_REC_REFUSE(Ebit);
            for(unsigned j=0;j<block.count;++j)if(plan.pairs[j].lower.pipe==VUPIPE_BRANCH)return NW_REC_REFUSE(BranchDelay);
        }
    }
#endif
    std::array<Handler,P::MaxPairs> uppers{},lowers{};
    std::array<bool,P::MaxPairs> backups{};
    std::array<BranchKind,P::MaxPairs> branches{};
    std::array<PipeKind,P::MaxPairs> pipes{};
    constexpr u32 flags=(1u<<REG_STATUS_FLAG)|(1u<<REG_MAC_FLAG)|(1u<<REG_CLIP_FLAG);
    for(unsigned i=0;i<block.count;++i){
        const auto& a=actions[i];const auto& p=plan.pairs[i];
        if((a.upperNop&&a.hasArithmetic)||
#if NW_NOJIT_VU1_RECORDS_COVERAGE
           (!a.simple&&!a.immediate
#if NW_NOJIT_VU1_RECORDS_COVER3
            &&!PairConflict(a)
#endif
           )||
#else
           !a.simple||a.immediate||
#endif
           #if !NW_NOJIT_VU1_RECORDS_COVER3
           a.saveVF||a.saveClip||a.discardLower||
#endif
           (a.upper&
#if NW_NOJIT_VU1_RECORDS_EBIT
#if NW_NOJIT_VU1_RECORDS_COVERAGE
           0x1e000000u
#else
           0x9e000000u
#endif
#else
#if NW_NOJIT_VU1_RECORDS_COVERAGE
           0x5e000000u
#else
           0xde000000u
#endif
#endif
           )||
           (
#if NW_NOJIT_VU1_RECORDS_COVERAGE
           false
#else
           (p.lower.VIread|p.lower.VIwrite)&flags
#endif
           ))return NW_REC_REFUSE(
               (p.lower.VIread|p.lower.VIwrite)&flags?NWVU1RecordsStats::Lower+((a.lower>>25)&127u):
               (a.upperNop&&a.hasArithmetic)?NWVU1RecordsStats::OtherUpperNop:
#if NW_NOJIT_VU1_RECORDS_COVERAGE
               (!a.simple&&!a.immediate
#if NW_NOJIT_VU1_RECORDS_COVER3
                &&!PairConflict(a)
#endif
               )?NWVU1RecordsStats::OtherSimple:
#else
               (!a.simple||a.immediate)?NWVU1RecordsStats::OtherSimple:
#endif
#if !NW_NOJIT_VU1_RECORDS_COVER3
               a.saveVF?NWVU1RecordsStats::OtherSaveVF:
               a.saveClip?NWVU1RecordsStats::OtherSaveClip:
               a.discardLower?NWVU1RecordsStats::OtherDiscard:
#endif
               NWVU1RecordsStats::OtherUpperBits);
        #if NW_NOJIT_VU1_RECORDS_COVER3
#if defined(NW_NOJIT_VU1_CONFLICT_PIPES) && NW_NOJIT_VU1_CONFLICT_PIPES
        if(PairConflict(a)&&(a.immediate||p.lower.pipe==VUPIPE_BRANCH||p.lower.pipe==VUPIPE_XGKICK))
            return NW_REC_REFUSE(NWVU1RecordsStats::OtherConflict);
#else
        if(PairConflict(a)&&(a.immediate||p.lower.pipe==VUPIPE_BRANCH||
           p.lower.pipe==VUPIPE_FDIV||p.lower.pipe==VUPIPE_EFU||p.lower.pipe==VUPIPE_XGKICK))return NW_REC_REFUSE(NWVU1RecordsStats::OtherConflict);
#endif
#endif
        if(!a.upperNop&&!(uppers[i]=SelectUpper(a)))return NW_REC_REFUSE(NWVU1RecordsStats::Upper+std::min(63u,unsigned(a.hasArithmetic?a.arithmetic.op:Op(63))));
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(a.immediate)continue;
#endif
        if(p.lower.pipe==VUPIPE_BRANCH){
            branches[i]=SelectBranch(a.lowerLeaf);
            if(i+2!=block.count||plan.pairs[i+1].lower.pipe==VUPIPE_BRANCH||a.lowerNop||
               branches[i]==BranchKind::None)return NW_REC_REFUSE(BranchDelay);
            lowers[i]=SelectBranchRecord(branches[i]);
        }else if(p.lower.pipe==VUPIPE_FDIV||p.lower.pipe==VUPIPE_EFU){
            pipes[i]=SelectPipe(a.lowerLeaf);
            const bool q=p.lower.pipe==VUPIPE_FDIV;
            const bool issue=(p.lower.VIwrite&(1u<<(q?REG_Q:REG_P)))!=0;
            if(a.lowerNop||pipes[i]!=(q?(issue?PipeKind::Q:PipeKind::WaitQ):(issue?PipeKind::P:PipeKind::WaitP))||
               (issue&&(!p.lower.cycles||p.lower.cycles>255)))return NW_REC_REFUSE(NWVU1RecordsStats::Lower+((a.lower>>25)&127u));
#if NW_NOJIT_VU1_RECORDS_KICK
        }else if(p.lower.pipe==VUPIPE_XGKICK){
            if(a.lowerNop||!IsKick(a.lowerLeaf))return NW_REC_REFUSE(Kick);
            lowers[i]=KickLeaf;
#endif
        }else if(!a.lowerNop&&!(lowers[i]=SelectLower(a,backups[i])))return NW_REC_REFUSE(NWVU1RecordsStats::Lower+((a.lower>>25)&127u));
    }
    #if NW_NOJIT_VU1_RECORDS_COVER3
    for(unsigned i=0;i<block.count;++i)if(PairConflict(actions[i])&&actions[i].discardLower)backups[i]=false;
#endif
    auto out=std::make_unique<Stream>();out->fallback=block.records[0].handler;
#if NW_NOJIT_VU1_RECORDS_EBIT
    out->ebit=block.tailSpecial;
#endif
    if(keepPending&&!PendingKey(input,out->pendingKey))return NW_REC_REFUSE(Pending);
#if NW_NOJIT_VU1_RECORDS_KICK
    for(unsigned i=0;i<block.count;++i)out->issuesKick|=plan.pairs[i].lower.pipe==VUPIPE_XGKICK;
    out->records.reserve(block.count*6+17);
#else
    out->records.reserve(block.count*5+17);
#endif
    struct Publication {unsigned record;int writer;bool omit=false;bool omitUnbounded=false;};
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
    int chain=-1;
#endif
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2
    bool chainClip=false;
#endif
    std::vector<Publication> pubs;
    std::array<int,4> writer{-1,-1,-1,-1};
    std::array<int,P::MaxPairs> captureIndex{};captureIndex.fill(-1);
    int candidate=-1;u16 age=256;
    struct Timing {bool active;u64 start;u32 cycles;};
    Timing q{keepPending&&bool(input.fdiv.enable),input.fdiv.sCycle,input.fdiv.Cycle};
    Timing p{keepPending&&bool(input.efu.enable),input.efu.sCycle,input.efu.Cycle};
    const auto emit=[&](Handler h,const void* body,u32 off,u16 ag,u8 slot,u64 aux){
        out->records.push_back({h,body,off,ag,slot,0,aux});
    };
    for(unsigned i=0;i<block.count;++i){
        const auto& r=block.records[i];const auto& a=actions[i];const auto& step=plan.steps[i];
        const u64 cycle=input.cycle+r.issueOffset;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        #if NW_NOJIT_VU1_RECORDS_COVER3
        const u32 previousCode=i?((actions[i-1].immediate||actions[i-1].discardLower)?actions[i-1].upper:actions[i-1].lower):0;
#else
        const u32 previousCode=i?(actions[i-1].immediate?actions[i-1].upper:actions[i-1].lower):0;
#endif
        emit(BudgetCheck,&r,i?block.records[i-1].issueOffset:0,age,0,previousCode);
        candidate=-1;
#endif
        const bool qKind=pipes[i]==PipeKind::Q||pipes[i]==PipeKind::WaitQ;
        const bool pKind=pipes[i]==PipeKind::P||pipes[i]==PipeKind::WaitP;
        if((qKind&&q.active)||(pKind&&p.active)){
            if(!(r.mathIndex&NW_VU1_STALL_BIT))return NW_REC_REFUSE(Pending);
            if(pKind){if(!p.cycles)return NW_REC_REFUSE(NWVU1RecordsStats::OtherZeroP);--p.cycles;emit(EfuAdjust,nullptr,0,0,0,0);}
        }
#if NW_NOJIT_VU1_RECORDS_KICK
        const u16 checkpointAge=age;
#endif
        age=u16((age&256u)|std::min(255u,unsigned(age&255u)+r.backupDelta));
        for(unsigned n=0;n<step.retireCount;++n){
            const unsigned slot=(r.firstRetire+n)&3u,kind=(r.mathIndex>>(NW_VU1_PAIR_BITS+2*n))&3u;
            const int w=writer[slot];
            const bool normal=w>=0&&actions[w].hasArithmetic&&unsigned(actions[w].arithmetic.op)<=unsigned(Op::Msub)&&!kind;
            if(normal){if(candidate>=0)pubs[candidate].omit=true;candidate=int(pubs.size());}
            else candidate=-1;
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2
            if(chain>=0&&(!chainClip||(kind&1u)))pubs[chain].omitUnbounded=true;
#if defined(NW_NOJIT_VU1_PUBLISH_CHAIN_ENTRY) && NW_NOJIT_VU1_PUBLISH_CHAIN_ENTRY
            if(kind<2u){chain=int(pubs.size());chainClip=kind&1u;}
#else
            if(w>=0&&kind<2u){chain=int(pubs.size());chainClip=kind&1u;}
#endif
            else chain=-1;
#elif defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
            if(normal){if(chain>=0)pubs[chain].omitUnbounded=true;chain=int(pubs.size());}
            else chain=-1;
#endif
            pubs.push_back({unsigned(out->records.size()),w});++out->publishes;
            const Handler h=kind==0?Publish<0>:kind==1?Publish<1>:kind==2?Publish<2>:Publish<3>;
            emit(h,nullptr,0,0,u8(slot),0);
        }
        if(q.active&&cycle-q.start>=q.cycles){
            candidate=-1;q.active=false;++out->qRetires;emit(RetirePipe<false>,nullptr,0,0,0,0);
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2
#elif defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
            chain=-1;
#endif
        }
        if(p.active&&cycle-p.start>=p.cycles){
            p.active=false;++out->pRetires;emit(RetirePipe<true>,nullptr,0,0,0,0);
        }
#if NW_NOJIT_VU1_RECORDS_KICK
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
        if(KickSyncPair(a))
#endif
        {
            emit(KickCheckpoint,nullptr,r.issueOffset,checkpointAge,0,0);
            candidate=-1;
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN && \
    !(defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2)
            chain=-1;
#endif
        }
#endif
#if defined(NW_NOJIT_VU1_RECORDS_EARLY_CAPTURE) && NW_NOJIT_VU1_RECORDS_EARLY_CAPTURE
        bool earlyCapture=false;
#endif
#if NW_NOJIT_VU1_RECORDS_COVER3
        if(PairConflict(a))emit(ConflictPair,&a,r.issueOffset,age,0,0);
        else {
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(uppers[i])emit(uppers[i],&a.arithmetic,r.issueOffset,age,0,0);
#if defined(NW_NOJIT_VU1_RECORDS_EARLY_CAPTURE) && NW_NOJIT_VU1_RECORDS_EARLY_CAPTURE
        earlyCapture=step.enqueueFmac&&uppers[i]&&!a.immediate&&
            !(pipes[i]==PipeKind::Q||pipes[i]==PipeKind::P)&&
            (!lowers[i]||(lowers[i]!=FlagLowerExact&&lowers[i]!=ExactLower
#if NW_NOJIT_VU1_RECORDS_COVER2
             &&(lowers[i]!=Cover2Exact||EarlyCover2(a))
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
             &&lowers[i]!=KickLeaf
#endif
             &&((lowers[i]!=Lower<LK::LQ,false>&&lowers[i]!=Lower<LK::SQ,false>)||EarlyMemory(uppers[i]))));
        if(earlyCapture){
            writer[r.fmacSlot]=int(i);out->writers[r.fmacSlot]=&r;
            captureIndex[i]=int(out->records.size());++out->captures;
            emit(Capture,nullptr,0,0,r.fmacSlot,0);
        }
#endif
        if(a.immediate)emit(Loi,nullptr,0,0,0,a.lower);
#elif NW_NOJIT_VU1_RECORDS_FAST
        if(uppers[i])emit(uppers[i],&a.arithmetic,r.issueOffset,age,0,0);
#else
        if(uppers[i])emit(uppers[i],&a.arithmetic,0,0,0,0);
#endif
        if(lowers[i])emit(lowers[i],
#if NW_NOJIT_VU1_RECORDS_COVER2
            lowers[i]==Cover2Exact?static_cast<const void*>(&a):
#endif
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
            lowers[i]==FlagLowerExact?static_cast<const void*>(&a):
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
            lowers[i]==KickLeaf?static_cast<const void*>(&a):
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
            lowers[i]==ExactLower?static_cast<const void*>(&a):
#endif
            branches[i]!=BranchKind::None?&r:nullptr,r.issueOffset,age,0,a.lower);
        #if NW_NOJIT_VU1_RECORDS_COVER3
        }
#endif
        if(branches[i]!=BranchKind::None)out->branch=true;
        const bool issue=pipes[i]==PipeKind::Q||pipes[i]==PipeKind::P;
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
        if(issue||(lowers[i]&&branches[i]==BranchKind::None&&(lowers[i]==FlagLowerExact
#if NW_NOJIT_VU1_RECORDS_COVER2
           ||lowers[i]==Cover2Exact
#endif
           ||lowers[i]==ExactLower
#if NW_NOJIT_VU1_RECORDS_KICK
           ||lowers[i]==KickLeaf
#endif
           ))
#if NW_NOJIT_VU1_RECORDS_COVER3
           ||PairConflict(a)
#endif
           ){
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN2
            bool reads=!issue
#if NW_NOJIT_VU1_RECORDS_KICK
                &&lowers[i]!=KickLeaf
#endif
                ;
            if(!issue&&lowers[i]==FlagLowerExact){
                const auto f=SelectFlagLower(a.lowerLeaf,a.lower);
                reads=!(f==FlagLower::FSSET||f==FlagLower::LQI||f==FlagLower::SQI||f==FlagLower::LQD||f==FlagLower::SQD);
            }
#if NW_NOJIT_VU1_RECORDS_COVER2
            else if(!issue&&lowers[i]==Cover2Exact)reads=SelectCover2(a.lowerLeaf,a.lower)==Cover2::External;
#endif
#if NW_NOJIT_VU1_RECORDS_COVER3
            if(PairConflict(a))reads=true;
#endif
            if(reads)
#endif
            chain=-1;
        }
#endif
#if defined(NW_NOJIT_VU1_CONFLICT_PIPES) && NW_NOJIT_VU1_CONFLICT_PIPES && NW_NOJIT_VU1_RECORDS_COVER3
        if(issue&&PairConflict(a))++out->issues;
        else
#endif
        if(issue){emit(qKind?PipeLeaf<false>:PipeLeaf<true>,&a,r.issueOffset,0,0,0);++out->issues;}
        else if(qKind||pKind)++out->waits;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(a.immediate){}else
#endif
        if(backups[i])age=0;
#if defined(NW_NOJIT_VU1_RECORDS_EARLY_CAPTURE) && NW_NOJIT_VU1_RECORDS_EARLY_CAPTURE
        if(step.enqueueFmac&&!earlyCapture){
#else
        if(step.enqueueFmac){
#endif
            writer[r.fmacSlot]=int(i);out->writers[r.fmacSlot]=&r;
            captureIndex[i]=int(out->records.size());++out->captures;
            emit(Capture,
#if NW_NOJIT_VU1_RECORDS_LIVENESS
                &r,
#else
                nullptr,
#endif
                0,0,r.fmacSlot,0);
        }
        if(step.enqueueIalu)emit(Ialu,&r,r.issueOffset,0,u8((r.enqueueFlags>>2)&3u),0);
        if(issue){
            auto& timing=qKind?q:p;timing={true,cycle,u32(r.ialuCycle)};
            emit(qKind?IssuePipe<false>:IssuePipe<true>,nullptr,r.issueOffset,0,0,r.ialuCycle);
        }
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(a.upper&0x40000000u)emit(MarkEbit,nullptr,0,0,0,0);
#endif
    }
    std::vector<bool> dead(out->records.size());std::array<bool,P::MaxPairs> used{};
    for(const auto& pub:pubs){if(pub.omit){dead[pub.record]=true;++out->deadPublishes;}
        else if(pub.writer>=0)used[pub.writer]=true;}
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
    for(const auto& pub:pubs)if(pub.omitUnbounded&&!pub.omit){
        auto& h=out->records[pub.record].handler;
        h=h==Publish<0>?PublishSoft<0>:h==Publish<1>?PublishSoft<1>:h==Publish<2>?PublishSoft<2>:PublishSoft<3>;
    }
#endif
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    for(const auto& pub:pubs)if((pub.omit||pub.omitUnbounded)&&pub.writer>=0){
        const int w=pub.writer,index=captureIndex[w];
        if(index>=0&&writer[block.records[w].fmacSlot]!=w&&out->records[index].handler==Capture)
            out->records[index].handler=CaptureSoft;
    }
#endif
    for(unsigned i=0;i<block.count;++i)if(captureIndex[i]>=0&&!used[i]&&
        writer[block.records[i].fmacSlot]!=int(i)
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        &&false
#endif
        ){
        dead[captureIndex[i]]=true;++out->deadCaptures;
    }
    unsigned k=0;for(unsigned i=0;i<out->records.size();++i)if(!dead[i])out->records[k++]=out->records[i];
    out->records.resize(k);out->finalAge=age;
    const auto& last=block.records[block.count-1];
#if defined(NW_NOJIT_VU1_EXIT_DESC) && NW_NOJIT_VU1_EXIT_DESC
    out->exitFallPC=last.bytePC+8;out->exitIssue=last.issueOffset;out->exitAfterID=last.afterID;
#endif
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    if(last.issueOffset<=~u64(0)-input.cycle){
        VURegs pending=input;pending.cycle=input.cycle+last.issueOffset;
        pending.fdiv.enable=q.active;pending.fdiv.sCycle=q.start;pending.fdiv.Cycle=q.cycles;
        pending.efu.enable=p.active;pending.efu.sCycle=p.start;pending.efu.Cycle=p.cycles;
        out->exitKeyValid=PendingKey(pending,out->exitPendingKey);
    }
#endif
    emit(Terminal,nullptr,last.issueOffset,0,0,
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        #if NW_NOJIT_VU1_RECORDS_COVER3
        (actions[block.count-1].immediate||actions[block.count-1].discardLower)?actions[block.count-1].upper:
#else
        actions[block.count-1].immediate?actions[block.count-1].upper:
#endif
#endif
        actions[block.count-1].lower);
#if NW_NOJIT_VU1_RECORDS_STATS
#if NW_NOJIT_VU1_RECORDS_COVERAGE || NW_NOJIT_VU1_RECORDS_FAST || NW_NOJIT_VU1_RECORDS_KICK
    for(auto& r:out->records){
#else
    for(const auto& r:out->records){
#endif
        unsigned k=LowerOp;
        if(r.handler==Terminal)k=NWVU1RecordsStats::Terminal;
        else if(r.handler==Capture)k=NWVU1RecordsStats::Capture;
        else if(r.handler==Ialu)k=NWVU1RecordsStats::Ialu;
        else if(r.handler==Publish<0>||r.handler==Publish<1>||r.handler==Publish<2>||r.handler==Publish<3>)k=NWVU1RecordsStats::Publish;
        else if(r.handler==RetirePipe<false>)k=RetireQ;
        else if(r.handler==RetirePipe<true>)k=RetireP;
        else if(r.handler==PipeLeaf<false>)k=LeafQ;
        else if(r.handler==PipeLeaf<true>)k=LeafP;
        else if(r.handler==IssuePipe<false>)k=IssueQ;
        else if(r.handler==IssuePipe<true>)k=IssueP;
        else if(r.handler==EfuAdjust)k=NWVU1RecordsStats::EfuAdjust;
#if NW_NOJIT_VU1_RECORDS_KICK
        else if(r.handler==KickCheckpoint)k=NWVU1RecordsStats::KickCheckpoint;
        else if(r.handler==KickLeaf)k=KickIssueOp;
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        else if(r.handler==BudgetCheck)k=NWVU1RecordsStats::BudgetCheck;
        else if(r.handler==PreparedUpper)k=PreparedUpperOp;
        else if(r.handler==ExactLower)k=ExactLowerOp;
        else if(r.handler==Loi)k=NWVU1RecordsStats::Loi;
        else if(r.handler==MarkEbit)k=NWVU1RecordsStats::MarkEbit;
#endif
        else {
            for(unsigned i=0;i<block.count;++i){
                if(uppers[i]&&r.handler==uppers[i]){k=UpperOp;break;}
                if(branches[i]!=BranchKind::None&&r.handler==lowers[i]){k=NWVU1RecordsStats::Branch;break;}
            }
        }
        ++out->kindCounts[k];
#if NW_NOJIT_VU1_RECORDS_COVERAGE || NW_NOJIT_VU1_RECORDS_FAST || NW_NOJIT_VU1_RECORDS_KICK
        r.reserved=u8(k);
#endif
    }
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
    out->kickRecords=std::move(out->records);
    std::vector<unsigned> idleIndex(out->kickRecords.size()+1);
    for(unsigned i=0;i<out->kickRecords.size();++i){
        idleIndex[i]=unsigned(out->records.size());
        auto r=out->kickRecords[i];
        if(r.handler!=KickCheckpoint){
            if(r.handler==KickLeaf)r.aux=i+1;
            out->records.push_back(r);
        }
    }
    idleIndex.back()=unsigned(out->records.size());
    for(unsigned i=0;i<out->kickRecords.size();++i){
        auto& r=out->kickRecords[i];
        if(r.handler==KickCheckpoint)r.aux=idleIndex[i+1];
        if(r.handler==KickLeaf)r.aux=i+1;
    }
#if NW_NOJIT_VU1_RECORDS_FAST
    std::vector<unsigned> idleFast,flightFast,idleBounded,flightBounded;
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    std::vector<u8> idleEntries(out->records.size()+1),flightEntries(out->kickRecords.size()+1);
    for(unsigned i=0;i<out->kickRecords.size();++i){
        if(out->kickRecords[i].handler==KickCheckpoint)idleEntries[idleIndex[i+1]]=1;
        if(out->kickRecords[i].handler==KickLeaf)flightEntries[i+1]=1;
    }
#define NW_REC_ENTRIES(E) ,&E
#else
#define NW_REC_ENTRIES(E)
#endif
    if(!BuildFast(*out,&idleFast,&idleBounded
#if NW_NOJIT_VU1_RECORDS_LIVENESS
        ,liveness
#endif
        NW_REC_ENTRIES(idleEntries)
    ))return NW_REC_REFUSE(NWVU1RecordsStats::OtherFastBind);
    Stream flight;flight.records=out->kickRecords;
#if defined(NW_NOJIT_VU1_EXIT_AGE_STATIC) && NW_NOJIT_VU1_EXIT_AGE_STATIC
    flight.finalAge=out->finalAge;
#endif
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    flight.writers=out->writers;flight.branch=out->branch;
    flight.exitKeyValid=out->exitKeyValid;flight.exitPendingKey=out->exitPendingKey;
#if NW_NOJIT_VU1_RECORDS_EBIT
    flight.ebit=out->ebit;
#endif
#endif
    if(!BuildFast(flight,&flightFast,&flightBounded
#if NW_NOJIT_VU1_RECORDS_LIVENESS
        ,liveness
#endif
        NW_REC_ENTRIES(flightEntries)
    ))return NW_REC_REFUSE(NWVU1RecordsStats::OtherFastBind);
#undef NW_REC_ENTRIES
    const auto link=[&](auto& idle,auto& active,const auto& idleMap,const auto& activeMap){
        for(auto& r:idle)if(r.handler==Fast::KickLeaf)r.bytePC=activeMap[r.bytePC];
        for(auto& r:active){
            if(r.handler==Fast::KickCheckpoint)r.bytePC=idleMap[r.bytePC];
            else if(r.handler==Fast::KickLeaf)r.bytePC=activeMap[r.bytePC];
        }
    };
    link(out->fast,flight.fast,idleFast,flightFast);
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
    {
        std::vector<u8> targets(out->fast.size());
        for(const auto& r:flight.fast)if(r.handler==Fast::KickCheckpoint&&r.bytePC<targets.size())targets[r.bytePC]=1;
        AdmitPlan::Apply(*out,targets);
    }
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    for(auto& r:flight.fast)if(r.ialuCycle&&r.handler!=Fast::Ialu)r.ialuCycle+=u32(out->headers.size());
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    out->kickIaluFolded=flight.ialuFolded;
#endif
#endif
    out->kickFast=std::move(flight.fast);
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    for(auto& h:flight.headers)out->headers.push_back(std::move(h));
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    link(out->fastBounded,flight.fastBounded,idleBounded,flightBounded);
    out->kickFastBounded=std::move(flight.fastBounded);
#endif
#endif
#elif NW_NOJIT_VU1_RECORDS_FAST
    if(!BuildFast(*out
#if NW_NOJIT_VU1_RECORDS_LIVENESS
        ,nullptr,nullptr,liveness
#endif
    ))return NW_REC_REFUSE(NWVU1RecordsStats::OtherFastBind);
#endif
    block.operationRecords=out.get();block.records[0].handler=Enter;
    return out;
#undef NW_REC_REFUSE
}
#if NW_NOJIT_VU1_RECORDS_FAST
template<auto Provider>
inline std::unique_ptr<Stream> PrepareWithFused(const P::Plan& plan,C::Block& block,
    const std::array<Action,P::MaxPairs>& actions,const VURegs& input,bool keepPending=false
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    ,bool liveness=true
#endif
    ){
    auto out=Prepare(plan,block,actions,input,keepPending
#if NW_NOJIT_VU1_RECORDS_LIVENESS
        ,liveness
#endif
    );
    if(!out||block.count>4||block.tailSpecial)return out;
#if NW_NOJIT_VU1_RECORDS_KICK
    if(out->issuesKick)return out;
#endif
    for(unsigned i=0;i<block.count;++i)
        if(!actions[i].simple||actions[i].immediate||!actions[i].hasArithmetic||
           unsigned(actions[i].arithmetic.op)>unsigned(Op::Msub))return out;
    auto fused=std::make_unique<C::Block>(block);
    auto copied=std::make_unique<std::array<Action,P::MaxPairs>>(actions);
    fused->operationRecords=nullptr;
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    fused->viBackupVariant=nullptr;
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    fused->staticVariant=nullptr;
#endif
    for(unsigned i=0;i<block.count;++i){
        auto& r=fused->records[i];r.action=&(*copied)[i];
        const unsigned retired=plan.steps[i].retireCount,mode=r.enqueueFlags&3u;
#define NW_RS_CASE(N) case N:r.handler=C::select<N,Provider,true,true>(mode);break;
        switch(retired){NW_RS_CASE(0) NW_RS_CASE(1) NW_RS_CASE(2) NW_RS_CASE(3) NW_RS_CASE(4)}
#undef NW_RS_CASE
        if(!(r.enqueueFlags&0xf0)&&!(r.mathIndex&NW_VU1_FLOW_BITS_RAW))
            r.handler=C::selectSimple<Provider>(retired,mode,(r.mathIndex>>NW_VU1_PAIR_BITS)&3u);
    }
#if NW_NOJIT_VU1_BLOCK_END_HANDLER
    NWVU1CachedBlockEnd::Bind(plan,*fused,*copied);
#endif
    NWVU1FusedPairs::Bind<Provider>(plan,*fused,*copied);
#if defined(NW_NOJIT_VU1_FUSED_BRANCH) && NW_NOJIT_VU1_FUSED_BRANCH
    NWVU1FusedBranch::Bind<Provider>(plan,*fused,*copied);
#endif
#if defined(NW_NOJIT_VU1_FUSED_FDIV) && NW_NOJIT_VU1_FUSED_FDIV
    NWVU1FusedFdiv::Bind<Provider>(plan,*fused,*copied);
#endif
    out->shortActions.assign(copied->begin(),copied->begin()+block.count);
    for(unsigned i=0;i<block.count;++i)fused->records[i].action=&out->shortActions[i];
    out->shortFused=std::move(fused);
    return out;
}
#endif

}
#endif
