// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <bit>
#include <type_traits>
#include "NWVU1CachedPipeline.h"
#if defined(NW_NOJIT_VU1_COMPACT_ENTRY) && NW_NOJIT_VU1_COMPACT_ENTRY
#include "NWVU1HotArena.h"
#endif
#include "NWVU1PairShapes.h"
#ifndef NW_NOJIT_VU1_CACHED_BLOCK_DIAGNOSTICS
#define NW_NOJIT_VU1_CACHED_BLOCK_DIAGNOSTICS 0
#endif
#ifndef NW_NOJIT_VU1_DEFERRED_CONTROLS
#define NW_NOJIT_VU1_DEFERRED_CONTROLS 0
#endif
#ifndef NW_NOJIT_VU1_PENDING_LIVE_INLINE
#define NW_NOJIT_VU1_PENDING_LIVE_INLINE 0
#endif
#if NW_NOJIT_VU1_CACHED_FDIV_EFU && !NW_NOJIT_VU1_PENDING_LIVE_INLINE
#error Cached FDIV/EFU issue requires inline pending maturity
#endif
#if NW_NOJIT_VU1_CACHED_QP_READS && !NW_NOJIT_VU1_PENDING_LIVE_INLINE
#error Cached Q/P reads require inline pending maturity
#endif
#if NW_NOJIT_VU1_PENDING_LIVE_INLINE && !NW_NOJIT_VU1_PENDING_LIVE_EXIT
#error Inline pending maturity requires pending live admission
#endif
#ifndef NW_NOJIT_VU1_LEAN_PAIR
#define NW_NOJIT_VU1_LEAN_PAIR 0
#endif
#if NW_NOJIT_VU1_LEAN_PAIR && !(NW_NOJIT_VU1_PENDING_LIVE_INLINE && NW_NOJIT_VU1_CACHED_FDIV_EFU)
#error Lean pair requires inline pending maturity and cached FDIV/EFU
#endif
#ifndef NW_NOJIT_VU1_BLOCK_CHAIN
#define NW_NOJIT_VU1_BLOCK_CHAIN 0
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN && !(NW_NOJIT_VU1_DEFERRED_HEADERS && NW_NOJIT_VU1_LEAN_PAIR)
#error Block chaining requires deferred headers and lean pair
#endif
#ifndef NW_NOJIT_VU1_FAST_LINK
#define NW_NOJIT_VU1_FAST_LINK 0
#endif
#if NW_NOJIT_VU1_FAST_LINK && !(NW_NOJIT_VU1_CACHED_BLOCKS && NW_NOJIT_VU1_BLOCK_CHAIN)
#error Fast linking requires cached blocks and block chaining
#endif
#ifndef NW_NOJIT_VU1_LEAN2
#define NW_NOJIT_VU1_LEAN2 0
#endif
#ifndef NW_NOJIT_VU1_LEAN3
#define NW_NOJIT_VU1_LEAN3 0
#endif
#if NW_NOJIT_VU1_LEAN3 && !(NW_NOJIT_VU1_LEAN2 && NW_NOJIT_VU1_CACHED_LOI)
#error Lean3 requires Lean2 (Progress publishes TPC) and the LOI action layout
#endif
#if NW_NOJIT_VU1_LEAN2 && !(NW_NOJIT_VU1_BLOCK_CHAIN && NW_NOJIT_VU1_CACHED_BRANCH && NW_NOJIT_VU1_TRUSTED_EXIT)
#error Lean2 requires block chaining, cached branches and trusted exit
#endif
#ifndef NW_NOJIT_VU1_LEAN4
#define NW_NOJIT_VU1_LEAN4 0
#endif
#if NW_NOJIT_VU1_LEAN4 && !(NW_NOJIT_VU1_LEAN3 && NW_NOJIT_VU1_DEFERRED_HEADERS)
#error Lean4 requires Lean3 and deferred headers
#endif
#ifndef NW_NOJIT_VU1_LEAN5
#define NW_NOJIT_VU1_LEAN5 0
#endif
#if NW_NOJIT_VU1_LEAN5 && !(NW_NOJIT_VU1_LEAN4 && NW_NOJIT_VU1_TRUSTED_PAIR)
#error Lean5 requires Lean4 and trusted pairs
#endif
#ifndef NW_NOJIT_VU1_VI_BACKUP_ELIDE
#define NW_NOJIT_VU1_VI_BACKUP_ELIDE 0
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
#if !(NW_NOJIT_VU1_LEAN5 && NW_NOJIT_VU1_PENDING_LIVE_INLINE) || NW_NOJIT_VU1_FAST_LOWER
#error VI backup elision requires LEAN5, inline pending maturity and FAST_LOWER OFF
#endif
#endif
#if NW_NOJIT_VU1_LEAN5
inline bool NWVU1CachedSimple(void* user,VURegs& vu,const void* action);
#endif
#ifndef NW_NOJIT_VU1_SCHEDULED_FLAGS2
#define NW_NOJIT_VU1_SCHEDULED_FLAGS2 0
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
#if !(NW_NOJIT_VU1_LEAN5 && NW_NOJIT_VU1_SKIP_NOP)
#error Scheduled flags2 requires Lean5 and skipped NOPs (bulk commit is checked by CMake)
#endif
inline void NWVU1CachedFlags2Bind(void* user,void* context);
#endif
#ifndef NW_NOJIT_VU1_STATIC_FLAGS
#define NW_NOJIT_VU1_STATIC_FLAGS 0
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
#if !(NW_NOJIT_VU1_LEAN5 && NW_NOJIT_VU1_SKIP_NOP) || NW_NOJIT_VU1_SCHEDULED_FLAGS2
#error Static flags requires Lean5, skipped NOPs and SCHEDULED_FLAGS2 OFF
#endif
inline void NWVU1CachedStaticFlagsBind(void* user,void* context);
#endif
#if NW_NOJIT_VU1_LEAN4
#if defined(NW_NOJIT_VU1_OUTLINE_EXEC) && NW_NOJIT_VU1_OUTLINE_EXEC
[[gnu::noinline]] bool NWVU1CachedDirect(void* user,VURegs& vu,const void* action);
#else
inline bool NWVU1CachedDirect(void* user,VURegs& vu,const void* action);
#endif
#endif
#ifndef NW_NOJIT_VU1_TRUSTED_EXIT
#define NW_NOJIT_VU1_TRUSTED_EXIT 0
#endif
#if NW_NOJIT_VU1_TRUSTED_EXIT && !(NW_NOJIT_VU1_DEFERRED_CONTROLS && NW_NOJIT_VU1_DEFERRED_HEADERS)
#error Trusted exit requires deferred controls and deferred headers
#endif
#if NW_NOJIT_VU1_CACHED_BLOCKS
#ifndef NW_VU1_CACHED_STATE_CAPACITY
#define NW_VU1_CACHED_STATE_CAPACITY 64
#endif
#ifndef NW_NOJIT_VU1_LINK_STATS
#define NW_NOJIT_VU1_LINK_STATS 0
#endif
#if NW_NOJIT_VU1_LINK_STATS
#include <atomic>
namespace NWVU1LinkStats {
enum : unsigned { EndCalls, EndBudget, EndNoChain, EndChained, LinkCalls, Slot0Hit, Slot1Hit, KeyedHit,
    KeyMismatch, NeedsKeyPending, IdMismatch, IdentityFail, NoSuccessor, SelfLoop, PendingAtEnd, FinishAfterEnd, Count };
inline std::atomic<u64> counters[Count];
[[gnu::always_inline]] inline void Bump(unsigned i){counters[i].store(counters[i].load(std::memory_order_relaxed)+1,std::memory_order_relaxed);}
}
#define NW_VU1_LINK_STAT(i) NWVU1LinkStats::Bump(NWVU1LinkStats::i)
#else
#define NW_VU1_LINK_STAT(i) ((void)0)
#endif
#include "NWVU1BookkeepingConfig.h"
#include "NWVU1RecordsConfig.h"
#include "NWVU1RecordsStats.h"
#include "NWVU1FusedUarchConfig.h"
#ifndef NW_NOJIT_VU1_BUILD_INPLACE
#define NW_NOJIT_VU1_BUILD_INPLACE 0
#endif
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
namespace NWVU1CachedRunner {struct Invocation;struct Entry;}
namespace NWVU1Records {struct FastRecord;}
#endif
namespace NWVU1CachedCommands {
namespace Pipeline=NWVU1CachedPipeline;
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
constexpr unsigned Flags2PublishShift=18,Flags2RetiredShift=24;
constexpr u32 Flags2CaptureSkip=1u<<22,Flags2Scheduled=1u<<23;
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
#if NW_NOJIT_VU1_RECORDS_LONG
static_assert(Pipeline::MaxPairs>32&&Pipeline::MaxPairs<=128);
#else
static_assert(Pipeline::MaxPairs==32,"Prepared retirement kinds reserve five math-index bits.");
#endif
#endif
using Arithmetic=bool(*)(void*,VURegs&,unsigned);
using ProviderKey=void(*)();
template<auto Provider>
[[gnu::always_inline]] inline bool Invoke(void* user,VURegs& vu,unsigned index){
    using Return=std::invoke_result_t<decltype(Provider),void*,VURegs&,unsigned>;
    static_assert(std::is_same_v<Return,void>||std::is_same_v<Return,bool>);
    if constexpr(std::is_same_v<Return,bool>)return Provider(user,vu,index);
    else {Provider(user,vu,index);return true;}
}
#if NW_NOJIT_VU1_RECORDS_KICK
constexpr u32 KickIssue=1u<<31;
#endif
#if NW_VU1_CACHED_WIDE_IDS
using StateID=u32;
#else
using StateID=u16;
#endif
struct Context;struct Record;
using Handler=void(*)(Context&,const Record*);
struct alignas(8) Record {
    Handler handler{};
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Counter* shapeCounter{};
#endif
    u32 issueOffset{},bytePC{},registerMasks{},flagreg{},controls{};
#if NW_NOJIT_VU1_RECORDS_LONG
    StateID afterID{};u32 mathIndex{};
#else
    u16 afterID{},mathIndex{};
#endif
    u8 firstRetire{},backupDelta{},fmacSlot{},enqueueFlags{};
    u32 ialuReg{};u64 ialuCycle{};
#if NW_NOJIT_VU1_LEAN4
    const void* action{};
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    struct Hot {
        Handler upper{},lower{};
        u32 lowerCode{};
        u16 fsOffset{},ftOffset{},operandOffset{},destinationOffset{};
        u16 captureOffset{},retireOffset{};
        s16 memoryImm{},integerImm{};
        u8 fs{},ft{},is{},it{},id{};
        u8 writers[4]{};
        bool deferred=false,terminal=false,prefix=false;
    } hot;
#endif
};
#if NW_NOJIT_VU1_FUSED_UARCH
static_assert(sizeof(Record)==104+(NW_NOJIT_VU1_PAIR_SHAPES?8:0));
#else
#if NW_NOJIT_VU1_RECORDS_LONG
static_assert(sizeof(Record)==(NW_NOJIT_VU1_LEAN4?64:56));
#elif NW_NOJIT_VU1_PAIR_SHAPES
static_assert(sizeof(Record)==(NW_NOJIT_VU1_LEAN4?64:56));
#elif NW_NOJIT_VU1_LEAN4
static_assert(sizeof(Record)==56);
#else
static_assert(sizeof(Record)==48);
#endif
#endif
struct Pool {
    using ID=StateID;
#if NW_VU1_CACHED_WIDE_IDS
    static_assert(NW_VU1_CACHED_STATE_CAPACITY>=64 && NW_VU1_CACHED_STATE_CAPACITY<=(1u<<22),
        "NW_VU1_CACHED_STATE_CAPACITY must be in 64..4194304 with wide IDs");
#else
    static_assert(NW_VU1_CACHED_STATE_CAPACITY>=64 && NW_VU1_CACHED_STATE_CAPACITY<=65535,
        "NW_VU1_CACHED_STATE_CAPACITY must be in64..65535");
#endif
    static constexpr unsigned Capacity=NW_VU1_CACHED_STATE_CAPACITY;
    static constexpr unsigned BucketCount=std::bit_ceil(Capacity*2u);
    std::array<Pipeline::Signature,Capacity> values{};
    std::array<StateID,BucketCount> buckets{};
    unsigned count=0;u64 epoch=0;bool active=false;
    static constexpr StateID Missing=StateID(~StateID(0));
    static u32 Hash(const Pipeline::Signature& s){
        u32 hash=2166136261u;
        for(u32 word:s.words)hash=(hash^word)*16777619u;
        hash^=hash>>16;hash*=0x7feb352du;
        hash^=hash>>15;hash*=0x846ca68bu;
        hash^=hash>>16;return hash;
    }
    StateID intern(const Pipeline::Signature& s){
        unsigned bucket=Hash(s)&(BucketCount-1u);
        for(unsigned probe=0;probe<BucketCount;probe++,bucket=(bucket+1)&(BucketCount-1u)){
            const StateID encoded=buckets[bucket];
            if(!encoded){
                if(count==Capacity)return Missing;
                const StateID id=StateID(count);
                values[count++]=s;buckets[bucket]=StateID(id+1);return id;
            }
            const StateID id=StateID(encoded-1);
            if(values[id]==s)return id;
        }
        return Missing;
    }
    bool reset(){
        if(active||epoch==~u64(0))return false;
        buckets.fill(0);count=0;++epoch;return true;
    }
};
struct Block {
#if NW_NOJIT_VU1_RECORDS
    const NWVU1Records::Stream* operationRecords=nullptr;
#if NW_NOJIT_VU1_RECORDS_STATS
    unsigned recordsReason=NWVU1RecordsStats::Other;
#endif
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    const Block* viBackupVariant=nullptr;
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    const Block* staticVariant=nullptr;
#endif
    ProviderKey provider{};
    u64 poolEpoch{};u32 count{},startPC{};
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    u32 flags2Replay=0;
#endif
    StateID entryID{};
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    bool ownedControls=false;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    bool ownedHeaders=false;
#endif
#endif
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    bool tailSpecial=false;
    u8 ebitPair=0;
#endif
#if defined(NW_NOJIT_VU1_COMPACT_ENTRY) && NW_NOJIT_VU1_COMPACT_ENTRY
    NWVU1HotArena::ColdArray<Record,Pipeline::MaxPairs+1> records;
#else
    std::array<Record,Pipeline::MaxPairs+1> records{};
#endif
#if NW_VU1_BOOKKEEPING
    const NWVU1Bookkeeping::Data* bookkeeping=nullptr;
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    void (*uarchBegin)(Context&)=nullptr;
#endif
};
struct Context {
#if NW_NOJIT_VU1_RECORDS
    u8 recordsBackup=0;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    bool recordsStopped=false;
#endif
#endif
    VURegs* vu{};const Block* block{};Pool* pool{};u64 base{},budget{};
    void* arithmeticUser{};
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    NWVU1CachedRunner::Invocation* recordsInvocation{};
    NWVU1CachedRunner::Entry* recordsEntry{};
#if defined(NW_NOJIT_VU1_LEAN_LINK) && NW_NOJIT_VU1_LEAN_LINK
    u64 recordsCert{};
#endif
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
    u64 kickIssue{};
#endif
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
    u64 junctionEpoch{};
#endif
#endif

    Pipeline::Result result{Pipeline::Reason::ExitFault,0};
    unsigned completed=0;u32 issueOffset{},expectedPC{};StateID expectedID{};
    Pipeline::Signature* verifiedExit{};
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    std::array<u64,Pipeline::MaxPairs> flags2Payloads;
    const Record* flags2Begin=nullptr;
    bool flags2Enabled=false;
#endif
#if NW_NOJIT_VU1_LEAN_PAIR
    bool unbounded=false;u8 pending=0;
#if NW_NOJIT_VU1_LEAN2
    const Record* last=nullptr;
    u32 takenPC=0;bool taken=false;
#endif
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    u16 pendingControls{};bool deferredControls=false;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    std::array<const Record*,4> lastWriter{};
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    std::array<const Record*,4> lastIaluWriter{};
    std::array<u64,4> lastIaluBase{};
#endif
    bool deferredHeaders=false;
#if NW_NOJIT_VU1_BLOCK_CHAIN
    std::array<u64,4> lastBase{};
    const Block* (*link)(Context&,u32,StateID){};
    u64 budgetEnd{};
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    u64 linkGen{},linkAge{};u32 linkPairs{};
#endif
#endif
#endif
#endif
#if NW_NOJIT_VU1_CACHED_BLOCK_DIAGNOSTICS
    void* observer{};void(*observe)(void*,const VURegs&,unsigned){};
#endif
#if NW_VU1_BOOKKEEPING
    u8 bookkeepingBackup=0;
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    VECTOR* uarchDiscarded=nullptr;
    bool uarchReady=false;
#endif
};
#if NW_NOJIT_VU1_FUSED_UARCH
#include "NWVU1FusedUarch.inl"
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
inline void CountRecordsEntry(Context& c){
    if(!c.block->operationRecords)NWVU1RecordsStats::Add(!c.unbounded?
        NWVU1RecordsStats::Bounded:c.block->recordsReason);
}
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
inline void BeginVIBackup(Context& c){
    if(c.deferredHeaders&&c.unbounded&&c.block->viBackupVariant
#if NW_NOJIT_VU1_RECORDS
       &&!c.block->operationRecords
#endif
    )
        c.block=c.block->viBackupVariant;
}
#endif
#if NW_NOJIT_VU1_FAST_LINK
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
inline void BeginRecordsLinks(Context&);
inline void EndRecordsLinks(Context&);
[[gnu::always_inline]] inline const Block* RecordsDirectLink(Context&,VURegs&,u64,u32,StateID,u32,const NWVU1Records::FastRecord*&);
#if defined(NW_NOJIT_VU1_EXIT_DESC) && NW_NOJIT_VU1_EXIT_DESC
enum class MemoLink : u8 { Miss, Linked, Refused };
[[gnu::always_inline]] inline MemoLink RecordsMemoLink(Context&,bool,u64,u32,bool,u32,const NWVU1Records::FastRecord*&);
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
inline bool RecordsRecertify(Context&,NWVU1CachedRunner::Entry&,u32,StateID);
#endif
#endif
#else
[[gnu::always_inline]] inline const Block* RecordsDirectLink(Context&,u32,StateID,u32);
#endif
#endif
[[gnu::always_inline]] inline const Block* FastLink(Context&,u32,StateID);
#endif
#if NW_NOJIT_VU1_PENDING_QP
inline void FmacControls(VURegs& v,u16 p){v.fmacreadpos=p&3;v.fmacwritepos=(p>>2)&3;v.fmaccount=(p>>4)&7;}
inline void IaluControls(VURegs& v,u16 p){v.ialureadpos=(p>>7)&3;v.ialuwritepos=(p>>9)&3;v.ialucount=(p>>11)&7;}
#endif
inline u16 controls(const Pipeline::Controls& c){
    return u16(c.fr|(c.fw<<2)|(c.fc<<4)|(c.ir<<7)|(c.iw<<9)|(c.ic<<11));
}
inline void controls(VURegs& v,u16 p){
    v.fmacreadpos=p&3;v.fmacwritepos=(p>>2)&3;v.fmaccount=(p>>4)&7;
    v.ialureadpos=(p>>7)&3;v.ialuwritepos=(p>>9)&3;v.ialucount=(p>>11)&7;
}
#if NW_NOJIT_VU1_DEFERRED_HEADERS
inline unsigned RetireKind(u32 flagreg){
    return ((flagreg&(1u<<REG_CLIP_FLAG))?1u:0u)|
        ((flagreg&(1u<<REG_STATUS_FLAG))?2u:0u);
}
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
[[gnu::noinline,gnu::cold]] inline void MaterializeFlags2(Context& c,const Record* end,
    const Record* current=nullptr){
    if(!c.flags2Enabled||!c.flags2Begin)return;
    VURegs& v=*c.vu;
    const Record* records=&c.block->records[0];
    const unsigned beginIndex=unsigned(c.flags2Begin-records),endIndex=unsigned(end-records);
    u32 todo=0;
    if(!current&&beginIndex<endIndex){
        todo=c.block->flags2Replay&(~u32(0)<<beginIndex);
        if(endIndex<32)todo&=(1u<<endIndex)-1u;
    }
    const Record* r=current?c.flags2Begin:todo?records+std::countr_zero(todo):end;
    while(r<end||(current&&r==current)){
        const unsigned retired=(r->registerMasks>>Flags2RetiredShift)&7u;
        for(unsigned n=0;n<retired;++n)
            if(current||!(r->registerMasks&(1u<<(Flags2PublishShift+n))))
                Pipeline::PublishPrepared(v,(r->firstRetire+n)&3u,(r->mathIndex>>(NW_VU1_PAIR_BITS+2*n))&3u);
        if(r==current)break;
        if((r->enqueueFlags&1u)&&(current||!(r->registerMasks&Flags2CaptureSkip))){
            const unsigned s=r->fmacSlot;auto& slot=v.fmac[s];
            static_assert(offsetof(fmacPipe,statusflag)==offsetof(fmacPipe,macflag)+sizeof(u32));
            std::memcpy(&slot.macflag,&c.flags2Payloads[r->mathIndex&NW_VU1_PAIR_MASK],sizeof(u64));
            slot.clipflag=v.clipflag;
            c.lastWriter[s]=r;c.lastBase[s]=c.base;
        }
        if(current)++r;
        else{
            todo&=todo-1u;if(!todo)break;
            r=records+std::countr_zero(todo);
        }
    }
    c.flags2Begin=end;
}
[[gnu::noinline,gnu::cold]] inline void RecoverFlags2(void* opaque){
    auto& c=*static_cast<Context*>(opaque);
    const Record* current=c.last?c.last+1:&c.block->records[0];
    MaterializeFlags2(c,current,current);
    c.flags2Enabled=false;
}
inline void BeginFlags2(Context& c){
    c.flags2Begin=&c.block->records[0];
    c.flags2Enabled=c.block->flags2Replay&&c.unbounded&&!c.pending&&c.deferredHeaders;
}
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
constexpr u32 StaticPublishSkip=1u<<18;
inline void BeginStaticFlags(Context& c){
    if(c.deferredHeaders&&c.unbounded&&!c.pending&&c.block->staticVariant)
        c.block=c.block->staticVariant;
}
[[gnu::noinline,gnu::cold]] inline void RecoverStaticFlags(void* opaque){
    auto& c=*static_cast<Context*>(opaque);
    const Record* r=c.last?c.last+1:&c.block->records[0];
    if(r->registerMasks&StaticPublishSkip)
        Pipeline::PublishPrepared(*c.vu,r->firstRetire,(r->mathIndex>>NW_VU1_PAIR_BITS)&3u);
}
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
inline void MaterializeIaluHeaders(Context& c){
    for(unsigned i=0;i<4;++i)if(const Record* r=c.lastIaluWriter[i]){
        auto& slot=c.vu->ialu[i];
        std::memcpy(&slot.reg,&r->ialuReg,sizeof slot.reg);
        slot.sCycle=c.lastIaluBase[i]+r->issueOffset;slot.Cycle=u32(r->ialuCycle);
        c.lastIaluWriter[i]=nullptr;
    }
}
#endif
inline void MaterializeHeaders(Context& c){
    if(!c.deferredHeaders)return;
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    MaterializeIaluHeaders(c);
#endif
    for(unsigned i=0;i<4;++i)if(const Record* r=c.lastWriter[i]){
        auto& slot=c.vu->fmac[i];
        const u32 mac=slot.macflag,status=slot.statusflag,clip=slot.clipflag;
        std::memset(&slot,0,sizeof(slot));
        slot.regupper=r->registerMasks&31;slot.reglower=(r->registerMasks>>5)&31;
        slot.xyzwupper=(r->registerMasks>>10)&15;slot.xyzwlower=(r->registerMasks>>14)&15;
#if NW_NOJIT_VU1_BLOCK_CHAIN
        slot.flagreg=int(r->flagreg);slot.sCycle=c.lastBase[i]+r->issueOffset;slot.Cycle=4;
#else
        slot.flagreg=int(r->flagreg);slot.sCycle=c.base+r->issueOffset;slot.Cycle=4;
#endif
        slot.macflag=mac;slot.statusflag=status;slot.clipflag=clip;
        c.lastWriter[i]=nullptr;
    }
}
#endif
#if NW_NOJIT_VU1_LEAN2
[[gnu::always_inline]] inline void Progress(Context& c){
    if(const Record* l=c.last){
        c.issueOffset=l->issueOffset;c.expectedID=l->afterID;
#if NW_NOJIT_VU1_LEAN5
        c.pendingControls=u16(l->controls>>16);
#endif
        c.expectedPC=c.taken?c.takenPC:l->bytePC+8;
        c.completed=unsigned(l-&c.block->records[0])+1;
#if NW_NOJIT_VU1_LEAN3
        c.vu->VI[REG_TPC].UL=c.expectedPC;
#endif
    }
}
#endif
__attribute__((noinline)) inline void finish(Context& c,Pipeline::Reason success){
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    MaterializeFlags2(c,c.last?c.last+1:&c.block->records[0]);
#endif
#if NW_NOJIT_VU1_LEAN2
    Progress(c);
#endif
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
    if(c.vu->xgkickenable){
        const u64 issue=c.completed?c.base+c.block->records[c.completed-1].issueOffset:c.kickIssue;
        if(issue&&issue>c.vu->xgkicklastcycle)_vuXGKICKTransfer(s32((issue-c.vu->xgkicklastcycle)-1),false);
    }
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    MaterializeHeaders(c);
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    if(c.deferredControls)controls(*c.vu,c.pendingControls);
#endif
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    if(c.block->tailSpecial){
#if defined(NW_NOJIT_VU1_TRUSTED_EBIT) && NW_NOJIT_VU1_TRUSTED_EBIT
        if(c.deferredControls&&c.deferredHeaders){
            static thread_local u32 tripwire=0;
            bool ok=c.pool->epoch==c.block->poolEpoch&&c.expectedID<c.pool->count&&
                c.vu->cycle==c.base+c.issueOffset&&c.vu->VI[REG_TPC].UL==c.expectedPC&&
                c.vu->ebit==unsigned(c.completed>c.block->ebitPair);
            Pipeline::Signature expect=ok?c.pool->values[c.expectedID]:Pipeline::Signature{};
#if NW_NOJIT_VU1_PLANNED_STALL
            expect.words[0]&=0xFFFFu;
#endif
            if(ok&&((++tripwire)&255u)==0){
                Pipeline::Signature actual{};
                ok=Pipeline::Pack(*c.vu,actual,true)&&actual==expect;
            }
            c.result={ok?success:Pipeline::Reason::ExitFault,c.completed};
            if(ok&&c.verifiedExit)*c.verifiedExit=expect;
            return;
        }
#endif
        Pipeline::Signature actual{},expect=c.pool->values[c.expectedID];
        bool ok=c.pool->epoch==c.block->poolEpoch&&c.expectedID<c.pool->count&&
            Pipeline::Pack(*c.vu,actual
#if NW_NOJIT_VU1_CACHED_EBIT
                ,true
#endif
            )&&c.vu->cycle==c.base+c.issueOffset&&c.vu->VI[REG_TPC].UL==c.expectedPC;
#if NW_NOJIT_VU1_PLANNED_STALL
        expect.words[0]&=0xFFFFu;
#endif
        auto projection=actual;
#if NW_NOJIT_VU1_CACHED_XGKICK
        projection.words[0]&=~Pipeline::KickFlight;expect.words[0]&=~Pipeline::KickFlight;
#endif
#if NW_NOJIT_VU1_CACHED_EBIT
        ok=ok&&c.vu->ebit==unsigned(c.completed>c.block->ebitPair);
#endif
        ok=ok&&projection==expect;
        c.result={ok?success:Pipeline::Reason::ExitFault,c.completed};
        if(ok&&c.verifiedExit)*c.verifiedExit=actual;
        return;
    }
#endif
#if NW_NOJIT_VU1_TRUSTED_EXIT
    if(c.deferredControls&&c.deferredHeaders){
        static thread_local u32 tripwire=0;
        bool ok=c.pool->epoch==c.block->poolEpoch&&c.expectedID<c.pool->count&&
            c.vu->cycle==c.base+c.issueOffset&&c.vu->VI[REG_TPC].UL==c.expectedPC;
        if(ok&&((++tripwire)&255u)==0){
            Pipeline::Signature full{};
            Pipeline::Signature expect=c.pool->values[c.expectedID];
#if NW_NOJIT_VU1_PLANNED_STALL
            expect.words[0]&=0xFFFFu;
#endif
            ok=Pipeline::Pack(*c.vu,full)&&full==expect;
        }
        c.result={ok?success:Pipeline::Reason::ExitFault,c.completed};
        if(ok&&c.verifiedExit)*c.verifiedExit=c.pool->values[c.expectedID];
        return;
    }
#endif
    Pipeline::Signature actual{};
    const bool ok=c.pool->epoch==c.block->poolEpoch&&c.expectedID<c.pool->count&&
        Pipeline::Pack(*c.vu,actual)&&actual==c.pool->values[c.expectedID]&&
        c.vu->cycle==c.base+c.issueOffset&&c.vu->VI[REG_TPC].UL==c.expectedPC;
    c.result={ok?success:Pipeline::Reason::ExitFault,c.completed};
    if(ok&&c.verifiedExit)*c.verifiedExit=actual;
}
inline void end(Context& c,const Record*){
    NW_VU1_LINK_STAT(EndCalls);
#if NW_NOJIT_VU1_LINK_STATS
    if(c.vu->fdiv.enable||c.vu->efu.enable)NW_VU1_LINK_STAT(PendingAtEnd);
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    MaterializeFlags2(c,&c.block->records[c.block->count]);
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
#if NW_NOJIT_VU1_LINK_STATS
    if(!(c.link&&c.deferredControls&&c.deferredHeaders))NW_VU1_LINK_STAT(EndNoChain);
    else if(!(c.vu->cycle<c.budgetEnd))NW_VU1_LINK_STAT(EndBudget);
#endif
    if(c.link&&c.deferredControls&&c.deferredHeaders){
        VURegs& v=*c.vu;
        if(v.cycle<c.budgetEnd){
#if NW_NOJIT_VU1_LEAN2
            Progress(c);
#endif
#if NW_NOJIT_VU1_FAST_LINK
            const Block* nb=FastLink(c,v.VI[REG_TPC].UL,c.expectedID);
            if(!nb)nb=c.link(c,v.VI[REG_TPC].UL,c.expectedID);
            if(nb){
#else
            if(const Block* nb=c.link(c,v.VI[REG_TPC].UL,c.expectedID)){
#endif
#if NW_NOJIT_VU1_LINK_STATS
                NW_VU1_LINK_STAT(EndChained);
                if(nb==c.block)NW_VU1_LINK_STAT(SelfLoop);
#endif
                c.block=nb;c.base=v.cycle;c.budget=c.budgetEnd-v.cycle;
                c.issueOffset=0;c.expectedPC=nb->startPC;c.expectedID=nb->entryID;c.completed=0;
#if NW_NOJIT_VU1_LEAN2
                c.last=nullptr;c.taken=false;
#endif
                c.unbounded=nb->records[nb->count-1].issueOffset<c.budget;
#if NW_NOJIT_VU1_RECORDS_STATS
                CountRecordsEntry(c);
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
                BeginFlags2(c);
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
                BeginStaticFlags(c);
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
                BeginVIBackup(c);
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
                if(c.block->uarchBegin)c.block->uarchBegin(c);
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS || NW_NOJIT_VU1_VI_BACKUP_ELIDE
                [[clang::musttail]] return c.block->records[0].handler(c,&c.block->records[0]);
#else
                [[clang::musttail]] return nb->records[0].handler(c,&nb->records[0]);
#endif
            }
        }
    }
#endif
    NW_VU1_LINK_STAT(FinishAfterEnd);
    finish(c,Pipeline::Reason::Complete);
}
#if NW_NOJIT_VU1_CACHED_EBIT
inline void endEbit(Context& c,const Record*){
    finish(c,Pipeline::Reason::Complete);
    if(c.result.reason==Pipeline::Reason::Complete)NWVU1RunEbitTail(*c.vu);
}
#endif
#if NW_NOJIT_VU1_CACHED_XGKICK
inline void endKick(Context& c,const Record*){finish(c,Pipeline::Reason::Complete);}
#endif
template<unsigned Retired,unsigned Enqueue,auto Provider
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    ,bool Deferred=false
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    ,bool Headers=false
#endif
    ,bool Plain=false
#if NW_NOJIT_VU1_LEAN5
    ,bool SimpleArithmetic=false,unsigned RetirementKind=4
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    ,bool Scheduled=false
#endif
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    ,unsigned Special=0
#endif
>
static void pair(Context& c,const Record* r){
#if NW_NOJIT_VU1_LEAN5
    static_assert(RetirementKind==4||Retired==1);
    static_assert(!SimpleArithmetic||(Deferred&&Headers&&Plain));
#endif
#if NW_NOJIT_VU1_LEAN_PAIR
    if(!c.unbounded){
#endif
    if(c.vu->cycle-c.base>=c.budget){finish(c,Pipeline::Reason::Budget);return;}
#if NW_NOJIT_VU1_CACHED_BRANCH
    if(!Plain&&(r->enqueueFlags&0x40u)&&r->issueOffset>=c.budget){finish(c,Pipeline::Reason::Budget);return;}
#endif
#if NW_NOJIT_VU1_LEAN_PAIR
    }
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
    if((r->registerMasks&KickIssue)&&c.vu->xgkickenable){finish(c,Pipeline::Reason::Budget);return;}
#endif
#if NW_NOJIT_VU1_CACHED_FDIV_EFU
#if NW_NOJIT_VU1_PLANNED_STALL
    if(!Plain&&(r->mathIndex&NW_VU1_STALL_BIT)){
        if((r->enqueueFlags&0x20u)&&c.vu->efu.enable)c.vu->efu.Cycle-=1;
    } else
#endif
#if NW_NOJIT_VU1_LEAN_PAIR
    if(!Plain&&(r->enqueueFlags&0x30u)&&(((r->enqueueFlags>>4)&3u)&c.pending)){
#else
    if(((r->enqueueFlags&0x10u)&&c.vu->fdiv.enable)||((r->enqueueFlags&0x20u)&&c.vu->efu.enable)){
#endif
        finish(c,Pipeline::Reason::Budget);return;
    }
#endif
#if NW_NOJIT_VU1_PENDING_LIVE_EXIT
#if NW_NOJIT_VU1_LEAN_PAIR
    bool matureQ=false,matureP=false;
    if(c.pending){
        const u64 stepCycle=c.base+r->issueOffset;
        matureQ=(c.pending&1u)&&(stepCycle-c.vu->fdiv.sCycle)>=c.vu->fdiv.Cycle;
        matureP=(c.pending&2u)&&(stepCycle-c.vu->efu.sCycle)>=c.vu->efu.Cycle;
    }
#else
    const u64 stepCycle=c.base+r->issueOffset;
    const bool matureQ=c.vu->fdiv.enable&&(stepCycle-c.vu->fdiv.sCycle)>=c.vu->fdiv.Cycle;
    const bool matureP=c.vu->efu.enable&&(stepCycle-c.vu->efu.sCycle)>=c.vu->efu.Cycle;
#endif
#if !NW_NOJIT_VU1_PENDING_LIVE_INLINE
    if(matureQ||matureP){finish(c,Pipeline::Reason::Budget);return;}
#endif
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
    NWVU1PairShapes::Hit(r->shapeCounter,c.pending,!c.unbounded);
#endif
#if NW_NOJIT_VU1_LEAN3
    VURegs& v=*c.vu;v.cycle=c.base+r->issueOffset;
    if(!Plain&&(r->enqueueFlags&0x40u))v.VI[REG_TPC].UL=r->bytePC+8;
#else
    VURegs& v=*c.vu;v.cycle=c.base+r->issueOffset;v.VI[REG_TPC].UL=r->bytePC+8;
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    if constexpr(Headers){
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
        if constexpr(!Scheduled){
            if(c.flags2Enabled){MaterializeFlags2(c,r);c.flags2Begin=r+1;}
        }
        if(!Scheduled||!c.flags2Enabled)
#endif
        for(unsigned n=0;n<Retired;n++)Pipeline::PublishPrepared(v,(r->firstRetire+n)&3,
            
#if NW_NOJIT_VU1_LEAN5
            RetirementKind<4?RetirementKind:
#endif
            (r->mathIndex>>(NW_VU1_PAIR_BITS+2*n))&3u);
    } else
#endif
    for(unsigned n=0;n<Retired;n++)Pipeline::Publish(v,(r->firstRetire+n)&3);
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    if constexpr(Deferred) {
#if !NW_NOJIT_VU1_LEAN2
        c.pendingControls=u16(r->controls);
#endif
#if NW_NOJIT_VU1_PENDING_QP
        if(r->enqueueFlags&0x10u)Pipeline::PublishQ(v);
        if(r->enqueueFlags&0x20u)Pipeline::PublishP(v);
#endif
    } else {
#endif
#if NW_NOJIT_VU1_PENDING_QP
    FmacControls(v,u16(r->controls));
    if(r->enqueueFlags&0x10u)Pipeline::PublishQ(v);
    if(r->enqueueFlags&0x20u)Pipeline::PublishP(v);
    IaluControls(v,u16(r->controls));
#else
    controls(v,u16(r->controls));
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    }
#endif
#if NW_NOJIT_VU1_PENDING_LIVE_INLINE
    if(matureQ){
        v.fdiv.enable=0;v.VI[REG_Q].UL=v.fdiv.reg.UL;
        v.VI[REG_STATUS_FLAG].UL=(v.VI[REG_STATUS_FLAG].UL&0xFCF)|(v.fdiv.statusflag&0xC30);
#if NW_NOJIT_VU1_LEAN_PAIR
        c.pending&=u8(~1u);
#endif
    }
    if(matureP){v.efu.enable=0;v.VI[REG_P].UL=v.efu.reg.UL;
#if NW_NOJIT_VU1_LEAN_PAIR
        c.pending&=u8(~2u);
#endif
    }
#endif
#if NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    if constexpr(Special&2u){
        if(v.xgkickenable)_vuXGKICKTransfer((v.cycle-v.xgkicklastcycle)-1,false);
    }
#endif
    if(v.VIBackupCycles)v.VIBackupCycles-=std::min(r->backupDelta,v.VIBackupCycles);
#if NW_NOJIT_VU1_LEAN4
    if(!(
#if NW_NOJIT_VU1_LEAN5
        SimpleArithmetic?NWVU1CachedSimple(c.arithmeticUser,v,r->action):
#endif
        Headers?NWVU1CachedDirect(c.arithmeticUser,v,r->action):
        Invoke<Provider>(c.arithmeticUser,v,r->mathIndex))){
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
        if constexpr(Headers)RecoverFlags2(&c);
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
        if constexpr(Headers)RecoverStaticFlags(&c);
#endif
        if constexpr(Headers)MaterializeHeaders(c);
#elif NW_NOJIT_VU1_DEFERRED_HEADERS
    if(!Invoke<Provider>(c.arithmeticUser,v,Headers?(r->mathIndex&NW_VU1_PAIR_MASK):r->mathIndex)){
        if constexpr(Headers)MaterializeHeaders(c);
#else
    if(!Invoke<Provider>(c.arithmeticUser,v,r->mathIndex)){
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
        if constexpr(Deferred)controls(v,
#if NW_NOJIT_VU1_LEAN5
            c.last?u16(c.last->controls>>16):
#endif
            c.pendingControls);
#endif
#if NW_NOJIT_VU1_LEAN2
        Progress(c);
#endif
        c.result={Pipeline::Reason::ActionFault,c.completed};return;
    }
#if NW_NOJIT_VU1_LEAN_PAIR
    if(false){
#else
    if(v.cycle!=c.base+r->issueOffset){
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
        if constexpr(Headers)MaterializeHeaders(c);
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
        if constexpr(Deferred)controls(v,
#if NW_NOJIT_VU1_LEAN5
            c.last?u16(c.last->controls>>16):
#endif
            c.pendingControls);
#endif
        c.result={Pipeline::Reason::ExitFault,c.completed};return;}
    if constexpr(Enqueue&1){
#if NW_NOJIT_VU1_DEFERRED_HEADERS
        if constexpr(Headers){
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
            if(Scheduled&&c.flags2Enabled){
                static_assert(offsetof(VURegs,statusflag)==offsetof(VURegs,macflag)+sizeof(u32));
                std::memcpy(&c.flags2Payloads[r->mathIndex&NW_VU1_PAIR_MASK],&v.macflag,sizeof(u64));
            }else{
#endif
#if NW_NOJIT_VU1_LEAN5
            const unsigned slotIndex=r->fmacSlot;
            auto& slot=v.fmac[slotIndex];
#else
            auto& slot=v.fmac[r->fmacSlot];
#endif
            slot.macflag=v.macflag;slot.statusflag=v.statusflag;slot.clipflag=v.clipflag;
#if NW_NOJIT_VU1_LEAN5
            c.lastWriter[slotIndex]=r;
#if NW_NOJIT_VU1_BLOCK_CHAIN
            c.lastBase[slotIndex]=c.base;
#endif
#else
            c.lastWriter[r->fmacSlot]=r;
#if NW_NOJIT_VU1_BLOCK_CHAIN
            c.lastBase[r->fmacSlot]=c.base;
#endif
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
            }
#endif
        } else {
#endif
        auto& slot=v.fmac[r->fmacSlot];std::memset(&slot,0,sizeof(slot));
        slot.regupper=r->registerMasks&31;slot.reglower=(r->registerMasks>>5)&31;
        slot.xyzwupper=(r->registerMasks>>10)&15;slot.xyzwlower=(r->registerMasks>>14)&15;
        slot.flagreg=int(r->flagreg);slot.sCycle=v.cycle;slot.Cycle=4;
        slot.macflag=v.macflag;slot.statusflag=v.statusflag;slot.clipflag=v.clipflag;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
        }
#endif
    }
    if constexpr(Enqueue&2){
        auto& slot=v.ialu[(r->enqueueFlags>>2)&3];
        static_assert(sizeof(slot.reg)==sizeof(r->ialuReg));
        std::memcpy(&slot.reg,&r->ialuReg,sizeof(slot.reg));
        slot.sCycle=v.cycle;slot.Cycle=u32(r->ialuCycle);
    }
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
#if NW_NOJIT_VU1_LEAN5
    if constexpr(!Deferred)
#else
    if constexpr(Deferred)c.pendingControls=u16(r->controls>>16);
    else
#endif
#endif
    controls(v,u16(r->controls>>16));
#if NW_NOJIT_VU1_CACHED_FDIV_EFU
    if(!Plain&&(r->enqueueFlags&0x80u)){
        if(r->enqueueFlags&0x10u){
            v.fdiv.enable=1;v.fdiv.sCycle=v.cycle;v.fdiv.Cycle=u32(r->ialuCycle);
            v.fdiv.reg.F=v.q.F;v.fdiv.statusflag=v.statusflag;
#if NW_NOJIT_VU1_LEAN_PAIR
            c.pending|=1u;
#endif
        } else {
            v.efu.enable=1;v.efu.sCycle=v.cycle;v.efu.Cycle=u32(r->ialuCycle);v.efu.reg.UL=v.p.UL;
#if NW_NOJIT_VU1_LEAN_PAIR
            c.pending|=2u;
#endif
        }
    }
#endif
#if NW_NOJIT_VU1_LEAN2
    c.last=r;
    if(!Plain&&((r->enqueueFlags&0x40u)||(r->mathIndex&NW_VU1_DELAY_BIT))){
        if(v.branch>0){
            if(v.branch--==1){v.VI[REG_TPC].UL=v.branchpc;c.takenPC=v.branchpc;c.taken=true;}
        }
    }
#else
    c.issueOffset=r->issueOffset;c.expectedPC=r->bytePC+8;c.expectedID=r->afterID;++c.completed;
#endif
#if NW_NOJIT_VU1_CACHED_BRANCH && !NW_NOJIT_VU1_LEAN2
    if(v.branch>0){
        if(v.branch--==1){v.VI[REG_TPC].UL=v.branchpc;c.expectedPC=v.branchpc;}
    }
#endif
#if NW_NOJIT_VU1_CACHED_EBIT
    if constexpr(Special&1u)v.ebit=1;
#endif
#if NW_NOJIT_VU1_CACHED_BLOCK_DIAGNOSTICS
    if(c.observe)c.observe(c.observer,v,c.completed-1);
#endif
    const Record* next=r+1;
    [[clang::musttail]] return next->handler(c,next);
}
#if NW_NOJIT_VU1_LEAN5
template<auto Provider,unsigned R,unsigned K=4>
Handler selectSimple(unsigned enqueue){
    switch(enqueue){
    case 0:return pair<R,0,Provider,true,true,true,true,K>;
    case 1:return pair<R,1,Provider,true,true,true,true,K>;
    case 2:return pair<R,2,Provider,true,true,true,true,K>;
    case 3:return pair<R,3,Provider,true,true,true,true,K>;
    default:return nullptr;
    }
}
template<auto Provider>
Handler selectSimple(unsigned retired,unsigned enqueue,unsigned kind){
    switch(retired){
    case 0:return selectSimple<Provider,0>(enqueue);
    case 1:switch(kind){
        case 0:return selectSimple<Provider,1,0>(enqueue);
        case 1:return selectSimple<Provider,1,1>(enqueue);
        case 2:return selectSimple<Provider,1,2>(enqueue);
        case 3:return selectSimple<Provider,1,3>(enqueue);
        default:return nullptr;
    }
    case 2:return selectSimple<Provider,2>(enqueue);
    case 3:return selectSimple<Provider,3>(enqueue);
    case 4:return selectSimple<Provider,4>(enqueue);
    default:return nullptr;
    }
}
#endif
#if NW_NOJIT_VU1_LEAN4
template<auto Provider>
Handler selectPlain(unsigned retired,unsigned enqueue){
#define NWVU1_PLAIN(R) switch(enqueue){case 0:return pair<R,0,Provider,true,true,true>;case 1:return pair<R,1,Provider,true,true,true>;\
    case 2:return pair<R,2,Provider,true,true,true>;case 3:return pair<R,3,Provider,true,true,true>;default:return nullptr;}
    switch(retired){case 0:NWVU1_PLAIN(0) case 1:NWVU1_PLAIN(1) case 2:NWVU1_PLAIN(2) case 3:NWVU1_PLAIN(3) case 4:NWVU1_PLAIN(4) default:return nullptr;}
#undef NWVU1_PLAIN
}
#endif
template<unsigned Retired,auto Provider
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    ,bool Deferred=false
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    ,bool Headers=false
#endif
>
Handler select(unsigned enqueue){
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    if constexpr(Headers){
        static_assert(Deferred);
        switch(enqueue){case 0:return pair<Retired,0,Provider,true,true>;case 1:return pair<Retired,1,Provider,true,true>;case 2:return pair<Retired,2,Provider,true,true>;case 3:return pair<Retired,3,Provider,true,true>;default:return nullptr;}
    }
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    if constexpr(Deferred) {
        switch(enqueue){case 0:return pair<Retired,0,Provider,true>;case 1:return pair<Retired,1,Provider,true>;case 2:return pair<Retired,2,Provider,true>;case 3:return pair<Retired,3,Provider,true>;default:return nullptr;}
    }
#endif
    switch(enqueue){case 0:return pair<Retired,0,Provider>;case 1:return pair<Retired,1,Provider>;case 2:return pair<Retired,2,Provider>;case 3:return pair<Retired,3,Provider>;default:return nullptr;}
}
template<auto Provider,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    ,bool Deferred=false
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    ,bool Headers=false
#endif
>
inline bool Compile(const Pipeline::Plan& plan,Pool& pool,Block& output){
    if constexpr(!Enabled)return false;
    if(pool.active||!plan.count||plan.count>Pipeline::MaxPairs)return false;
#if NW_NOJIT_VU1_BUILD_INPLACE
    Block& b=output;
#if NW_NOJIT_VU1_RECORDS
    b.operationRecords=nullptr;
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    b.viBackupVariant=nullptr;
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    b.staticVariant=nullptr;
#endif
#if NW_VU1_BOOKKEEPING
    b.bookkeeping=nullptr;
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    b.flags2Replay=0;
#endif
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    b.tailSpecial=false;b.ebitPair=0xff;
#endif
#else
    Block b{};
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    b.ebitPair=0xff;
#endif
#endif
    b.count=plan.count;b.startPC=plan.startPC;b.poolEpoch=pool.epoch;b.provider=reinterpret_cast<ProviderKey>(Provider);
    b.entryID=pool.intern(plan.entry);if(b.entryID==Pool::Missing)return false;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    std::array<unsigned,4> kinds{};
    if constexpr(Headers){
        static_assert(Deferred);
        for(unsigned i=0;i<4;++i)kinds[i]=RetireKind(plan.entry.words[2+i*2]);
    }
#endif
    for(unsigned i=0;i<b.count;i++){
        const auto& step=plan.steps[i];const auto& h=step.fmacHeader;auto& r=b.records[i];
#if NW_NOJIT_VU1_BUILD_INPLACE
        r={};
#endif
        if(step.retireCount>4||step.issueOffset>Pipeline::ClockMargin)return false;
        if(step.enqueueFmac&&(h.Cycle!=4||h.regupper>31||h.reglower>31||(h.xyzwupper|h.xyzwlower)&~15u))return false;
        if(step.enqueueIalu&&(step.ialuHeader.Cycle==0||step.ialuHeader.Cycle>Pipeline::MaxLatency||step.ialuSlot>3))return false;
        const unsigned mode=(step.enqueueFmac?1:0)|(step.enqueueIalu?2:0);
#if NW_NOJIT_VU1_DEFERRED_HEADERS
        if constexpr(Headers){
            switch(step.retireCount){
            case 0:r.handler=select<0,Provider,true,true>(mode);break;case 1:r.handler=select<1,Provider,true,true>(mode);break;
            case 2:r.handler=select<2,Provider,true,true>(mode);break;case 3:r.handler=select<3,Provider,true,true>(mode);break;case 4:r.handler=select<4,Provider,true,true>(mode);break;
            }
        } else
#endif
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
        if constexpr(Deferred) {
            switch(step.retireCount){
            case 0:r.handler=select<0,Provider,true>(mode);break;case 1:r.handler=select<1,Provider,true>(mode);break;
            case 2:r.handler=select<2,Provider,true>(mode);break;case 3:r.handler=select<3,Provider,true>(mode);break;case 4:r.handler=select<4,Provider,true>(mode);break;
            }
        } else {
#endif
        switch(step.retireCount){
        case 0:r.handler=select<0,Provider>(mode);break;case 1:r.handler=select<1,Provider>(mode);break;
        case 2:r.handler=select<2,Provider>(mode);break;case 3:r.handler=select<3,Provider>(mode);break;case 4:r.handler=select<4,Provider>(mode);break;
        }
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
        }
#endif
        r.issueOffset=u32(step.issueOffset);r.bytePC=b.startPC+i*8;r.mathIndex=u16(i);
        r.registerMasks=h.regupper|(h.reglower<<5)|(h.xyzwupper<<10)|(h.xyzwlower<<14);r.flagreg=u32(h.flagreg);
#if NW_NOJIT_VU1_RECORDS_KICK
        if(plan.pairs[i].lower.pipe==VUPIPE_XGKICK)r.registerMasks|=KickIssue;
#endif
        r.controls=u32(controls(step.beforeMath))|(u32(controls(step.afterMath))<<16);
        r.firstRetire=step.retireCount?step.retireSlots[0]:0;r.backupDelta=step.backupDelta;r.fmacSlot=step.fmacSlot;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
        if constexpr(Headers){
            for(unsigned n=0;n<step.retireCount;++n)
                r.mathIndex|=u16(kinds[(r.firstRetire+n)&3]<<(NW_VU1_PAIR_BITS+2*n));
            if(step.enqueueFmac)kinds[r.fmacSlot]=RetireKind(r.flagreg);
        }
#endif
        r.afterID=pool.intern(step.exit);if(r.afterID==Pool::Missing)return false;
        r.enqueueFlags=u8(mode|(unsigned(step.ialuSlot)<<2));
#if NW_NOJIT_VU1_CACHED_FDIV_EFU
        {
            const auto& lo=plan.pairs[i].lower;
            if(lo.pipe==VUPIPE_FDIV||lo.pipe==VUPIPE_EFU){
                if(step.enqueueIalu)return false;
                const bool fdiv=lo.pipe==VUPIPE_FDIV;
                r.enqueueFlags|=fdiv?0x10u:0x20u;
                if(lo.VIwrite&(fdiv?(1u<<REG_Q):(1u<<REG_P))){r.enqueueFlags|=0x80u;r.ialuCycle=lo.cycles;}
#if NW_NOJIT_VU1_PLANNED_STALL
                if(fdiv?step.knownFdiv:step.knownEfu)r.mathIndex|=NW_VU1_STALL_BIT;
#endif
            }
        }
#endif
#if NW_NOJIT_VU1_CACHED_BRANCH
        if(plan.pairs[i].lower.pipe==VUPIPE_BRANCH){
            if(i+1!=b.count-1||plan.pairs[i+1].lower.pipe==VUPIPE_BRANCH)return false;
            r.enqueueFlags|=0x40u;
        }
#if NW_NOJIT_VU1_LEAN2
        if(i>0&&plan.pairs[i-1].lower.pipe==VUPIPE_BRANCH)r.mathIndex|=NW_VU1_DELAY_BIT;
#endif
#endif
#if NW_NOJIT_VU1_PENDING_QP
        r.enqueueFlags|=u8((step.retireQ?0x10u:0u)|(step.retireP?0x20u:0u));
#endif
        if(step.enqueueIalu){std::memcpy(&r.ialuReg,&step.ialuHeader.reg,sizeof(r.ialuReg));r.ialuCycle=step.ialuHeader.Cycle;}
#if NW_NOJIT_VU1_LEAN4
        if constexpr(Headers){
            if(!(r.enqueueFlags&0xF0u)&&!(r.mathIndex&NW_VU1_FLOW_BITS))
                r.handler=selectPlain<Provider>(step.retireCount,mode);
        }
#endif
    }
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    b.ownedControls=Deferred;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    b.ownedHeaders=Headers;
#endif
#endif
#if NW_NOJIT_VU1_BUILD_INPLACE
    b.records[b.count]={};b.records[b.count].handler=end;return true;
#else
    b.records[b.count].handler=end;output=b;return true;
#endif
}
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
template<auto Provider,unsigned S,unsigned R>
Handler selectTail(unsigned enqueue){
#define NWVU1_TAIL(E) pair<R,E,Provider,true,true,false,false,4 \
    NWVU1_TAIL_SCHEDULED ,S>
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
#define NWVU1_TAIL_SCHEDULED ,false
#else
#define NWVU1_TAIL_SCHEDULED
#endif
    switch(enqueue){case 0:return NWVU1_TAIL(0);case 1:return NWVU1_TAIL(1);
        case 2:return NWVU1_TAIL(2);case 3:return NWVU1_TAIL(3);default:return nullptr;}
#undef NWVU1_TAIL
#undef NWVU1_TAIL_SCHEDULED
}
template<auto Provider,unsigned S>
Handler selectTail(unsigned retired,unsigned enqueue){
    switch(retired){case 0:return selectTail<Provider,S,0>(enqueue);case 1:return selectTail<Provider,S,1>(enqueue);
        case 2:return selectTail<Provider,S,2>(enqueue);case 3:return selectTail<Provider,S,3>(enqueue);
        case 4:return selectTail<Provider,S,4>(enqueue);default:return nullptr;}
}
template<auto Provider>
void BindTailRecords(const Pipeline::Plan& plan,Block& b){
#if NW_NOJIT_VU1_CACHED_XGKICK
    bool kick=(plan.entry.words[0]&Pipeline::KickFlight)!=0;
#endif
    for(unsigned i=0;i<b.count;++i){
        unsigned special=0;
#if NW_NOJIT_VU1_RECORDS_KICK
        special|=2u;
#endif
#if NW_NOJIT_VU1_CACHED_EBIT
        if(plan.pairs[i].upperRaw&0x40000000u){special|=1u;b.ebitPair=u8(i);}
#endif
#if NW_NOJIT_VU1_CACHED_XGKICK
        if(kick)special|=2u;
        if(plan.pairs[i].lower.pipe==VUPIPE_XGKICK){kick=true;b.tailSpecial=true;}
#endif
        auto& r=b.records[i];const unsigned mode=r.enqueueFlags&3u,retired=plan.steps[i].retireCount;
        switch(special){case 1:r.handler=selectTail<Provider,1>(retired,mode);break;
            case 2:r.handler=selectTail<Provider,2>(retired,mode);break;
            case 3:r.handler=selectTail<Provider,3>(retired,mode);break;}
#if NW_NOJIT_VU1_RECORDS_KICK
        b.tailSpecial|=(special&1u)!=0;
#else
        b.tailSpecial|=special!=0;
#endif
    }
#if NW_NOJIT_VU1_CACHED_XGKICK
    if(kick){b.tailSpecial=true;b.records[b.count].handler=endKick;}
#endif
#if NW_NOJIT_VU1_CACHED_EBIT
    if(b.count>=2&&(plan.pairs[b.count-2].upperRaw&0x40000000u)){
        b.tailSpecial=true;b.records[b.count].handler=endEbit;
    }
#endif
}
#endif
template<auto Provider,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS,class Observer=Pipeline::NoObserver>
Pipeline::Result RunFromPackedEntry(const Block& block,VURegs& v,u64 budget,Pool& pool,void* user,
    const Pipeline::Signature& entry,Observer observer={},bool tracing=false,
    Pipeline::Signature* verifiedExit=nullptr){
    if constexpr(!Enabled)return {Pipeline::Reason::Rejected,0};
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
    if(block.ownedControls)return {Pipeline::Reason::Rejected,0};
#endif
    if(tracing||pool.active||block.poolEpoch!=pool.epoch||block.entryID>=pool.count||!block.count||block.count>Pipeline::MaxPairs||
       block.provider!=reinterpret_cast<ProviderKey>(Provider)||!Provider||v.cycle>~u64(0)-Pipeline::ClockMargin||v.VI[REG_TPC].UL!=block.startPC||
       entry!=pool.values[block.entryID])return {Pipeline::Reason::Rejected,0};
    Context c{};c.vu=&v;c.block=&block;c.pool=&pool;c.base=v.cycle;c.budget=budget;
    c.arithmeticUser=user;c.verifiedExit=verifiedExit;
    c.expectedPC=block.startPC;c.expectedID=block.entryID;
#if NW_NOJIT_VU1_LEAN_PAIR
    c.pending=u8((v.fdiv.enable?1u:0u)|(v.efu.enable?2u:0u));
    c.unbounded=block.records[block.count-1].issueOffset<budget;
#if NW_NOJIT_VU1_RECORDS_STATS
    CountRecordsEntry(c);
#endif
#endif
#if NW_NOJIT_VU1_CACHED_BLOCK_DIAGNOSTICS
    c.observer=&observer;c.observe=[](void* opaque,const VURegs& state,unsigned i){(*static_cast<Observer*>(opaque))(state,i);};
#else
    (void)observer;
#endif
    struct Guard {Pool& p;Guard(Pool& p):p(p){p.active=true;}~Guard(){p.active=false;}} guard(pool);
    block.records[0].handler(c,&block.records[0]);return c.result;
}
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
template<auto Provider,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS>
inline bool CompileOwned(const Pipeline::Plan& plan,Pool& pool,Block& out){
    return Compile<Provider,Enabled,true>(plan,pool,out);
}
#if NW_NOJIT_VU1_DEFERRED_HEADERS
template<auto Provider,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS>
inline bool CompileOwnedHeaders(const Pipeline::Plan& plan,Pool& pool,Block& out){
    return Compile<Provider,Enabled,true,true>(plan,pool,out);
}
#endif
template<auto Provider,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS>
Pipeline::Result TrustedOwnedRunFromPackedEntry(const Block& block,VURegs& v,u64 budget,
    Pool& pool,void* user,const Pipeline::Signature& entry,bool tracing=false,
    Pipeline::Signature* verifiedExit=nullptr,bool entryIdentityProven=false
#if NW_NOJIT_VU1_BLOCK_CHAIN
    ,const Block* (*link)(Context&,u32,StateID)=nullptr
#endif
    ){
    if constexpr(!Enabled)return {Pipeline::Reason::Rejected,0};
    if(!block.ownedControls||tracing||pool.active||block.poolEpoch!=pool.epoch||
       block.entryID>=pool.count||!block.count||block.count>Pipeline::MaxPairs||
       block.provider!=reinterpret_cast<ProviderKey>(Provider)||!Provider||
       v.cycle>~u64(0)-Pipeline::ClockMargin||v.VI[REG_TPC].UL!=block.startPC||
       (!entryIdentityProven&&entry!=pool.values[block.entryID]))return {Pipeline::Reason::Rejected,0};
    Context c{};c.vu=&v;c.block=&block;c.pool=&pool;c.base=v.cycle;c.budget=budget;
    c.arithmeticUser=user;c.verifiedExit=verifiedExit;
    c.expectedPC=block.startPC;c.expectedID=block.entryID;
#if NW_NOJIT_VU1_LEAN_PAIR
    c.pending=u8((v.fdiv.enable?1u:0u)|(v.efu.enable?2u:0u));
    c.unbounded=block.records[block.count-1].issueOffset<budget;
#if NW_NOJIT_VU1_RECORDS_STATS
    CountRecordsEntry(c);
#endif
#endif
    c.pendingControls=u16(entry.words[0]);c.deferredControls=true;
#if NW_NOJIT_VU1_BLOCK_CHAIN
    c.link=link;c.budgetEnd=v.cycle+budget;
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    c.deferredHeaders=block.ownedHeaders;
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    BeginFlags2(c);
    if(c.deferredHeaders)NWVU1CachedFlags2Bind(user,&c);
    struct Flags2Binding {void* user;bool bound;
        ~Flags2Binding(){if(bound)NWVU1CachedFlags2Bind(user,nullptr);}
    } flags2Binding{user,c.deferredHeaders};
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    BeginStaticFlags(c);
    if(c.deferredHeaders)NWVU1CachedStaticFlagsBind(user,&c);
    struct StaticFlagsBinding {void* user;bool bound;
        ~StaticFlagsBinding(){if(bound)NWVU1CachedStaticFlagsBind(user,nullptr);}
    } staticFlagsBinding{user,c.deferredHeaders};
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    BeginVIBackup(c);
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    if(c.block->uarchBegin)c.block->uarchBegin(c);
#endif
    struct Guard {Pool& p;Guard(Pool& p):p(p){p.active=true;}~Guard(){p.active=false;}} guard(pool);
#if NW_NOJIT_VU1_STATIC_FLAGS || NW_NOJIT_VU1_VI_BACKUP_ELIDE
    c.block->records[0].handler(c,&c.block->records[0]);return c.result;
#else
    block.records[0].handler(c,&block.records[0]);return c.result;
#endif
}
#endif
template<auto Provider,bool Enabled=NW_NOJIT_VU1_CACHED_BLOCKS,class Observer=Pipeline::NoObserver>
Pipeline::Result Run(const Block& block,VURegs& v,u64 budget,Pool& pool,void* user,Observer observer={},bool tracing=false){
    if constexpr(!Enabled)return {Pipeline::Reason::Rejected,0};
    Pipeline::Signature entry{};
    if(!Pipeline::Pack(v,entry))return {Pipeline::Reason::Rejected,0};
    return RunFromPackedEntry<Provider,Enabled>(block,v,budget,pool,user,entry,observer,tracing);
}
}

#endif
