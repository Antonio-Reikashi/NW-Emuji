// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
#if defined(NW_NOJIT_VU1_HOT_ARENA) && NW_NOJIT_VU1_HOT_ARENA
#include "NWVU1HotArena.h"
#endif
#if NW_NOJIT_VU1_RECORDS_FAST
#include <memory>
#endif
namespace NWVU1Records {
namespace C=NWVU1CachedCommands;
namespace P=NWVU1CachedPipeline;
using Context=C::Context;struct Record;
using Handler=C::Handler;
struct alignas(8) Record {
    Handler handler{};
    const void* body{};
    u32 cycleOff{};
    u16 age{};u8 slot{},reserved{};
    u64 aux{};
};
static_assert(sizeof(Record)==32);
#if NW_NOJIT_VU1_RECORDS_FAST
struct FastRecord;
using FastHandler=void(*)(Context&,const FastRecord*,VURegs*,u8*,u64,u64);
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
struct SlimPacket { u8 fs{},ft{},fd{},guestMask{};u16 operandOffset{},destinationOffset{}; };
struct alignas(8) FastRecord {
    FastHandler handler{};
    union {u64 aux{};struct {u32 ialuReg,ialuCycle;};};
    u16 cycleOff{},age{},slotOffset{},bytePC{};
    SlimPacket packet{};
};
static_assert(sizeof(FastRecord)==32);
struct alignas(8) BuildRecord {
#else
struct FastRecord;
using BuildRecord=FastRecord;
struct alignas(8) FastRecord {
#endif
    FastHandler handler{};
    u32 cycleOff{};u16 age{},slotOffset{};
    u64 aux{};
    union {u32 bytePC{};u32 ialuReg;};u32 ialuCycle{};
    NWVU1CachedArithmetic::Packet packet{};
#if NW_NOJIT_VU1_FAST_FOLD
    u8 Fuse() const {return u8(ialuCycle>>24);}
    void SetFuse(u8 bits){ialuCycle=(ialuCycle&0xffffffu)|(u32(bits)<<24);}
    u16 FoldSlot() const {return u16(aux>>48);}
    void SetFoldSlot(u16 offset){aux=(aux&0x0000ffffffffffffull)|(u64(offset)<<48);}
#endif
};
static_assert(sizeof(BuildRecord)==64);
#if defined(NW_NOJIT_VU1_HOT_ARENA) && NW_NOJIT_VU1_HOT_ARENA
using FastRecords=std::vector<BuildRecord,NWVU1HotArena::Allocator<BuildRecord>>;
#else
using FastRecords=std::vector<BuildRecord>;
#endif
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
using RunRecords=std::vector<FastRecord,NWVU1HotArena::Allocator<FastRecord>>;
#define NW_VU1_RUN(array) array##Run
#define NW_VU1_RUN_CODE(r) ((r)->ialuCycle)
#else
#define NW_VU1_RUN(array) array
#define NW_VU1_RUN_CODE(r) ((r)->packet.originalCode)
#endif
void RunFast(Context&);
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
struct HeaderState {
    std::array<const C::Record*,4> fmac{},ialu{};
    u16 publishOffset=0;bool recoverPublish=false;
};
#endif
struct Stream {
#if defined(NW_NOJIT_VU1_HOT_ARENA) && NW_NOJIT_VU1_HOT_ARENA
    static void* operator new(std::size_t size){
        if(void* p=NWVU1HotArena::g_streams.Take(size))return p;
        return ::operator new(size);
    }
    static void operator delete(void* p,std::size_t size){
        if(!NWVU1HotArena::g_streams.Give(p,size))::operator delete(p);
    }
#endif
    std::vector<Record> records;
#if NW_NOJIT_VU1_RECORDS_FAST
    FastRecords fast;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    RunRecords fastRun;std::vector<NWVU1CachedArithmetic::Packet> fastPackets;
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    std::vector<std::unique_ptr<HeaderState>> headers;
    unsigned erasedPublishes=0,erasedCaptures=0,erasedIalu=0;
#endif
    std::unique_ptr<C::Block> shortFused;
    std::vector<NWVU1CachedPair::Action> shortActions;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    FastRecords fastBounded;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    RunRecords fastBoundedRun;std::vector<NWVU1CachedArithmetic::Packet> fastBoundedPackets;
#endif
#endif
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
    FastRecords fastSafe;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    RunRecords fastSafeRun;std::vector<NWVU1CachedArithmetic::Packet> fastSafePackets;
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
    std::array<unsigned,NWVU1RecordsStats::KindCount> fastKindCounts{};
#endif
#endif
    C::Handler fallback{};
#if NW_NOJIT_VU1_RECORDS_STATS
    std::array<unsigned,NWVU1RecordsStats::KindCount> kindCounts{};
#endif
    std::array<const C::Record*,4> writers{};
    u16 finalAge{};
    u32 pendingKey{};
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    u32 exitPendingKey{};bool exitKeyValid=false;
#if defined(NW_NOJIT_VU1_EXIT_DESC) && NW_NOJIT_VU1_EXIT_DESC
    u32 exitFallPC{},exitIssue{};C::StateID exitAfterID{};
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    bool ialuFolded=false;
#if NW_NOJIT_VU1_RECORDS_KICK
    bool kickIaluFolded=false;
#endif
#endif
#endif
    bool branch=false;
#if NW_NOJIT_VU1_RECORDS_KICK
    bool issuesKick=false;
    std::vector<Record> kickRecords;
#if NW_NOJIT_VU1_RECORDS_FAST
    FastRecords kickFast;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    RunRecords kickFastRun;std::vector<NWVU1CachedArithmetic::Packet> kickFastPackets;
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    FastRecords kickFastBounded;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    RunRecords kickFastBoundedRun;std::vector<NWVU1CachedArithmetic::Packet> kickFastBoundedPackets;
#endif
#endif
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_EBIT
    bool ebit=false;
#endif
    unsigned qRetires=0,pRetires=0,issues=0,waits=0;
    unsigned publishes=0,deadPublishes=0,captures=0,deadCaptures=0;
};
}
