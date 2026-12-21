// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <span>
#include "NWVU1RecordsLayout.h"
#ifndef NW_NOJIT_VU1_CACHED_BLOCKS
#define NW_NOJIT_VU1_CACHED_BLOCKS 0
#endif
#ifndef NW_NOJIT_VU1_PENDING_QP
#define NW_NOJIT_VU1_PENDING_QP 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_BRANCH
#define NW_NOJIT_VU1_CACHED_BRANCH 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_FDIV_EFU
#define NW_NOJIT_VU1_CACHED_FDIV_EFU 0
#endif
#ifndef NW_NOJIT_VU1_PLANNED_STALL
#define NW_NOJIT_VU1_PLANNED_STALL 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_QP_READS
#define NW_NOJIT_VU1_CACHED_QP_READS 0
#endif
#ifndef NW_NOJIT_VU1_PENDING_LIVE_EXIT
#define NW_NOJIT_VU1_PENDING_LIVE_EXIT 0
#endif
#if NW_NOJIT_VU1_PENDING_LIVE_EXIT && (NW_NOJIT_VU1_PENDING_QP || NW_NOJIT_VU1_CACHED_READ_Q)
#error Pending live exit excludes keyed pending Q/P and cached Q reads
#endif
#if NW_NOJIT_VU1_PENDING_QP && !NW_NOJIT_VU1_CACHED_BLOCKS
#error Pending Q/P requires the cached block interpreter.
#endif
#ifndef NW_NOJIT_VU1_DEFERRED_HEADERS
#define NW_NOJIT_VU1_DEFERRED_HEADERS 0
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS && (!defined(NW_NOJIT_VU1_DEFERRED_CONTROLS) || !NW_NOJIT_VU1_DEFERRED_CONTROLS)
#error Deferred FMAC headers require the closed deferred-controls runner.
#endif
#ifndef NW_NOJIT_VU1_CACHED_LOI
#define NW_NOJIT_VU1_CACHED_LOI 0
#endif
#if NW_NOJIT_VU1_CACHED_BLOCKS

#ifndef NW_NOJIT_VU1_CACHED_READ_Q
#define NW_NOJIT_VU1_CACHED_READ_Q 0
#endif
namespace NWVU1CachedPipeline {
#include "NWVU1CachedTail.h"
#ifndef NW_VU1_UPPER_REJECT
#if defined(NW_NOJIT_VU1_ADMIT_MBIT) && NW_NOJIT_VU1_ADMIT_MBIT
#define NW_VU1_UPPER_REJECT (0x5e000000u & ~(NW_NOJIT_VU1_CACHED_EBIT ? 0x40000000u : 0u))
#else
#define NW_VU1_UPPER_REJECT (0x7e000000u & ~(NW_NOJIT_VU1_CACHED_EBIT ? 0x40000000u : 0u))
#endif
#endif
#if defined(NW_NOJIT_VU1_RECORDS_LONG) && NW_NOJIT_VU1_RECORDS_LONG
#ifndef NW_VU1_CACHED_MAX_PAIRS
#define NW_VU1_CACHED_MAX_PAIRS 128
#endif
static_assert(NW_VU1_CACHED_MAX_PAIRS>=33&&NW_VU1_CACHED_MAX_PAIRS<=128,"7-bit pair index; RECORDS_LONG needs >32");
constexpr unsigned MaxPairs=NW_VU1_CACHED_MAX_PAIRS, MaxLatency=16;
#else
constexpr unsigned MaxPairs=32, MaxLatency=16;
#endif
constexpr u64 ClockMargin=4096;
struct Pair {u32 lowerRaw=0,upperRaw=0;_VURegsNum upper{},lower{};bool known=false;};
#if NW_NOJIT_VU1_PENDING_QP
constexpr unsigned MaxPendingLatency=128;
struct Signature {std::array<u32,19> words{};bool operator==(const Signature&)const=default;};
#else
struct Signature {std::array<u32,17> words{};bool operator==(const Signature&)const=default;};
#endif
struct Controls {u32 fr,fw,fc,ir,iw,ic;};
inline Controls controls(const VURegs& v){return {v.fmacreadpos,v.fmacwritepos,v.fmaccount,v.ialureadpos,v.ialuwritepos,v.ialucount};}
inline void setControls(VURegs& v,const Controls& c){v.fmacreadpos=c.fr;v.fmacwritepos=c.fw;v.fmaccount=c.fc;v.ialureadpos=c.ir;v.ialuwritepos=c.iw;v.ialucount=c.ic;}
constexpr u32 KickFlight=1u<<14;
inline bool Pack(const VURegs& v,Signature& out
#if NW_NOJIT_VU1_CACHED_EBIT
    ,bool insideEbit=false
#endif
){
    if(v.fmaccount>4||v.ialucount>4||v.fmacreadpos>3||v.fmacwritepos>3||v.ialureadpos>3||v.ialuwritepos>3||
#if !NW_NOJIT_VU1_PENDING_QP && !NW_NOJIT_VU1_PENDING_LIVE_EXIT
       v.fdiv.enable||v.efu.enable||
#endif
#if !NW_NOJIT_VU1_CACHED_XGKICK && !NW_NOJIT_VU1_RECORDS_KICK
       v.xgkickenable||
#endif
       v.branch||
#if NW_NOJIT_VU1_CACHED_EBIT
       (v.ebit&&!insideEbit)||
#else
       v.ebit||
#endif
       v.takedelaybranch)return false;
    Signature s{};
    s.words[0]=v.fmacreadpos|(v.fmacwritepos<<2)|(v.fmaccount<<4)|
        (v.ialureadpos<<7)|(v.ialuwritepos<<9)|(v.ialucount<<11);
#if NW_NOJIT_VU1_CACHED_XGKICK
    if(v.xgkickenable)s.words[0]|=KickFlight;
#endif
    for(unsigned n=0;n<v.fmaccount;n++){
        unsigned i=(v.fmacreadpos+n)&3;const auto& p=v.fmac[i];
        if(p.sCycle>v.cycle||p.Cycle>MaxLatency||p.regupper>31||p.reglower>31||(p.xyzwupper|p.xyzwlower)&~15u)return false;
        unsigned b=1+i*2;
        const u32 age=u32(std::min<u64>(v.cycle-p.sCycle,MaxLatency));
        s.words[b]=p.regupper|(p.reglower<<5)|(p.xyzwupper<<10)|(p.xyzwlower<<14)|
            (age<<18)|(p.Cycle<<23);
        s.words[b+1]=u32(p.flagreg);
    }
    for(unsigned n=0;n<v.ialucount;n++){
        unsigned i=(v.ialureadpos+n)&3;const auto& p=v.ialu[i];
        if(p.sCycle>v.cycle||p.Cycle>MaxLatency)return false;
        unsigned b=9+i*2;s.words[b]=u32(p.reg);
        s.words[b+1]=u32(std::min<u64>(v.cycle-p.sCycle,MaxLatency))|(p.Cycle<<5);
    }
#if NW_NOJIT_VU1_PENDING_QP
    const auto pending=[&](const auto& pipe,unsigned word){
        if(pipe.enable==0)return true;
        if(pipe.enable!=1||pipe.Cycle>MaxPendingLatency||pipe.sCycle>v.cycle||
           pipe.sCycle>std::numeric_limits<u64>::max()-pipe.Cycle)return false;
        const u32 age=u32(std::min<u64>(v.cycle-pipe.sCycle,MaxPendingLatency));
        s.words[word]=1u|(age<<1)|(pipe.Cycle<<9);return true;
    };
    if(!pending(v.fdiv,17)||!pending(v.efu,18))return false;
#endif
    out=s;return true;
}
inline bool Eligible(const Pair& p){
    if(!p.known)return false;
#if NW_NOJIT_VU1_CACHED_LOI
    if(p.upperRaw&NW_VU1_UPPER_REJECT)return false;
    if(p.upperRaw&0x80000000u){
        if(p.lower.pipe!=VUPIPE_NONE||p.lower.VFwrite||p.lower.VFread0||p.lower.VFread1||
           p.lower.VFwxyzw||p.lower.VFr0xyzw||p.lower.VFr1xyzw||
           p.lower.VIwrite||p.lower.VIread||p.lower.cycles)return false;
    }
#else
    if(p.upperRaw&0xfe000000u)return false;
#endif
    if(p.upper.pipe!=VUPIPE_NONE&&p.upper.pipe!=VUPIPE_FMAC)return false;
    if(p.lower.pipe!=VUPIPE_NONE&&p.lower.pipe!=VUPIPE_FMAC&&p.lower.pipe!=VUPIPE_IALU
#if NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
       &&p.lower.pipe!=VUPIPE_XGKICK
#endif
#if NW_NOJIT_VU1_CACHED_BRANCH
       &&p.lower.pipe!=VUPIPE_BRANCH
#endif
#if NW_NOJIT_VU1_CACHED_FDIV_EFU
       &&p.lower.pipe!=VUPIPE_FDIV&&p.lower.pipe!=VUPIPE_EFU
#endif
       )return false;
#if NW_NOJIT_VU1_CACHED_FDIV_EFU
    if(p.lower.pipe==VUPIPE_FDIV||p.lower.pipe==VUPIPE_EFU){
        const u32 own=p.lower.pipe==VUPIPE_FDIV?(1u<<REG_Q):(1u<<REG_P);
        constexpr u32 qpw=(1u<<REG_Q)|(1u<<REG_P);
        if((p.upper.VIwrite&qpw)||((p.lower.VIwrite&qpw)&~own)||(p.upper.VIread&(1u<<REG_P))||
           (p.lower.VIread&((1u<<REG_Q)|(1u<<REG_P))))return false;
#if defined(NW_NOJIT_VU1_ADMIT_WAITQP) && NW_NOJIT_VU1_ADMIT_WAITQP
        if(!(p.lower.VIwrite&own))return true;
#endif
#if defined(NW_NOJIT_VU1_RECORDS) && NW_NOJIT_VU1_RECORDS && !(defined(NW_NOJIT_VU1_ADMIT_WAITQP) && NW_NOJIT_VU1_ADMIT_WAITQP)
        if(!(p.lower.VIwrite&own))return true;
#endif
        return p.lower.cycles>0&&p.lower.cycles<=255;
    }
#endif
    constexpr u32 qp=(1u<<REG_Q)|(1u<<REG_P);
#if NW_NOJIT_VU1_CACHED_READ_Q
    return !(p.upper.VIread&(1u<<REG_P))&&
        !((p.upper.VIwrite|p.lower.VIread|p.lower.VIwrite)&qp)&&p.lower.cycles<=MaxLatency;
#elif NW_NOJIT_VU1_CACHED_QP_READS
    return !((p.upper.VIwrite|p.lower.VIwrite)&qp)&&!(p.upper.VIread&(1u<<REG_P))&&
        !(p.lower.VIread&(1u<<REG_Q))&&p.lower.cycles<=MaxLatency;
#else
    return !((p.upper.VIread|p.upper.VIwrite|p.lower.VIread|p.lower.VIwrite)&qp)&&p.lower.cycles<=MaxLatency;
#endif
}
template<class ColdOps>
inline void Before(VURegs& v,const Pair& p){
    ++v.cycle;v.VI[REG_TPC].UL+=8;const u32 cyclesBeforeOp=u32(v.cycle-1);
    v.code=p.upperRaw;ColdOps::TestUpper(v,p.upper);
#if NW_NOJIT_VU1_CACHED_LOI
    if(p.upperRaw&0x80000000u){
        ColdOps::TestPipes(v);
        if(v.VIBackupCycles>0)v.VIBackupCycles-=std::min(u8(v.cycle-cyclesBeforeOp),v.VIBackupCycles);
        return;
    }
#endif
    v.code=p.lowerRaw;ColdOps::TestLower(v,p.lower);ColdOps::TestPipes(v);
    if(v.VIBackupCycles>0)v.VIBackupCycles-=std::min(u8(v.cycle-cyclesBeforeOp),v.VIBackupCycles);
}
template<class ColdOps>
inline void After(VURegs& v,const Pair& p){
    const bool f=p.upper.pipe==VUPIPE_FMAC||p.lower.pipe==VUPIPE_FMAC;
    if(f)ColdOps::ClearFMAC(v);
    ColdOps::AddUpper(v,p.upper);ColdOps::AddLower(v,p.lower);
    if(f)v.fmacwritepos=(v.fmacwritepos+1)&3;
}
struct Step {
    u64 issueOffset=0;u8 backupDelta=0,retireCount=0;std::array<u8,4> retireSlots{};
    Controls beforeMath{},afterMath{};Signature exit{};
    bool enqueueFmac=false,enqueueIalu=false;u8 fmacSlot=0,ialuSlot=0;
#if NW_NOJIT_VU1_PENDING_QP
    bool retireQ=false,retireP=false;
#endif
#if NW_NOJIT_VU1_PLANNED_STALL
    bool knownFdiv=false,knownEfu=false;
#endif
    fmacPipe fmacHeader{};ialuPipe ialuHeader{};
};
struct Plan {u32 startPC=0,count=0;Signature entry{};std::array<Step,MaxPairs> steps{};std::array<Pair,MaxPairs> pairs{};};

template<class ColdOps,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS>
inline bool Build(const VURegs& input,std::span<const Pair> pairs,Plan& output,bool tracing=false,bool keepPending=false){
    if constexpr(!Enabled)return false;
    if(tracing||ColdOps::Tracing()||pairs.empty()||pairs.size()>MaxPairs||input.cycle>std::numeric_limits<u64>::max()-ClockMargin||
#if NW_NOJIT_VU1_PENDING_QP
       (input.VI[REG_TPC].UL&7u)||
#endif
       input.VI[REG_TPC].UL>0x3ff8||pairs.size()*8>0x4000-input.VI[REG_TPC].UL)return false;
    Plan result{};if(!Pack(input,result.entry))return false;
    for(const auto& p:pairs)if(!Eligible(p))return false;
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK
#if NW_NOJIT_VU1_CACHED_XGKICK
    bool kickSpan=(result.entry.words[0]&KickFlight)!=0;
#endif
    for(unsigned n=0;n<pairs.size();++n){
        const auto& p=pairs[n];
#if NW_NOJIT_VU1_CACHED_EBIT
        if(p.upperRaw&0x40000000u){
            if(n+2!=pairs.size()||p.lower.pipe==VUPIPE_BRANCH||
               pairs[n+1].lower.pipe==VUPIPE_BRANCH||(pairs[n+1].upperRaw&0x58000000u))return false;
        }
#endif
#if NW_NOJIT_VU1_CACHED_XGKICK
        if(p.lower.pipe==VUPIPE_XGKICK){
            if(kickSpan||(n&&pairs[n-1].lower.pipe==VUPIPE_BRANCH))return false;
            kickSpan=true;
        }
#endif
    }
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
    bool issuedKick=false;
    for(unsigned n=0;n<pairs.size();++n)if(pairs[n].lower.pipe==VUPIPE_XGKICK){
        if(issuedKick||(n&&pairs[n-1].lower.pipe==VUPIPE_BRANCH))return false;
        issuedKick=true;
    }
#endif
    VURegs shadow;std::memcpy(&shadow,&input,sizeof(shadow));
#if NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    shadow.xgkickenable=0;
#endif
#if NW_NOJIT_VU1_PENDING_LIVE_EXIT
    if(!keepPending){shadow.fdiv.enable=0;shadow.efu.enable=0;}
#endif
    shadow.macflag=shadow.statusflag=shadow.clipflag=0;
    shadow.VI[REG_STATUS_FLAG].UL=shadow.VI[REG_MAC_FLAG].UL=shadow.VI[REG_CLIP_FLAG].UL=0;
    for(auto& p:shadow.fmac)p.macflag=p.statusflag=p.clipflag=0;
#if NW_NOJIT_VU1_PENDING_QP
    shadow.q.UL=shadow.p.UL=0;
    shadow.VI[REG_Q].UL=shadow.VI[REG_P].UL=0;
    shadow.fdiv.reg.UL=shadow.fdiv.statusflag=0;shadow.efu.reg.UL=0;
#endif
    result.startPC=input.VI[REG_TPC].UL;result.count=u32(pairs.size());
#if NW_NOJIT_VU1_PLANNED_STALL
    bool issuedFdiv=false,issuedEfu=false;
#else
    (void)keepPending;
#endif
    for(unsigned n=0;n<pairs.size();n++){
        const auto& pair=pairs[n];auto& step=result.steps[n];
        result.pairs[n]=pair;
        const u64 oldCycle=shadow.cycle;const auto prior=controls(shadow);
#if NW_NOJIT_VU1_PENDING_QP
        const bool pendingQ=shadow.fdiv.enable!=0,pendingP=shadow.efu.enable!=0;
#endif
#if NW_NOJIT_VU1_PLANNED_STALL
        step.knownFdiv=keepPending||issuedFdiv;step.knownEfu=keepPending||issuedEfu;
#endif
        Before<ColdOps>(shadow,pair);
        step.issueOffset=shadow.cycle-input.cycle;
        if(step.issueOffset>ClockMargin)return false;
        step.backupDelta=u8(shadow.cycle-u32(oldCycle));
        step.retireCount=u8(prior.fc-shadow.fmaccount);
        if(step.retireCount>4)return false;
        for(unsigned j=0;j<step.retireCount;j++)step.retireSlots[j]=u8((prior.fr+j)&3);
        step.beforeMath=controls(shadow);
#if NW_NOJIT_VU1_PENDING_QP
        step.retireQ=pendingQ&&shadow.fdiv.enable==0;
        step.retireP=pendingP&&shadow.efu.enable==0;
#endif
        step.enqueueFmac=pair.upper.pipe==VUPIPE_FMAC||pair.lower.pipe==VUPIPE_FMAC;
        step.enqueueIalu=pair.lower.pipe==VUPIPE_IALU&&pair.lower.cycles!=0;
        step.fmacSlot=u8(shadow.fmacwritepos);step.ialuSlot=u8(shadow.ialuwritepos);
        After<ColdOps>(shadow,pair);step.afterMath=controls(shadow);
#if NW_NOJIT_VU1_PLANNED_STALL
        if(pair.lower.pipe==VUPIPE_FDIV&&(pair.lower.VIwrite&(1u<<REG_Q)))issuedFdiv=true;
        if(pair.lower.pipe==VUPIPE_EFU&&(pair.lower.VIwrite&(1u<<REG_P)))issuedEfu=true;
#endif
        if(step.enqueueFmac){step.fmacHeader=shadow.fmac[step.fmacSlot];step.fmacHeader.sCycle=0;}
        if(step.enqueueIalu){step.ialuHeader=shadow.ialu[step.ialuSlot];step.ialuHeader.sCycle=0;}
        if(!Pack(shadow,step.exit))return false;
    }
    output=result;return true;
}

inline void Publish(VURegs& state,unsigned slot){
    auto* VU=&state;const int i=int(slot);
		// Clip flags (Affected by CLIP instruction)
		if (VU->fmac[i].flagreg & (1 << REG_CLIP_FLAG))
			VU->VI[REG_CLIP_FLAG].UL = VU->fmac[i].clipflag;

		// An FMAC owns Z/S/U/O in both halves of STATUS. D/I belong to the
		// divide unit, which publishes both halves from its own pipe; FSSET is
		// the exception and writes the whole sticky field.
		if (VU->fmac[i].flagreg & (1 << REG_STATUS_FLAG))
			VU->VI[REG_STATUS_FLAG].UL = (VU->VI[REG_STATUS_FLAG].UL & 0x30) | (VU->fmac[i].statusflag & 0xFC0) | (VU->fmac[i].statusflag & 0xF);
		else
			VU->VI[REG_STATUS_FLAG].UL = (VU->VI[REG_STATUS_FLAG].UL & 0xFF0) | (VU->fmac[i].statusflag & 0x3C0) | (VU->fmac[i].statusflag & 0xF);
		VU->VI[REG_MAC_FLAG].UL = VU->fmac[i].macflag;
}
#if NW_NOJIT_VU1_DEFERRED_HEADERS
inline void PublishPrepared(VURegs& state,unsigned slot,unsigned kind){
    const auto& payload=state.fmac[slot];
    if(kind&1u)state.VI[REG_CLIP_FLAG].UL=payload.clipflag;
    if(kind&2u)
        state.VI[REG_STATUS_FLAG].UL=(state.VI[REG_STATUS_FLAG].UL&0x30)|
            (payload.statusflag&0xFC0)|(payload.statusflag&0xF);
    else
        state.VI[REG_STATUS_FLAG].UL=(state.VI[REG_STATUS_FLAG].UL&0xFF0)|
            (payload.statusflag&0x3C0)|(payload.statusflag&0xF);
    state.VI[REG_MAC_FLAG].UL=payload.macflag;
}
#endif
#if NW_NOJIT_VU1_PENDING_QP
inline void PublishQ(VURegs& v){
    v.fdiv.enable=0;v.VI[REG_Q].UL=v.fdiv.reg.UL;
    v.VI[REG_STATUS_FLAG].UL=(v.VI[REG_STATUS_FLAG].UL&0xFCF)|(v.fdiv.statusflag&0xC30);
}
inline void PublishP(VURegs& v){v.efu.enable=0;v.VI[REG_P].UL=v.efu.reg.UL;}
#endif
enum class Reason {Complete,Budget,Rejected,ExitFault,ActionFault};
struct Result {Reason reason;unsigned completed;};
inline bool CheckExit(const Plan& p,const VURegs& v,u64 base,unsigned done){
    Signature actual{};const auto& expected=done?p.steps[done-1].exit:p.entry;
    return Pack(v,actual)&&actual==expected&&v.cycle==base+(done?p.steps[done-1].issueOffset:0)&&
        v.VI[REG_TPC].UL==p.startPC+done*8;
}
struct NoObserver {void operator()(const VURegs&,unsigned)const{}};
}
#endif
