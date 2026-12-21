// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_NOJIT_VU1_CACHED_BLOCKS
#define NW_NOJIT_VU1_CACHED_BLOCKS 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_FAST_INDEX
#define NW_NOJIT_VU1_CACHED_FAST_INDEX 0
#endif
#if NW_NOJIT_VU1_CACHED_FAST_INDEX && !NW_NOJIT_VU1_CACHED_BLOCKS
#error Cached fast index requires the cached VU1 runner.
#endif
#ifndef NW_NOJIT_VU1_CACHED_LOI
#define NW_NOJIT_VU1_CACHED_LOI 0
#endif
#ifndef NW_NOJIT_VU1_CACHED_REJECT_MEMO
#define NW_NOJIT_VU1_CACHED_REJECT_MEMO 0
#endif
#ifndef NW_NOJIT_VU1_FAILED_BUILD_MEMO
#define NW_NOJIT_VU1_FAILED_BUILD_MEMO 0
#endif
#ifndef NW_NOJIT_VU1_EDELAY_TRIM
#define NW_NOJIT_VU1_EDELAY_TRIM 0
#endif
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO && (!NW_NOJIT_VU1_CACHED_REJECT_MEMO || \
    (defined(NW_NOJIT_VU1_CACHED_XGKICK) && NW_NOJIT_VU1_CACHED_XGKICK))
#error NW_NOJIT_VU1_FAILED_BUILD_MEMO requires CACHED_REJECT_MEMO and excludes CACHED_XGKICK.
#endif
#if NW_NOJIT_VU1_CACHED_BLOCKS
#if NW_NOJIT_VU1_CACHED_FAST_INDEX
#include "NWVU1CachedFastIndex.h"
#endif
#include <array>
#include <cstring>
#include <limits>
#include <span>
#include "NWVU1DispatchTables.h"
#include "NWVU1MetadataKnownTables.h"
#define NW_NOJIT_VU1_CACHED_ARITHMETIC 1
#include "NWVU1CachedArithmetic.inl"
#include "NWVU1CachedPair.inl"
#include "NWVU1CachedPipeline.h"
#include "NWVU1FallbackStats.h"
#include "NWVU1CachedCommands.h"
#include "NWVU1Frontend.h"
#include "NWVU1RebuildStats.h"
#include "NWDiagLog.h"
#if NW_VU1_BOOKKEEPING
#include "NWVU1BookkeepingData.h"
#endif
#if NW_NOJIT_VU1_RECORDS
#include <memory>
#include "NWVU1RecordsData.h"
#endif
#include "NWVU1CachedBlockEnd.h"
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
#include "NWVU1CachedFlagSchedule2.h"
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
#include "NWVU1CachedVIBackup.h"
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
#include <memory>
#include "NWVU1CachedStaticFlags.h"
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
#include "NWVU1CachedScopedBlock.h"
#endif

#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
bool NWVU1NormalExactAddSub();
#endif
namespace NWVU1CachedRunner {
namespace Pipeline = NWVU1CachedPipeline;
namespace Commands = NWVU1CachedCommands;
#ifndef NW_NOJIT_VU1_MICRO_KEEP
#define NW_NOJIT_VU1_MICRO_KEEP 0
#endif
#if NW_NOJIT_VU1_MICRO_KEEP && !(defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION)
#error NW_NOJIT_VU1_MICRO_KEEP requires NW_NOJIT_VU1_MICRO_GENERATION
#endif
#ifndef NW_VU1_CACHED_SETS
#define NW_VU1_CACHED_SETS (NW_NOJIT_VU1_PENDING_QP ? 1024 : 128)
#endif
static_assert((NW_VU1_CACHED_SETS & (NW_VU1_CACHED_SETS - 1)) == 0, "sets must be a power of two");
#ifndef NW_VU1_CACHED_WAYS
#define NW_VU1_CACHED_WAYS 4
#endif
static_assert(NW_VU1_CACHED_WAYS >= 1 && NW_VU1_CACHED_WAYS <= 32, "ways must be 1..32");
#ifndef NW_VU1_LINK_SLOTS
#define NW_VU1_LINK_SLOTS 2
#endif
static_assert(NW_VU1_LINK_SLOTS >= 2 && NW_VU1_LINK_SLOTS <= 8, "link slots must be 2..8");
#if NW_VU1_LINK_SLOTS > 2
#define NW_VU1_LINK_NEXT_SLOT continue
#else
#define NW_VU1_LINK_NEXT_SLOT return nullptr
#endif
#if NW_NOJIT_VU1_RECORDS_LONG
constexpr unsigned MaxPairs = Pipeline::MaxPairs, Sets = NW_VU1_CACHED_SETS, Ways = NW_VU1_CACHED_WAYS;
#else
constexpr unsigned MaxPairs = 32, Sets = NW_VU1_CACHED_SETS, Ways = NW_VU1_CACHED_WAYS;
#endif
struct ColdOps {
    static bool Tracing() { return TraceActive(EE.COP2); }
    static void TestUpper(VURegs& v, const _VURegsNum& r) { _vuTestUpperStalls(&v, &r); }
    static void TestLower(VURegs& v, const _VURegsNum& r) { _vuTestLowerStalls(&v, &r); }
    static void TestPipes(VURegs& v) { _vuTestPipes(&v); }
    static void ClearFMAC(VURegs& v) { _vuClearFMAC(&v); }
    static void AddUpper(VURegs& v, const _VURegsNum& r) { _vuAddUpperStalls(&v, &r); }
    static void AddLower(VURegs& v, const _VURegsNum& r) { _vuAddLowerStalls(&v, &r); }
};
struct Counters {
    u64 jobs{}, blocksBuilt{}, blocksExecuted{}, cacheHits{}, pairs{}, fallbacks{}, rawChecks{}, poolResets{}, faults{};
};
struct Entry {
#if NW_NOJIT_VU1_REBUILD_STATS
    unsigned invalidReason=NWVU1RebuildStats::Cold;
#endif
    u32 pc{}, count{};
    bool valid{};
#if NW_NOJIT_VU1_PLANNED_STALL
    bool needsKey{}, keyed{};
    Commands::StateID plainID{};
    u32 keyBits{};
#endif
#if defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION
    unsigned validatedGen{};
#if NW_NOJIT_VU1_MICRO_KEEP
    unsigned staleGen{};
#endif
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
    std::array<u32, MaxPairs * 8 / NWVU1MicroIdentity::LineBytes + 1> lines{};
#endif
#endif
    u64 validatedJob{}, age{};
#if NW_NOJIT_VU1_FAST_LINK
    u64 fastJob{}, fastPCID{};
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    const NWVU1Records::FastRecord* fastEntry{};
#if NW_NOJIT_VU1_RECORDS_KICK
    const NWVU1Records::FastRecord* kickFastEntry{};
#endif
    u32 fastPendingKey{},fastLastIssue{};
#endif
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
    std::array<struct Entry*, NW_VU1_LINK_SLOTS> succ{};
    std::array<u32, NW_VU1_LINK_SLOTS> succPC{};
#endif
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
    u32 certStamp{};
    std::array<struct Entry*, 2> memo{};
    std::array<u32, 2> memoPC{}, memoStamp{};
#endif
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    struct LinkSlot { u64 gen{}; struct Entry* next{}; const NWVU1Records::FastRecord* cursor[2]{}; u32 pc{},lastIssue{}; };
    std::array<LinkSlot, 2> link{};
#endif
    Commands::Block block{};
#if NW_NOJIT_VU1_RECORDS
    std::unique_ptr<NWVU1Records::Stream> operationRecords;
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    std::unique_ptr<Commands::Block> staticBlock;
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    std::unique_ptr<NWVU1CachedVIBackup::Variant> viBackup;
#endif
#if NW_VU1_BOOKKEEPING
    std::unique_ptr<NWVU1Bookkeeping::Variant> bookkeeping;
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    std::unique_ptr<NWVU1Bookkeeping::Variant> bookkeepingVI;
#endif
#endif
    Pipeline::Signature entry{};
#if defined(NW_NOJIT_VU1_COMPACT_ENTRY) && NW_NOJIT_VU1_COMPACT_ENTRY
    NWVU1HotArena::ColdArray<u32, MaxPairs * 2> words;
    NWVU1HotArena::ColdArray<NWVU1CachedPair::Action, MaxPairs> actions;
#else
    std::array<u32, MaxPairs * 2> words{};
    std::array<NWVU1CachedPair::Action, MaxPairs> actions{};
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
    NWStaticVuScopedNormal::Region scopedRegion{};
#endif
};
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
#endif
struct RejectMemo {
    u32 lower{}, upper{};
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    u32 lower2{}, upper2{};
    u8 pairs{};
#endif
    u8 cls{};
    bool valid{};
};
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
enum : u8 { RjOther, RjUpperFlags, RjUnknownUpper, RjUnknownLower, RjUpperPipe,
    RjFDIV, RjEFU, RjBranch, RjXGKICK, RjQP, RjLatency,
    RjTrimBranch, RjTrimEbit, RjStaticFirst, RjCount };
static const char* const RejectNames[RjCount] = {"other", "upper_flags", "unknown_upper",
    "unknown_lower", "upper_pipe", "fdiv", "efu", "branch", "xgkick", "qp", "latency",
    "build_trim_branch", "build_trim_ebit", "build_static_first"};
#else
enum : u8 { RjOther, RjUpperFlags, RjUnknownUpper, RjUnknownLower, RjUpperPipe,
    RjFDIV, RjEFU, RjBranch, RjXGKICK, RjQP, RjLatency, RjCount };
static const char* const RejectNames[RjCount] = {"other", "upper_flags", "unknown_upper",
    "unknown_lower", "upper_pipe", "fdiv", "efu", "branch", "xgkick", "qp", "latency"};
#endif
#endif
struct Store {
    std::array<Entry, Sets * Ways> entries{};
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
    std::array<RejectMemo, 0x4000u / 8u> rejects{};
    u64 rejectHits{}, packFallbacks{}, chainHits{}, endAttempts{}, endWithLegacyNext{};
    std::array<u64, RjCount> rejectByClass{};
#endif
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    u8 failMemoPairs{}, failMemoClass{};
#endif
    Commands::Pool pool{};
#if NW_NOJIT_VU1_QUIET_ENTRY
    NWVU1Frontend::QuietIDs quietIDs;
#endif
#if NW_NOJIT_VU1_CACHED_FAST_INDEX
    NWVU1CachedFastIndex::Table<Entry> direct;
#endif
    Counters counters{};
    u64 job{}, age{};
#if defined(NW_NOJIT_VU1_FAST_LINK_GEN) && NW_NOJIT_VU1_FAST_LINK_GEN
    unsigned jobGen{};
#endif
    bool active{}, announced{};
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    u64 linkGen{}, linkCert{};
#endif
#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
    bool exactAddSub{};
#endif
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
    u64 junctionEpoch{}, junctionCert{};
#endif
#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK
    bool diffNoChain{};
    bool lastKeyed{};
#endif
};
static Store store;

#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
inline void Invalidate();
#endif
class Job {
public:
    explicit Job(bool immutableOwner)
    {
        if (!immutableOwner || store.active || store.job == std::numeric_limits<u64>::max())
            return;
        if (VU1.VI[0].UL != 0 || VU1.VF[0].UL[0] != 0 || VU1.VF[0].UL[1] != 0 ||
            VU1.VF[0].UL[2] != 0 || VU1.VF[0].UL[3] != 0x3f800000u)
            return;
        arithmetic = NWVU1CachedArithmetic::Begin(VU1);
        if (!arithmetic.admitted)
            return;
#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
        if (const bool exact = NWVU1NormalExactAddSub(); exact != store.exactAddSub) {
            store.exactAddSub = exact;
            Invalidate();
        }
#endif
        store.active = admitted = true;
        ++store.job;
#if defined(NW_NOJIT_VU1_FAST_LINK_GEN) && NW_NOJIT_VU1_FAST_LINK_GEN
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
        store.jobGen = NWVU1MicroIdentity::contentId ? NWVU1MicroIdentity::contentId :
            (0x80000000u | (g_nwVU1MicroGeneration.load(std::memory_order_acquire) & 0x3fffffffu));
#else
        store.jobGen = g_nwVU1MicroGeneration.load(std::memory_order_acquire);
#endif
#endif
        ++store.counters.jobs;
        initialPairs = store.counters.pairs;
#if NW_NOJIT_VU1_QUIET_ENTRY
        Commands::StateID id;
        if(store.quietIDs.Get(VU1,store.pool,verifiedState,id)) {
            verifiedCycle=VU1.cycle;verifiedPC=VU1.VI[REG_TPC].UL;stateReady=true;
#if NW_NOJIT_VU1_CACHED_FAST_INDEX
            verifiedID=id;verifiedPoolEpoch=store.pool.epoch;
#endif
            NW_VU1_FB(QuietEntry);
        } else NW_VU1_FB(QuietBusy);
#endif
    }
    ~Job()
    {
        if (!admitted)
            return;
        if (store.counters.pairs != initialPairs &&
            (!store.announced || (store.counters.jobs & 0xffffu) == 0) && NWDiagPeriodic::Enabled()) {
#if NW_NOJIT_VU1_REBUILD_STATS
            if (!store.announced)
                Console.WriteLn("@@NW_VU1_STORE_LAYOUT@@ entry=%zu block=%zu action=%zu signature=%zu sets=%u ways=%u pool_capacity=%u",
                    sizeof(Entry), sizeof(Commands::Block), sizeof(NWVU1CachedPair::Action), sizeof(Pipeline::Signature),
                    static_cast<unsigned>(Sets), static_cast<unsigned>(Ways), static_cast<unsigned>(Commands::Pool::Capacity));
#endif
            store.announced = true;
            NW_DIAG_LINE("@@NW_CACHED_VU1_EXECUTED@@ codegen=0 jobs=%llu pairs=%llu blocks_executed=%llu cache_hits=%llu blocks_built=%llu raw_checks=%llu pool_resets=%llu faults=%llu",
                static_cast<unsigned long long>(store.counters.jobs),
                static_cast<unsigned long long>(store.counters.pairs),
                static_cast<unsigned long long>(store.counters.blocksExecuted),
                static_cast<unsigned long long>(store.counters.cacheHits),
                static_cast<unsigned long long>(store.counters.blocksBuilt),
                static_cast<unsigned long long>(store.counters.rawChecks),
                static_cast<unsigned long long>(store.counters.poolResets),
                static_cast<unsigned long long>(store.counters.faults));
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
            NW_DIAG_LINE("@@NW_CACHED_VU1_REJECT_MEMO@@ hits=%llu fallbacks=%llu pack_fallbacks=%llu",
                static_cast<unsigned long long>(store.rejectHits),
                static_cast<unsigned long long>(store.counters.fallbacks),
                static_cast<unsigned long long>(store.packFallbacks));
            for (unsigned c = 0; c < RjCount; ++c)
                if (store.rejectByClass[c])
                    NW_DIAG_LINE("@@NW_CACHED_VU1_REJECT_CLASS@@ class=%s hits=%llu", RejectNames[c],
                        static_cast<unsigned long long>(store.rejectByClass[c]));
#endif
        }
        store.active = false;
    }
    Job(const Job&) = delete;
    bool admitted{};
#if NW_NOJIT_VU_SCOPED_NORMAL
    NWStaticVuScopedNormal::Slot scopedSlot;
#endif
    NWVU1CachedArithmetic::Context arithmetic{};
    Pipeline::Signature verifiedState{};
    u64 verifiedCycle{};
    u32 verifiedPC{};
    bool stateReady{};
#if NW_NOJIT_VU1_CACHED_FAST_INDEX
    Commands::StateID verifiedID=Commands::Pool::Missing;
    u64 verifiedPoolEpoch{};
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
    Entry* lastEntry{};
#endif
private:
    u64 initialPairs{};
};
#if NW_NOJIT_VU1_BLOCK_CHAIN
struct Invocation { Entry* entry; Job* job; unsigned chainPairs = 0, chainBlocks = 0;
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    u64 recordsAge{},recordsHits{};
#endif
};
#if NW_NOJIT_VU1_LEAN4
}
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
inline void NWVU1CachedFlags2Bind(void* user,void* context){
    auto& a=static_cast<NWVU1CachedRunner::Invocation*>(user)->job->arithmetic;
    a.flags2User=context;
    a.flags2Recover=context?NWVU1CachedCommands::RecoverFlags2:nullptr;
}
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
inline void NWVU1CachedStaticFlagsBind(void* user,void* context){
    auto& a=static_cast<NWVU1CachedRunner::Invocation*>(user)->job->arithmetic;
    a.staticFlagsUser=context;
    a.staticFlagsRecover=context?NWVU1CachedCommands::RecoverStaticFlags:nullptr;
}
#endif
#if NW_NOJIT_VU1_LEAN5
[[gnu::always_inline]] inline bool NWVU1CachedSimple(void* user,VURegs& vu,const void* action){
    auto& call=*static_cast<NWVU1CachedRunner::Invocation*>(user);
    const auto& p=*static_cast<const NWVU1CachedPair::Action*>(action);
    if(p.arithmetic.execute(call.job->arithmetic,p.arithmetic)==NWVU1CachedArithmetic::Route::Rejected){
        vu.code=p.upper;return false;
    }
    vu.code=p.lower;p.lowerLeaf();return true;
}
#endif
#if defined(NW_NOJIT_VU1_OUTLINE_EXEC) && NW_NOJIT_VU1_OUTLINE_EXEC
[[gnu::noinline]] bool NWVU1CachedDirect(void* user, VURegs& vu, const void* action)
#else
inline bool NWVU1CachedDirect(void* user, VURegs& vu, const void* action)
#endif
{
    auto& call = *static_cast<NWVU1CachedRunner::Invocation*>(user);
    return NWVU1CachedPair::Execute(vu, *static_cast<const NWVU1CachedPair::Action*>(action), call.job->arithmetic);
}
#include "NWVU1FusedPairs.h"
#if NW_NOJIT_VU1_RECORDS
#include "NWVU1Records.h"
#endif
#if NW_VU1_BOOKKEEPING
#include "NWVU1Bookkeeping.h"
#endif
#if defined(NW_NOJIT_VU1_FUSED_BRANCH) && NW_NOJIT_VU1_FUSED_BRANCH
#include "NWVU1FusedBranch.h"
#endif
#if defined(NW_NOJIT_VU1_FUSED_FDIV) && NW_NOJIT_VU1_FUSED_FDIV
#include "NWVU1FusedFdiv.h"
#endif
namespace NWVU1CachedRunner {
#endif
#else
struct Invocation { Entry* entry; Job* job; };
#endif
[[gnu::always_inline]] static inline bool Arithmetic(void* opaque, VURegs& vu, unsigned index)
{
    auto& call = *static_cast<Invocation*>(opaque);
#if NW_NOJIT_VU1_TRUSTED_PAIR
    return NWVU1CachedPair::Execute(vu, call.entry->actions[index], call.job->arithmetic);
#else
    return index < call.entry->count &&
        NWVU1CachedPair::Execute(vu, call.entry->actions[index], call.job->arithmetic);
#endif
}
inline void Invalidate()
{
    for (auto& entry : store.entries) {
#if NW_NOJIT_VU1_REBUILD_STATS
        if(entry.valid) {
            entry.invalidReason=NWVU1RebuildStats::PoolReset;
            NW_VU1_REBUILD(PoolInvalidated);
        }
#endif
        entry.valid = false;
    }
#if NW_NOJIT_VU1_FAST_LINK
    for (auto& entry : store.entries)
        entry.fastJob = 0;
#endif
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
    ++store.junctionEpoch;
#endif
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    ++store.linkGen;
#endif
}
inline unsigned Bucket(u32 pc, const Pipeline::Signature& signature)
{
    u32 hash = (pc >> 3) ^ 2166136261u;
    for (u32 word : signature.words)
        hash = (hash ^ word) * 16777619u;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    return (hash & (Sets - 1)) * Ways;
}
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
inline void NoteLines(Entry& entry)
{
    const u32 first = entry.pc / NWVU1MicroIdentity::LineBytes;
    const u32 last = (entry.pc + entry.count * 8u - 1u) / NWVU1MicroIdentity::LineBytes;
    for (u32 line = first; line <= last; ++line)
        entry.lines[line - first] = NWVU1MicroIdentity::lineId[line];
}
#endif
inline bool Validate(Entry& entry)
{
    if (entry.validatedJob == store.job)
        return true;
#if defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
    const unsigned gen = store.jobGen;
#else
    const unsigned gen = g_nwVU1MicroGeneration.load(std::memory_order_acquire);
#endif
    if (entry.validatedGen == gen) {
        entry.validatedJob = store.job;
        return true;
    }
#endif
#if NW_NOJIT_VU1_MICRO_KEEP
    if (entry.staleGen == gen + 1u)
        return false;
#endif
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
    if (entry.validatedGen && NWVU1MicroIdentity::SameLines(entry.pc, entry.count * 8u, entry.lines.data())) {
        entry.validatedJob = store.job;
        entry.validatedGen = gen;
        return true;
    }
#elif defined(NW_NOJIT_VU1_MICRO_LINES) && NW_NOJIT_VU1_MICRO_LINES
    if (int(entry.validatedGen - g_nwVU1MicroWholeGen.load(std::memory_order_relaxed)) >= 0 && entry.validatedGen && entry.count) {
        bool quiet = true;
        for (u32 line = entry.pc >> 7, last = std::min<u32>((entry.pc + entry.count * 8u - 1u) >> 7, 127u); line <= last; ++line)
            if (int(g_nwVU1MicroLineGen[line].load(std::memory_order_relaxed) - entry.validatedGen) > 0) { quiet = false; break; }
        if (quiet) {
            entry.validatedJob = store.job;
            entry.validatedGen = gen;
            return true;
        }
    }
#endif
    ++store.counters.rawChecks;
    if (std::memcmp(entry.words.data(), VU1.Micro + entry.pc, entry.count * 8u)) {
#if NW_NOJIT_VU1_MICRO_KEEP
        entry.staleGen = gen + 1u;
#else
        entry.valid = false;
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
        entry.invalidReason=NWVU1RebuildStats::MicroChange;
        NW_VU1_REBUILD(RawInvalidated);
#endif
        return false;
    }
    entry.validatedJob = store.job;
#if defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION
    entry.validatedGen = gen;
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
    NoteLines(entry);
#endif
#endif
    return true;
}
#if NW_NOJIT_VU1_PLANNED_STALL
inline bool PendingKey(const VURegs& v, u32& bits)
{
    if (!v.fdiv.enable && !v.efu.enable)
        return false;
    u32 k = 0;
    if (v.fdiv.enable) {
        const u64 d = v.fdiv.sCycle + v.fdiv.Cycle;
        const u64 r = d > v.cycle ? d - v.cycle : 0;
        if (r > 63) return false;
        k |= (1u << 28) | (u32(r) << 16);
    }
    if (v.efu.enable) {
        const u64 d = v.efu.sCycle + v.efu.Cycle;
        const u64 r = d > v.cycle ? d - v.cycle : 0;
        if (r > 63) return false;
        k |= (1u << 29) | (u32(r) << 22);
    }
    bits = k;
    return true;
}
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
#if NW_NOJIT_VU1_FAST_LINK
#if defined(NW_NOJIT_VU1_FAST_LINK_GEN) && NW_NOJIT_VU1_FAST_LINK_GEN
[[gnu::always_inline]] inline u64 FastCert()
{
    return (u64(store.pool.epoch) << 32) ^ (u64(store.jobGen) + 1u);
}
#endif
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
inline void CertifyFields(Entry& s);
inline void Certify(Entry& s)
{
    const u64 job=s.fastJob,pcid=s.fastPCID;const u32 key=s.fastPendingKey,last=s.fastLastIssue;
    const auto* idle=s.fastEntry;
#if NW_NOJIT_VU1_RECORDS_KICK
    const auto* kick=s.kickFastEntry;
#endif
    CertifyFields(s);
    if(job!=s.fastJob||pcid!=s.fastPCID||key!=s.fastPendingKey||last!=s.fastLastIssue||idle!=s.fastEntry
#if NW_NOJIT_VU1_RECORDS_KICK
       ||kick!=s.kickFastEntry
#endif
    )++store.linkGen;
}
inline void CertifyFields(Entry& s)
#else
inline void Certify(Entry& s)
#endif
{
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
    ++s.certStamp;s.memo={};
#endif
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    s.fastEntry=nullptr;
#if NW_NOJIT_VU1_RECORDS_KICK
    s.kickFastEntry=nullptr;
#endif
#if defined(NW_NOJIT_VU1_LINK_SHORT_BLOCKS) && NW_NOJIT_VU1_LINK_SHORT_BLOCKS
    if(const auto* next=s.block.operationRecords;next&&!next->NW_VU1_RUN(fast).empty()){
#else
    if(const auto* next=s.block.operationRecords;next&&!next->shortFused&&!next->NW_VU1_RUN(fast).empty()){
#endif
        s.fastPendingKey=next->pendingKey;
        s.fastLastIssue=s.block.records[s.block.count-1].issueOffset;
#if NW_NOJIT_VU1_RECORDS_LIVENESS
        if(next->ialuFolded)
#endif
        s.fastEntry=next->NW_VU1_RUN(fast).data();
#if NW_NOJIT_VU1_RECORDS_KICK
        if(!next->issuesKick&&!next->NW_VU1_RUN(kickFast).empty()
#if NW_NOJIT_VU1_RECORDS_LIVENESS
           &&next->kickIaluFolded
#endif
        )s.kickFastEntry=next->NW_VU1_RUN(kickFast).data();
#endif
    }
#endif
    if (store.active && s.valid && s.validatedJob == store.job && s.block.count &&
        s.block.poolEpoch == store.pool.epoch && s.block.ownedControls && s.block.ownedHeaders &&
        s.block.provider == reinterpret_cast<Commands::ProviderKey>(&Arithmetic)
#if NW_NOJIT_VU1_PLANNED_STALL && !(defined(NW_NOJIT_VU1_FAST_LINK_KEYED) && NW_NOJIT_VU1_FAST_LINK_KEYED)
        && !s.keyed && !s.needsKey
#endif
        ) {
#if NW_NOJIT_VU1_PLANNED_STALL && defined(NW_NOJIT_VU1_FAST_LINK_KEYED) && NW_NOJIT_VU1_FAST_LINK_KEYED
        s.fastPCID = (u64(s.pc) << 32) | (s.keyed ? s.plainID : s.block.entryID);
#else
        s.fastPCID = (u64(s.pc) << 32) | s.block.entryID;
#endif
#if defined(NW_NOJIT_VU1_FAST_LINK_GEN) && NW_NOJIT_VU1_FAST_LINK_GEN
        s.fastJob = (s.validatedGen == store.jobGen) ? FastCert() : 0;
#else
        s.fastJob = store.job;
#endif
    } else {
        s.fastJob = 0;
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
        ++store.junctionEpoch;
#endif
    }
}
#endif
static const Commands::Block* Link(Commands::Context& c, u32 pc, Commands::StateID id)
{
    auto& inv = *static_cast<Invocation*>(c.arithmeticUser);
    Entry& cur = *inv.entry;
    NW_VU1_LINK_STAT(LinkCalls);
#if NW_NOJIT_VU1_LINK_STATS
    {
        bool any = false;
        for (unsigned k = 0; k < NW_VU1_LINK_SLOTS; ++k)
            any |= cur.succ[k] && cur.succPC[k] == pc;
        if (!any)
            NW_VU1_LINK_STAT(NoSuccessor);
    }
#endif
    for (unsigned k = 0; k < NW_VU1_LINK_SLOTS; ++k) {
        Entry* s = cur.succ[k];
        if (!s || cur.succPC[k] != pc)
            continue;
#if NW_NOJIT_VU1_PLANNED_STALL
        if (s->keyed) {
            u32 kb;
            if (s->plainID != id || !PendingKey(*c.vu, kb) || kb != s->keyBits) {
                NW_VU1_LINK_STAT(KeyMismatch);
                continue;
            }
        } else {
            if (s->block.entryID != id) {
                NW_VU1_LINK_STAT(IdMismatch);
                continue;
            }
            if (s->needsKey && (c.vu->fdiv.enable || c.vu->efu.enable)) {
                NW_VU1_LINK_STAT(NeedsKeyPending);
                continue;
            }
        }
        if (!s->valid || s->pc != pc || !s->block.count ||
#else
        if (!s->valid || s->pc != pc || !s->block.count || s->block.entryID != id ||
#endif
            s->block.poolEpoch != store.pool.epoch || !s->block.ownedControls || !s->block.ownedHeaders ||
            s->block.provider != reinterpret_cast<Commands::ProviderKey>(&Arithmetic) ||
            !Validate(*s)) {
            NW_VU1_LINK_STAT(IdentityFail);
            continue;
        }
#if NW_NOJIT_VU1_FAST_LINK
        Certify(*s);
#endif
#if NW_NOJIT_VU1_LINK_STATS
        if (k == 0) NW_VU1_LINK_STAT(Slot0Hit); else NW_VU1_LINK_STAT(Slot1Hit);
#if NW_NOJIT_VU1_PLANNED_STALL
        if (s->keyed) NW_VU1_LINK_STAT(KeyedHit);
#endif
#endif
        inv.chainPairs += c.completed;
        ++inv.chainBlocks;
        ++store.chainHits;
        s->age = ++store.age;
        inv.entry = s;
        return &s->block;
    }
    return nullptr;
}
#if NW_NOJIT_VU1_FAST_LINK
}
namespace NWVU1CachedCommands {
[[gnu::always_inline]] inline const Block* FastLink(Context& c, u32 pc, StateID id)
{
    using namespace NWVU1CachedRunner;
    if (c.link != &Link)
        return nullptr;
    auto& inv = *static_cast<Invocation*>(c.arithmeticUser);
    const Entry& cur = *inv.entry;
    for (unsigned k = 0; k < NW_VU1_LINK_SLOTS; ++k) {
        Entry* s = cur.succ[k];
        if (!s || cur.succPC[k] != pc)
            continue;
#if defined(NW_NOJIT_VU1_FAST_LINK_GEN) && NW_NOJIT_VU1_FAST_LINK_GEN
        const u64 mismatch = (s->fastJob ^ FastCert()) |
#else
        const u64 mismatch = (s->fastJob ^ store.job) |
#endif
            (s->fastPCID ^ ((u64(pc) << 32) | id));
        if (mismatch)
            NW_VU1_LINK_NEXT_SLOT;
#if NW_NOJIT_VU1_PLANNED_STALL && defined(NW_NOJIT_VU1_FAST_LINK_KEYED) && NW_NOJIT_VU1_FAST_LINK_KEYED
        if (s->keyed) {
            u32 kb;
            if (!PendingKey(*c.vu, kb) || kb != s->keyBits)
                NW_VU1_LINK_NEXT_SLOT;
        } else if (s->needsKey && (c.vu->fdiv.enable || c.vu->efu.enable)) {
            NW_VU1_LINK_NEXT_SLOT;
        }
#endif
        inv.chainPairs += c.completed;
        ++inv.chainBlocks;
        ++store.chainHits;
        s->age = ++store.age;
        inv.entry = s;
        return &s->block;
    }
    return nullptr;
}
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
inline void BeginRecordsLinks(Context& c){
    using namespace NWVU1CachedRunner;
    c.recordsInvocation=c.link==&Link?static_cast<Invocation*>(c.arithmeticUser):nullptr;
    if(auto* inv=c.recordsInvocation){
        c.recordsEntry=inv->entry;inv->recordsAge=store.age;inv->recordsHits=0;
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
        if(store.linkCert!=FastCert()){store.linkCert=FastCert();++store.linkGen;}
        c.linkGen=store.linkGen;c.linkAge=store.age+1;c.linkPairs=0;
#endif
#if defined(NW_NOJIT_VU1_LEAN_LINK) && NW_NOJIT_VU1_LEAN_LINK
        c.recordsCert=FastCert();
#endif
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
        if(store.junctionCert!=c.recordsCert||!store.junctionEpoch){store.junctionCert=c.recordsCert;++store.junctionEpoch;}
        c.junctionEpoch=store.junctionEpoch;
#endif
    }
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
    else c.junctionEpoch=0;
#endif
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    else {
        static Entry none{};
        c.recordsEntry=&none;c.linkGen=~u64(0);
    }
#endif
}
inline void EndRecordsLinks(Context& c){
    using namespace NWVU1CachedRunner;
    if(auto* inv=c.recordsInvocation){
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
        inv->chainPairs+=c.linkPairs;c.linkPairs=0;
        if(inv->recordsAge<c.linkAge)inv->recordsAge=c.linkAge;
#endif
        inv->entry=c.recordsEntry;
        store.age=inv->recordsAge;store.chainHits+=inv->recordsHits;
        inv->recordsHits=0;
    }
}
[[gnu::always_inline]] inline const Block* RecordsDirectLink(Context& c,VURegs& v,u64 cycle,u32 pc,StateID id,u32 key,const NWVU1Records::FastRecord*& cursor)
#else
[[gnu::always_inline]] inline const Block* RecordsDirectLink(Context& c,u32 pc,StateID id,u32 key)
#endif
{
    using namespace NWVU1CachedRunner;
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    if(!c.recordsInvocation)return nullptr;
    auto& inv=*c.recordsInvocation;
#else
    if(c.link!=&Link)return nullptr;
    auto& inv=*static_cast<Invocation*>(c.arithmeticUser);
#endif
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
    auto& cur=*c.recordsEntry;
    if(Entry* s=cur.memo[c.taken];s&&cur.memoPC[c.taken]==pc&&s->certStamp==cur.memoStamp[c.taken]&&
       s->fastJob==c.recordsCert){
        cursor=s->fastEntry;
#if NW_NOJIT_VU1_RECORDS_KICK
        if(v.xgkickenable)cursor=s->kickFastEntry;
#endif
        if(cursor){
            if(cycle>=c.budgetEnd||s->fastLastIssue>=c.budgetEnd-cycle)return nullptr;
            inv.chainPairs+=c.block->count;
            s->age=++inv.recordsAge;c.recordsEntry=s;
            return &s->block;
        }
    }
#else
    const auto& cur=*c.recordsEntry;
#endif
#else
    const auto& cur=*inv.entry;
#endif
    for(unsigned k=0;k<NW_VU1_LINK_SLOTS;++k){
        Entry* s=cur.succ[k];
        if(!s||cur.succPC[k]!=pc)continue;
#if defined(NW_NOJIT_VU1_LEAN_LINK) && NW_NOJIT_VU1_LEAN_LINK
        const u64 mismatch=(s->fastJob^c.recordsCert)|
#elif defined(NW_NOJIT_VU1_FAST_LINK_GEN) && NW_NOJIT_VU1_FAST_LINK_GEN
        const u64 mismatch=(s->fastJob^FastCert())|
#else
        const u64 mismatch=(s->fastJob^store.job)|
#endif
            (s->fastPCID^((u64(pc)<<32)|id));
#if defined(NW_NOJIT_VU1_LINK_RECERT) && NW_NOJIT_VU1_LINK_RECERT && defined(NW_NOJIT_VU1_LEAN_LINK) && NW_NOJIT_VU1_LEAN_LINK
        if(mismatch&&s->fastPCID==((u64(pc)<<32)|id)&&s->valid&&Validate(*s)){
            Certify(*s);
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
            c.junctionEpoch=store.junctionEpoch;
#endif
            if(s->fastJob!=c.recordsCert)NW_VU1_LINK_NEXT_SLOT;
        }else
#endif
        if(mismatch)NW_VU1_LINK_NEXT_SLOT;
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
        cursor=s->fastEntry;
#if NW_NOJIT_VU1_RECORDS_KICK
        if(v.xgkickenable)cursor=s->kickFastEntry;
#endif
        if(!cursor||s->fastPendingKey!=key)NW_VU1_LINK_NEXT_SLOT;
        if(cycle>=c.budgetEnd||s->fastLastIssue>=c.budgetEnd-cycle)return nullptr;
#if defined(NW_NOJIT_VU1_LEAN_LINK) && NW_NOJIT_VU1_LEAN_LINK
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
        cur.memo[c.taken]=s;cur.memoPC[c.taken]=pc;cur.memoStamp[c.taken]=s->certStamp;
#endif
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
        c.linkGen=store.linkGen;
        {
            auto& slot=cur.link[c.taken];
            slot.gen=store.linkGen;slot.next=s;slot.pc=pc;slot.lastIssue=s->fastLastIssue;
            slot.cursor[0]=s->fastEntry;
#if NW_NOJIT_VU1_RECORDS_KICK
            slot.cursor[1]=s->kickFastEntry;
#endif
        }
#endif
        inv.chainPairs+=c.block->count;
        s->age=++inv.recordsAge;c.recordsEntry=s;
#else
        inv.chainPairs+=c.block->count;++inv.chainBlocks;
        ++inv.recordsHits;s->age=++inv.recordsAge;c.recordsEntry=s;
#endif
#else
        const auto* next=s->block.operationRecords;
        if(!next||next->shortFused||next->NW_VU1_RUN(fast).empty()||next->pendingKey!=key
#if NW_NOJIT_VU1_RECORDS_LIVENESS
#if NW_NOJIT_VU1_RECORDS_KICK
           ||!(c.vu->xgkickenable?next->kickIaluFolded:next->ialuFolded)
#else
           ||!next->ialuFolded
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
           ||(next->issuesKick&&c.vu->xgkickenable)
#endif
           )return nullptr;
        if(c.vu->cycle>=c.budgetEnd||
           s->block.records[s->block.count-1].issueOffset>=c.budgetEnd-c.vu->cycle)return nullptr;
        inv.chainPairs+=c.block->count;++inv.chainBlocks;++store.chainHits;
        s->age=++store.age;inv.entry=s;
#endif
        NW_VU1_LINK_STAT(EndCalls);NW_VU1_LINK_STAT(EndChained);
#if NW_NOJIT_VU1_LINK_STATS
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
        if(v.fdiv.enable||v.efu.enable)NW_VU1_LINK_STAT(PendingAtEnd);
#else
        if(c.vu->fdiv.enable||c.vu->efu.enable)NW_VU1_LINK_STAT(PendingAtEnd);
#endif
        if(&s->block==c.block)NW_VU1_LINK_STAT(SelfLoop);
#endif
        return &s->block;
    }
    return nullptr;
}
#if defined(NW_NOJIT_VU1_EXIT_DESC) && NW_NOJIT_VU1_EXIT_DESC
[[gnu::always_inline]] inline MemoLink RecordsMemoLink(Context& c,bool kick,u64 cycle,u32 pc,bool taken,u32 pairs,const NWVU1Records::FastRecord*& cursor)
{
    using namespace NWVU1CachedRunner;
    auto& cur=*c.recordsEntry;
    Entry* s=cur.memo[taken];
    if(!s||cur.memoPC[taken]!=pc||s->certStamp!=cur.memoStamp[taken]||s->fastJob!=c.recordsCert)return MemoLink::Miss;
    const auto* next=kick?s->kickFastEntry:s->fastEntry;
    if(!next)return MemoLink::Miss;
    if(cycle+s->fastLastIssue>=c.budgetEnd)return MemoLink::Refused;
    auto& inv=*c.recordsInvocation;
    inv.chainPairs+=pairs;
    s->age=++inv.recordsAge;c.recordsEntry=s;
    cursor=next;
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    c.linkGen=store.linkGen;
    {
        auto& slot=cur.link[taken];
        slot.gen=store.linkGen;slot.next=s;slot.pc=pc;slot.lastIssue=s->fastLastIssue;
        slot.cursor[0]=s->fastEntry;
#if NW_NOJIT_VU1_RECORDS_KICK
        slot.cursor[1]=s->kickFastEntry;
#endif
    }
#endif
    return MemoLink::Linked;
}
#endif
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
inline bool RecordsRecertify(Context& c,NWVU1CachedRunner::Entry& s,u32 pc,StateID id)
{
    using namespace NWVU1CachedRunner;
    if(s.fastJob==c.recordsCert)return true;
#if defined(NW_NOJIT_VU1_LINK_RECERT) && NW_NOJIT_VU1_LINK_RECERT
    if(s.fastPCID!=((u64(pc)<<32)|id)||!s.valid||!Validate(s))return false;
    Certify(s);
    c.junctionEpoch=store.junctionEpoch;
    return s.fastJob==c.recordsCert;
#else
    (void)pc;(void)id;
    return false;
#endif
}
#endif
#endif
}
namespace NWVU1CachedRunner {
#endif
#endif
inline bool DecodePair(u32 lower, u32 upper, Pipeline::Pair& pair,
    NWVU1CachedPair::Action& action)
{
#if NW_NOJIT_VU1_CACHED_LOI
    const bool immediate=(upper&0x80000000u)!=0;
    if((upper&NW_VU1_UPPER_REJECT)||!NWVU1RegisterMetadata::KnownUpper(upper)||
       (!immediate&&!NWVU1RegisterMetadata::KnownLower(lower)))return false;
#else
    if ((upper & 0xfe000000u) ||
        !NWVU1RegisterMetadata::KnownUpper(upper) ||
        !NWVU1RegisterMetadata::KnownLower(lower))
        return false;
#endif
    const auto dispatch = NWVU1DispatchTables::Resolve(lower, upper);
    const u32 previousCode = VU1.code;
    struct Restore { u32 code; ~Restore() { VU1.code = code; } } restore{previousCode};
    pair.lowerRaw = lower; pair.upperRaw = upper; pair.known = true;
    VU1.code = upper; dispatch.upperRegisters(&pair.upper);
#if NW_NOJIT_VU1_CACHED_LOI
    if(immediate)pair.lower={};
    else {VU1.code=lower;dispatch.lowerRegisters(&pair.lower);}
    {const bool ok=Pipeline::Eligible(pair)&&NWVU1CachedPair::Prepare(lower,upper,
        pair.upper,pair.lower,dispatch.upper,immediate?nullptr:dispatch.lower,true,action);
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP
    if(ok){
        static const auto nop=NWVU1DispatchTables::Resolve(0x8000033Cu,0x000002FFu);
        action.upperNop=!action.hasArithmetic&&action.upperLeaf&&action.upperLeaf==nop.upper&&(upper&0x7FFu)==0x2FFu;
        action.lowerNop=action.lowerLeaf&&lower==0x8000033Cu;
    }
#endif
#if defined(NW_NOJIT_VU1_LEAN3) && NW_NOJIT_VU1_LEAN3
    if(ok)action.simple=!action.saveVF&&!action.saveClip&&!action.discardLower&&!action.immediate&&action.lowerLeaf;
#endif
#if defined(NW_NOJIT_VU1_FAST_LOWER) && NW_NOJIT_VU1_FAST_LOWER
    if(ok&&action.simple&&!action.lowerNop){
        static const NWVU1CachedPair::Leaf leaf[9]={nullptr,
            NWVU1DispatchTables::Resolve(0x00000000u,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x8000037Cu,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x02000000u,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x8000037Du,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x10000000u,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x80000030u,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x8000033Cu,0x000002FFu).lower,
            NWVU1DispatchTables::Resolve(0x8000033Du,0x000002FFu).lower};
        for(u8 k=1;k<9;k++)if(leaf[k]&&action.lowerLeaf==leaf[k]){action.lowerKind=k;break;}
        if(action.lowerKind)action.lowerFields=NWVU1FastLower::Decode(lower);
    }
#endif
    return ok;}
#else
    VU1.code = lower; dispatch.lowerRegisters(&pair.lower);
    return Pipeline::Eligible(pair) && NWVU1CachedPair::Prepare(lower, upper,
        pair.upper, pair.lower, dispatch.upper, dispatch.lower, true, action);
#endif
}
#if NW_NOJIT_VU1_FALLBACK_STATS && NW_NOJIT_VU1_CACHED_REJECT_MEMO
[[gnu::noinline]] static u8 ClassifyReject(u32 lower, u32 upper);
#endif
#if NW_NOJIT_VU1_BUILD_INPLACE
static void ResetForBuild(Entry& e) {
    e.valid=false;e.pc=0;e.count=0;e.validatedJob=0;e.age=0;
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    ++store.linkGen;
#endif
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
    ++store.junctionEpoch;
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
    e.invalidReason=NWVU1RebuildStats::Cold;
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
    e.scopedRegion={};
#endif
#if NW_NOJIT_VU1_PLANNED_STALL
    e.needsKey=false;e.keyed=false;e.plainID=0;e.keyBits=0;
#endif
#if defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION
    e.validatedGen=0;
#if NW_NOJIT_VU1_MICRO_KEEP
    e.staleGen=0;
#endif
#endif
#if NW_NOJIT_VU1_FAST_LINK
    e.fastJob=0;e.fastPCID=0;
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
    e.succ={};e.succPC={};
#endif
#if NW_NOJIT_VU1_RECORDS
    e.operationRecords.reset();
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    e.staticBlock.reset();
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    e.viBackup.reset();
#endif
#if NW_VU1_BOOKKEEPING
    e.bookkeeping.reset();
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    e.bookkeepingVI.reset();
#endif
#endif
}
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
static void CountBuild(u32 pc,const Pipeline::Signature& signature,const Entry& victim,bool keyed) {
    unsigned reason=NWVU1RebuildStats::Cold;
    const unsigned first=Bucket(pc,signature);
    for(unsigned i=first;i<first+Ways;++i) {
        auto& e=store.entries[i];
        if(!e.valid&&e.pc==pc&&e.entry==signature&&
           e.invalidReason==NWVU1RebuildStats::MicroChange) {
            reason=NWVU1RebuildStats::MicroChange;
            e.invalidReason=NWVU1RebuildStats::Cold;
        }
    }
    if(victim.valid) {
        NW_VU1_REBUILD(Evicted);
        if(reason==NWVU1RebuildStats::Cold)
            reason=victim.pc==pc&&!(victim.entry==signature)?NWVU1RebuildStats::KeyMismatch:NWVU1RebuildStats::Eviction;
    } else if(reason==NWVU1RebuildStats::Cold&&victim.invalidReason==NWVU1RebuildStats::PoolReset)
        reason=NWVU1RebuildStats::PoolReset;
    NWVU1RebuildStats::Add(reason);NW_VU1_REBUILD(Attempts);
    if(keyed)NW_VU1_REBUILD(Keyed);
}
#endif
[[gnu::noinline]] static bool BuildAdmitted(u32 pc, const Pipeline::Signature& signature,
    const Pipeline::Pair& firstPair, const NWVU1CachedPair::Action& firstAction,
    Entry& output, bool tracing, bool keyed = false
#if NW_NOJIT_VU1_RECORDS_LONG
    , unsigned pairLimit = MaxPairs
#endif
)
{
    std::array<Pipeline::Pair, MaxPairs> pairs{};
#if NW_NOJIT_VU1_REBUILD_STATS
    CountBuild(pc,signature,output,keyed);
    struct BuildOutcome {
        bool success=false;
        ~BuildOutcome(){if(success)NW_VU1_REBUILD(Built);else NW_VU1_REBUILD(Failed);}
    } outcome;
#endif
#if NW_NOJIT_VU1_BUILD_INPLACE
    ResetForBuild(output);
    Entry& candidate=output;
#else
    Entry candidate{};
#endif
    candidate.pc = pc;
    candidate.entry = signature;
    pairs[0] = firstPair;
    candidate.actions[0] = firstAction;
    candidate.words[0] = firstPair.lowerRaw;
    candidate.words[1] = firstPair.upperRaw;
    candidate.count = 1;
#if NW_NOJIT_VU1_RECORDS_KICK
    bool issuedKick=firstPair.lower.pipe==VUPIPE_XGKICK;
#endif
#if NW_NOJIT_VU1_CACHED_XGKICK
    bool kickSpan=(signature.words[0]&Pipeline::KickFlight)!=0;
    if(firstPair.lower.pipe==VUPIPE_XGKICK){if(kickSpan)return false;kickSpan=true;}
#endif
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    unsigned nwRead = 1;
#if NW_NOJIT_VU1_RECORDS_LONG
    const bool nwTop = pairLimit == MaxPairs;
#else
    constexpr bool nwTop = true;
#endif
#define NW_VU1_FAILMEMO(pairsRead, klass) \
    (store.failMemoPairs = u8(nwTop && (pairsRead) <= 2u ? (pairsRead) : 0u), store.failMemoClass = (klass))
#endif
#if NW_NOJIT_VU1_FALLBACK_STATS
    unsigned nwStop = NWVU1FallbackStats::BdMaxPairs;
#define NW_VU1_BD_STOP(reason) (nwStop = NWVU1FallbackStats::reason)
#else
#define NW_VU1_BD_STOP(reason) ((void)0)
#endif
    for (unsigned n = 1; n <
#if NW_NOJIT_VU1_RECORDS_LONG
        pairLimit
#else
        MaxPairs
#endif
        && pc + n * 8u <= 0x3ff8u; ++n) {
#if NW_NOJIT_VU1_FALLBACK_STATS
        if (n + 1 < MaxPairs && pc + (n + 1) * 8u > 0x3ff8u) nwStop = NWVU1FallbackStats::BdPageEnd;
#endif
        u32 words[2];
        std::memcpy(words, VU1.Micro + pc + n * 8u, sizeof(words));
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
        nwRead = n + 1;
#endif
        auto& pair = pairs[n];
        if (!DecodePair(words[0], words[1], pair, candidate.actions[n])) {
#if NW_NOJIT_VU1_FALLBACK_STATS && NW_NOJIT_VU1_CACHED_REJECT_MEMO
            nwStop = NWVU1FallbackStats::BdRejOther + ClassifyReject(words[0], words[1]);
#endif
            break;
        }
#if NW_NOJIT_VU1_CACHED_BRANCH
        if (pair.lower.pipe == VUPIPE_BRANCH && n + 1 >=
#if NW_NOJIT_VU1_RECORDS_LONG
            pairLimit
#else
            MaxPairs
#endif
        ) {
            NW_VU1_BD_STOP(BdBranchDelay);
            break;
        }
#endif
#if NW_NOJIT_VU1_CACHED_XGKICK
        if(pair.lower.pipe==VUPIPE_XGKICK){
            if(kickSpan||pairs[n-1].lower.pipe==VUPIPE_BRANCH)break;
            kickSpan=true;
        }
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
        if(pair.lower.pipe==VUPIPE_XGKICK){
            if(issuedKick||pairs[n-1].lower.pipe==VUPIPE_BRANCH)break;
            issuedKick=true;
        }
#endif
        candidate.words[n * 2] = words[0]; candidate.words[n * 2 + 1] = words[1];
        ++candidate.count;
#if NW_NOJIT_VU1_CACHED_EBIT
        if(pairs[n-1].upperRaw&0x40000000u)break;
#endif
#if NW_NOJIT_VU1_CACHED_BRANCH
        if (pairs[n - 1].lower.pipe == VUPIPE_BRANCH) {
            NW_VU1_BD_STOP(BdBranchDelay);
            break;
        }
#endif
    }
#if NW_NOJIT_VU1_FALLBACK_STATS
    NWVU1FallbackStats::Add(nwStop);
#endif
#undef NW_VU1_BD_STOP
#if NW_NOJIT_VU1_CACHED_BRANCH
    for (unsigned n = 0; n < candidate.count; ++n) {
        if (pairs[n].lower.pipe != VUPIPE_BRANCH)
            continue;
        if (n + 1 >= candidate.count || pairs[n + 1].lower.pipe == VUPIPE_BRANCH) {
            candidate.count = n;
            break;
        }
    }
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    if (!candidate.count)
        NW_VU1_FAILMEMO(nwRead, RjTrimBranch);
#endif
    if (!candidate.count)
        return false;
#endif
#if NW_NOJIT_VU1_CACHED_EBIT
    for(unsigned n=0;n<candidate.count;++n)if(pairs[n].upperRaw&0x40000000u){
        if(n+2!=candidate.count||pairs[n].lower.pipe==VUPIPE_BRANCH||
           pairs[n+1].lower.pipe==VUPIPE_BRANCH||(pairs[n+1].upperRaw&0x58000000u))candidate.count=n;
#if NW_NOJIT_VU1_EDELAY_TRIM
        if(candidate.count==n&&n&&pairs[n-1].lower.pipe==VUPIPE_BRANCH)candidate.count=n-1;
#endif
        break;
    }
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    if(!candidate.count)NW_VU1_FAILMEMO(nwRead, RjTrimEbit);
#endif
    if(!candidate.count)return false;
#endif
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
#undef NW_VU1_FAILMEMO
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
    std::array<NWVU1CachedArithmetic::Legacy,MaxPairs*2> leaves;
    for(unsigned n=0;n<candidate.count;++n) {
        leaves[n*2]=candidate.actions[n].upperLeaf;
        leaves[n*2+1]=candidate.actions[n].lowerLeaf;
    }
    NWVU1CachedArithmetic::PrepareScopedRegion(
        std::span(leaves.data(),candidate.count*2),candidate.scopedRegion);
#endif
#if NW_NOJIT_VU1_TRUSTED_PAIR
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    if (nwTop && !NWVU1CachedPair::StaticOK(candidate.actions[0])) {
        store.failMemoPairs = 1;
        store.failMemoClass = RjStaticFirst;
    }
#endif
    for (unsigned n = 0; n < candidate.count; ++n)
        if (!NWVU1CachedPair::StaticOK(candidate.actions[n]))
            return false;
#endif
    Pipeline::Plan plan{};
#if NW_NOJIT_VU1_PLANNED_STALL
    if (!Pipeline::Build<ColdOps>(VU1,
        std::span<const Pipeline::Pair>(pairs.data(), candidate.count), plan, tracing, keyed))
#if NW_NOJIT_VU1_RECORDS_LONG
    {
        if(candidate.count>32)
            return BuildAdmitted(pc,signature,firstPair,firstAction,output,tracing,keyed,32);
        return false;
    }
#else
        return false;
#endif
    for (unsigned n = 0; n < candidate.count; ++n)
        if (pairs[n].lower.pipe == VUPIPE_FDIV || pairs[n].lower.pipe == VUPIPE_EFU)
            candidate.needsKey = true;
    if (keyed) {
        plan.entry = signature;
        candidate.keyed = true;
        candidate.keyBits = signature.words[0] & ~0xFFFFu;
    }
#else
    (void)keyed;
    if (!Pipeline::Build<ColdOps>(VU1,
        std::span<const Pipeline::Pair>(pairs.data(), candidate.count), plan, tracing))
        return false;
#endif
#if NW_NOJIT_VU1_DEFERRED_HEADERS
    if (!Commands::CompileOwnedHeaders<Arithmetic>(plan, store.pool, candidate.block)) {
#elif NW_NOJIT_VU1_DEFERRED_CONTROLS
    if (!Commands::CompileOwned<Arithmetic>(plan, store.pool, candidate.block)) {
#else
    if (!Commands::Compile<Arithmetic>(plan, store.pool, candidate.block)) {
#endif
        if (!store.pool.reset())
            return false;
        Invalidate();
        ++store.counters.poolResets;
#if NW_NOJIT_VU1_DEFERRED_HEADERS
        if (!Commands::CompileOwnedHeaders<Arithmetic>(plan, store.pool, candidate.block))
#elif NW_NOJIT_VU1_DEFERRED_CONTROLS
        if (!Commands::CompileOwned<Arithmetic>(plan, store.pool, candidate.block))
#else
        if (!Commands::Compile<Arithmetic>(plan, store.pool, candidate.block))
#endif
            return false;
    }
#if defined(NW_NOJIT_VU1_LOWER128) && NW_NOJIT_VU1_LOWER128
    for (unsigned n = 0; n < candidate.count; ++n) {
        auto& a = candidate.actions[n];
        if (!a.immediate && !a.discardLower)
            a.lowerLeaf = NWVU1GetLower128Leaf(a.lowerLeaf, a.lower);
    }
#endif
#if defined(NW_NOJIT_VU1_MOVE_NEON) && NW_NOJIT_VU1_MOVE_NEON
    for(unsigned n=0;n<candidate.count;++n){
        auto& a=candidate.actions[n];
        if(!a.immediate&&!a.discardLower)a.lowerLeaf=NWVU1GetMoveNeonLeaf(a.lowerLeaf,a.lower);
    }
#endif
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    for(unsigned n=0;n<candidate.count;++n){
        auto& a=candidate.actions[n];
        if(!a.immediate&&!a.discardLower)a.lowerLeaf=NWVU1GetIntLowerLeaf(a.lowerLeaf,a.lower);
    }
#endif
#if defined(NW_NOJIT_VU1_ARITH_COUNTERS) && NW_NOJIT_VU1_ARITH_COUNTERS
    for(unsigned n=0;n<candidate.count;++n){
        auto& a=candidate.actions[n];
        if(!a.hasArithmetic&&!a.upperNop)a.upperLeaf=NWVU1GetCountedUpperLeaf(a.upperLeaf);
        if(!a.immediate&&!a.discardLower)a.lowerLeaf=NWVU1GetCountedLowerLeaf(a.lowerLeaf);
    }
#endif
    candidate.valid = true;
    candidate.validatedJob = store.job;
#if NW_NOJIT_VU1_PLANNED_STALL
    if (candidate.keyed) {
        Pipeline::Signature plain = signature;
        plain.words[0] &= 0xFFFFu;
        candidate.plainID = store.pool.count < Commands::Pool::Capacity ? store.pool.intern(plain) : Commands::Pool::Missing;
    }
#endif
#if defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
    candidate.validatedGen = store.jobGen;
    NoteLines(candidate);
#else
    candidate.validatedGen = g_nwVU1MicroGeneration.load(std::memory_order_acquire);
#endif
#endif
    candidate.age = ++store.age;
#if !NW_NOJIT_VU1_BUILD_INPLACE
#if NW_NOJIT_VU1_STATIC_FLAGS || NW_NOJIT_VU1_VI_BACKUP_ELIDE || NW_VU1_BOOKKEEPING || NW_NOJIT_VU1_RECORDS
    output = std::move(candidate);
#else
    output = candidate;
#endif
#endif
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
    std::array<bool,MaxPairs> flags2Transparent{};
    for(unsigned n=0;n<output.count;++n)
        flags2Transparent[n]=Commands::Flags2Transparent(output.actions[n],plan.pairs[n]);
    Commands::ScheduleFlags2(plan,flags2Transparent,output.block);
#endif
#if NW_NOJIT_VU1_LEAN4
#if NW_NOJIT_VU1_LEAN5
    for (unsigned n = 0; n < output.count; ++n){
        auto& r=output.block.records[n];const auto& a=output.actions[n];
        r.action = &a;
        if(a.simple&&a.hasArithmetic&&
#if defined(NW_NOJIT_VU1_SKIP_NOP) && NW_NOJIT_VU1_SKIP_NOP && !(defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER)
           !a.lowerNop&&
#endif
           !(r.enqueueFlags&0xF0u)&&!(r.mathIndex&NW_VU1_FLOW_BITS))
            r.handler=Commands::selectSimple<Arithmetic>(plan.steps[n].retireCount,
                r.enqueueFlags&3u,(r.mathIndex>>NW_VU1_PAIR_BITS)&3u);
#if NW_NOJIT_VU1_SCHEDULED_FLAGS2
        if(r.registerMasks&Commands::Flags2Scheduled){
            const unsigned retired=plan.steps[n].retireCount,mode=r.enqueueFlags&3u,kind=(r.mathIndex>>NW_VU1_PAIR_BITS)&3u;
            r.handler=a.simple&&a.hasArithmetic&&!a.lowerNop?
                Commands::selectFlags2<Arithmetic,true>(retired,mode,kind):
                Commands::selectFlags2<Arithmetic,false>(retired,mode,kind);
        }
#endif
    }
#else
    for (unsigned n = 0; n < output.count; ++n)
        output.block.records[n].action = &output.actions[n];
#endif
#endif
#if NW_NOJIT_VU1_BLOCK_END_HANDLER
    NWVU1CachedBlockEnd::Bind(plan, output.block, output.actions);
#endif
#if NW_NOJIT_VU1_STATIC_FLAGS
    std::array<bool,MaxPairs> staticTransparent{};
    for(unsigned n=0;n<output.count;++n)
        staticTransparent[n]=Commands::StaticFlagsTransparent(output.actions[n],plan.pairs[n]);
    const u32 omissions=Commands::StaticFlagsOmissions(plan,staticTransparent,output.block);
    if(omissions){
        output.staticBlock=std::make_unique<Commands::Block>(output.block);
        Commands::PrepareStaticFlags<Arithmetic>(omissions,*output.staticBlock);
        output.block.staticVariant=output.staticBlock.get();
    }
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    output.viBackup=NWVU1CachedVIBackup::Prepare(plan,output.block,output.actions);
    if(output.viBackup) output.block.viBackupVariant=&output.viBackup->block;
#endif
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK || NW_NOJIT_VU1_RECORDS_KICK
    Commands::BindTailRecords<Arithmetic>(plan,output.block);
#if NW_NOJIT_VU1_STATIC_FLAGS
    if(output.staticBlock)Commands::BindTailRecords<Arithmetic>(plan,*output.staticBlock);
#endif
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    if(output.viBackup)Commands::BindTailRecords<Arithmetic>(plan,output.viBackup->block);
#endif
#endif
#if defined(NW_NOJIT_VU1_FUSED_PAIRS) && NW_NOJIT_VU1_FUSED_PAIRS
    NWVU1FusedPairs::Bind<Arithmetic>(plan,output.block,output.actions);
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    if(output.viBackup)NWVU1FusedPairs::Bind<Arithmetic>(plan,output.viBackup->block,output.viBackup->actions);
#endif
#endif
#if defined(NW_NOJIT_VU1_FUSED_BRANCH) && NW_NOJIT_VU1_FUSED_BRANCH
    NWVU1FusedBranch::Bind<Arithmetic>(plan,output.block,output.actions);
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    if(output.viBackup)NWVU1FusedBranch::Bind<Arithmetic>(plan,output.viBackup->block,output.viBackup->actions);
#endif
#endif
#if defined(NW_NOJIT_VU1_FUSED_FDIV) && NW_NOJIT_VU1_FUSED_FDIV
    NWVU1FusedFdiv::Bind<Arithmetic>(plan,output.block,output.actions);
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    if(output.viBackup)NWVU1FusedFdiv::Bind<Arithmetic>(plan,output.viBackup->block,output.viBackup->actions);
#endif
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
    const auto shapes=[&](Commands::Block& block,const auto& actions){
        for(unsigned n=0;n<block.count;++n){auto& r=block.records[n];const auto& a=actions[n];
            r.shapeCounter=NWVU1PairShapes::Register(NWVU1PairShapes::Key(a.upper,a.lower,
                a.hasArithmetic?unsigned(a.arithmetic.op):255u,
                a.hasArithmetic?unsigned(a.arithmetic.broadcast):7u,plan.steps[n].retireCount,
                plan.steps[n].retireCount==1?(r.mathIndex>>NW_VU1_PAIR_BITS)&3u:4u,r.enqueueFlags));
        }
    };
    shapes(output.block,output.actions);
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    if(output.viBackup)shapes(output.viBackup->block,output.viBackup->actions);
#endif
#endif
#if NW_VU1_BOOKKEEPING
    output.bookkeeping=NWVU1Bookkeeping::Prepare<Arithmetic>(plan,output.block,output.actions);
#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
    if(output.viBackup)
        output.bookkeepingVI=NWVU1Bookkeeping::Prepare<Arithmetic>(plan,output.viBackup->block,output.viBackup->actions);
#endif
#endif
#if NW_NOJIT_VU1_RECORDS
#if NW_NOJIT_VU1_RECORDS_FAST
    output.operationRecords=NWVU1Records::PrepareWithFused<Arithmetic>(plan,output.block,output.actions,VU1,keyed);
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    if(output.operationRecords&&!NWVU1Records::Slim(*output.operationRecords)){
        output.operationRecords.reset();output.block.operationRecords=nullptr;
    }
#elif defined(NW_NOJIT_VU1_HOT_ARENA) && NW_NOJIT_VU1_HOT_ARENA
    if(auto* stream=output.operationRecords.get()){
        NWVU1HotArena::Pack(stream->fast,NWVU1HotArena::g_records);
#if NW_NOJIT_VU1_RECORDS_KICK
        NWVU1HotArena::Pack(stream->kickFast,NWVU1HotArena::g_kick);
#endif
    }
#endif
#else
    output.operationRecords=NWVU1Records::Prepare(plan,output.block,output.actions,VU1,keyed);
#endif
#if NW_NOJIT_VU1_RECORDS_LONG
    if(output.count>32&&!output.operationRecords)
        return BuildAdmitted(pc,signature,firstPair,firstAction,output,tracing,keyed,32);
#endif
#if NW_NOJIT_VU1_PLANNED_STALL
    if(output.operationRecords)output.needsKey=true;
#endif
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
    output.invalidReason=NWVU1RebuildStats::Cold;
    outcome.success=true;
#endif
    ++store.counters.blocksBuilt;
    NW_VU1_FB(BdBuilt);
    return true;
}
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
[[gnu::noinline]] static u8 ClassifyReject(u32 lower, u32 upper)
{
    const bool immediate = (upper & 0x80000000u) != 0;
#if NW_NOJIT_VU1_CACHED_LOI
    if (upper & NW_VU1_UPPER_REJECT) return RjUpperFlags;
#else
    if (upper & 0xfe000000u) return RjUpperFlags;
#endif
    if (!NWVU1RegisterMetadata::KnownUpper(upper)) return RjUnknownUpper;
#if NW_NOJIT_VU1_CACHED_LOI
    if (!immediate && !NWVU1RegisterMetadata::KnownLower(lower)) return RjUnknownLower;
#else
    if (!NWVU1RegisterMetadata::KnownLower(lower)) return RjUnknownLower;
#endif
    const auto dispatch = NWVU1DispatchTables::Resolve(lower, upper);
    const u32 previousCode = VU1.code;
    struct Restore { u32 code; ~Restore() { VU1.code = code; } } restore{previousCode};
    _VURegsNum up{}, lo{};
    VU1.code = upper; dispatch.upperRegisters(&up);
    if (!immediate) { VU1.code = lower; dispatch.lowerRegisters(&lo); }
    if (up.pipe != VUPIPE_NONE && up.pipe != VUPIPE_FMAC) return RjUpperPipe;
    switch (lo.pipe) {
        case VUPIPE_FDIV: return RjFDIV;
        case VUPIPE_EFU: return RjEFU;
        case VUPIPE_BRANCH: return RjBranch;
        case VUPIPE_XGKICK: return RjXGKICK;
        default: break;
    }
    constexpr u32 qp = (1u << REG_Q) | (1u << REG_P);
    if ((up.VIread | up.VIwrite | lo.VIread | lo.VIwrite) & qp) return RjQP;
    if (lo.cycles > Pipeline::MaxLatency) return RjLatency;
    return RjOther;
}
#endif
[[gnu::noinline]] static bool Build(u32 pc, const Pipeline::Signature& signature, Entry& output, bool tracing, bool keyed = false)
{
    u32 words[2];
    std::memcpy(words, VU1.Micro + pc, sizeof(words));
    Pipeline::Pair firstPair{};
    NWVU1CachedPair::Action firstAction{};
    if (!DecodePair(words[0], words[1], firstPair, firstAction)) {
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
        auto& memo = store.rejects[pc >> 3];
        memo.lower = words[0];
        memo.upper = words[1];
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
        memo.pairs = 1;
#endif
        memo.cls = ClassifyReject(words[0], words[1]);
        memo.valid = true;
#endif
        return false;
    }
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
    store.failMemoPairs = 0;
    if (BuildAdmitted(pc, signature, firstPair, firstAction, output, tracing, keyed))
        return true;
    if (const unsigned memoPairs = store.failMemoPairs) {
        auto& memo = store.rejects[pc >> 3];
        memo.lower = words[0];
        memo.upper = words[1];
        if (memoPairs > 1) {
            u32 next[2];
            std::memcpy(next, VU1.Micro + pc + 8u, sizeof(next));
            memo.lower2 = next[0];
            memo.upper2 = next[1];
        }
        memo.pairs = u8(memoPairs);
        memo.cls = store.failMemoClass;
        memo.valid = true;
    }
    return false;
#else
    return BuildAdmitted(pc, signature, firstPair, firstAction, output, tracing, keyed);
#endif
}
#if NW_NOJIT_VU1_FALLBACK_STATS
[[gnu::noinline]] static void FallbackLegacyStep()
{
    using namespace NWVU1FallbackStats;
    Add(LgSteps);
    if (VU1.xgkickenable) Add(LgKickInFlight);
    const u32 pc = VU1.VI[REG_TPC].UL & 0x3ff8u;
    u32 w[2];
    std::memcpy(w, VU1.Micro + pc, sizeof(w));
    const u32 lower = w[0], upper = w[1];
    if (upper & 0x40000000u) { Add(LgEbit); return; }
    if (upper & 0x18000000u) { Add(LgDT); return; }
    if (upper & 0x80000000u) { Add(LgOther); return; }
    if (!NWVU1RegisterMetadata::KnownUpper(upper) || !NWVU1RegisterMetadata::KnownLower(lower)) { Add(LgOther); return; }
    const auto dispatch = NWVU1DispatchTables::Resolve(lower, upper);
    const u32 previousCode = VU1.code;
    _VURegsNum lo{};
    VU1.code = lower; dispatch.lowerRegisters(&lo);
    VU1.code = previousCode;
    switch (lo.pipe) {
        case VUPIPE_XGKICK: Add(LgXgkick); return;
        case VUPIPE_BRANCH: Add(LgBranch); return;
        case VUPIPE_FDIV: Add((lo.VIwrite & (1u << REG_Q)) ? LgFdivIssue : LgWaitQ); return;
        case VUPIPE_EFU: Add((lo.VIwrite & (1u << REG_P)) ? LgEfuIssue : LgWaitP); return;
        default: Add(LgOther); return;
    }
}
#endif
enum class Result { Fallback, Executed, Fault };
#if NW_NOJIT_VU1_KICK_STEP_DIRECT && !NW_NOJIT_VU1_CACHED_XGKICK && !NW_NOJIT_VU1_RECORDS_KICK
[[gnu::always_inline]] inline bool KickStepDirect(Job& job) {
    if(!VU1.xgkickenable)return false;
    job.stateReady=false;
#if NW_NOJIT_VU1_BLOCK_CHAIN
    job.lastEntry=nullptr;
#endif
    NW_VU1_FB(KickDirect);
    return true;
}
#endif
inline Result TryRun(Job& job, u64 budget, bool tracing)
{
    const bool reuseState = job.stateReady;
    job.stateReady = false;
    NW_VU1_FB(TryCalls);
#if defined(NW_NOJIT_VU1_ENTRY_PC_WRAP) && NW_NOJIT_VU1_ENTRY_PC_WRAP
    if (const u32 raw = VU1.VI[REG_TPC].UL; raw & ~VU1_PROGMASK) {
        const u32 masked = raw & VU1_PROGMASK;
        VU1.VI[REG_TPC].UL = masked;
        if (job.verifiedPC == raw)
            job.verifiedPC = masked;
    }
#endif
    if (!job.admitted || !store.active || tracing || store.pool.active ||
        VU1.VI[REG_TPC].UL > 0x3ff8u || (VU1.VI[REG_TPC].UL & 7u)) {
        NW_VU1_FB(FbNotAdmitted);
        return Result::Fallback;
    }
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
    {
        const u32 memoPC = VU1.VI[REG_TPC].UL;
        auto& memo = store.rejects[memoPC >> 3];
        if (memo.valid) {
            u32 raw[2];
            std::memcpy(raw, VU1.Micro + memoPC, sizeof(raw));
#if NW_NOJIT_VU1_FAILED_BUILD_MEMO
            bool same = raw[0] == memo.lower && raw[1] == memo.upper;
            if (same && memo.pairs > 1) {
                u32 next[2];
                std::memcpy(next, VU1.Micro + memoPC + 8u, sizeof(next));
                same = next[0] == memo.lower2 && next[1] == memo.upper2;
            }
            if (same) {
#ifdef NW_VU1_FAILMEMO_TEST_HOOK
                NW_VU1_FAILMEMO_TEST_HOOK(memoPC, memo.cls, memo.pairs);
#endif
#else
            if (raw[0] == memo.lower && raw[1] == memo.upper) {
#endif
                ++store.rejectHits;
                ++store.rejectByClass[memo.cls];
                ++store.counters.fallbacks;
                NW_VU1_FB(FbMemo);
                return Result::Fallback;
            }
            memo.valid = false;
        }
    }
#endif
    Pipeline::Signature signature{};
    if (reuseState && job.verifiedCycle == VU1.cycle &&
        job.verifiedPC == VU1.VI[REG_TPC].UL) {
        signature = job.verifiedState;
        NW_VU1_FB(TryReuse);
    } else if (NW_VU1_FB(TryFullPack), !Pipeline::Pack(VU1, signature)) {
#if NW_NOJIT_VU1_FALLBACK_STATS
        NW_VU1_FB(FbPack);
        NWVU1FallbackStats::PackRefusal(VU1);
#endif
#if NW_NOJIT_VU1_LEGACY_REASONS
        NWVU1LegacyReasons::PackRefusal(VU1);
#endif
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
        ++store.packFallbacks;
#endif
        return Result::Fallback;
    }
    const u32 pc = VU1.VI[REG_TPC].UL;
#if NW_NOJIT_VU1_CACHED_FAST_INDEX
    Commands::StateID entryID=Commands::Pool::Missing;
    if(reuseState&&job.verifiedCycle==VU1.cycle&&job.verifiedPC==pc&&
       job.verifiedPoolEpoch==store.pool.epoch&&job.verifiedID<store.pool.count)
        entryID=job.verifiedID;
    if(entryID==Commands::Pool::Missing&&store.pool.count<Commands::Pool::Capacity)
        entryID=store.pool.intern(signature);
    Entry* selected=store.direct.Find(pc,entryID,store.pool,Validate);
    bool identityProven=selected!=nullptr;
    if(selected)++store.counters.cacheHits;
    if(!selected) {
        const unsigned first=Bucket(pc,signature);
        Entry* replacement=&store.entries[first];
        for(unsigned i=first;i<first+Ways;++i) {
            auto& entry=store.entries[i];
            if(entry.valid&&entry.pc==pc&&entry.entry==signature&&Validate(entry)) {
                selected=&entry;break;
            }
            if(!entry.valid||entry.age<replacement->age)replacement=&entry;
        }
        if(selected)++store.counters.cacheHits;
        if(!selected) {
            if(!Build(pc,signature,*replacement,tracing)) {
                NW_VU1_FB(FbBuild);
                ++store.counters.fallbacks;return Result::Fallback;
            }
            selected=replacement;
        }
    }
    store.direct.Publish(*selected,store.pool);
#if NW_NOJIT_VU1_PLANNED_STALL
    if(selected->needsKey&&!selected->keyed) {
        u32 kb;
        if(PendingKey(VU1,kb)) {
            Pipeline::Signature ks=signature;ks.words[0]|=kb;
            Commands::StateID kid=Commands::Pool::Missing;
            if(store.pool.count<Commands::Pool::Capacity)kid=store.pool.intern(ks);
            Entry* k=store.direct.Find(pc,kid,store.pool,Validate);
            bool kProven=k!=nullptr;
            if(!k) {
                const unsigned first=Bucket(pc,ks);
                Entry* replacement=&store.entries[first];
                for(unsigned i=first;i<first+Ways;++i) {
                    auto& entry=store.entries[i];
                    if(entry.valid&&entry.pc==pc&&entry.entry==ks&&Validate(entry)){k=&entry;break;}
                    if(!entry.valid||entry.age<replacement->age)replacement=&entry;
                }
                if(!k&&replacement!=selected&&Build(pc,ks,*replacement,tracing,true))k=replacement;
            }
            if(k&&k->valid&&k->keyed&&k->pc==pc) {
                selected=k;signature=ks;identityProven=kProven;
                store.direct.Publish(*selected,store.pool);
            }
#if NW_NOJIT_VU1_EDELAY_TRIM
            else if(!selected->valid) {
                NW_VU1_FB(FbBuild);
                ++store.counters.fallbacks;return Result::Fallback;
            }
#endif
        }
    }
#endif
#else
    const unsigned first = Bucket(pc, signature);
    Entry* selected = nullptr;
    Entry* replacement = &store.entries[first];
    for (unsigned i = first; i < first + Ways; ++i) {
        auto& entry = store.entries[i];
        if (entry.valid && entry.pc == pc && entry.entry == signature && Validate(entry)) {
            selected = &entry;
            break;
        }
        if (!entry.valid || entry.age < replacement->age)
            replacement = &entry;
    }
    if (selected)
        ++store.counters.cacheHits;
    if (!selected) {
        if (!Build(pc, signature, *replacement, tracing)) {
            NW_VU1_FB(FbBuild);
            ++store.counters.fallbacks;
            return Result::Fallback;
        }
        selected = replacement;
    }
#endif
    selected->age = ++store.age;
#if NW_NOJIT_VU1_FAST_LINK
    Certify(*selected);
#endif
#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK && NW_NOJIT_VU1_PLANNED_STALL
    store.lastKeyed = selected->keyed;
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
    if (reuseState && job.lastEntry && job.verifiedCycle == VU1.cycle && job.verifiedPC == pc) {
        Entry* p = job.lastEntry;
#if NW_VU1_LINK_SLOTS > 2
        unsigned k = 0;
        while (k < NW_VU1_LINK_SLOTS && !(p->succ[k] == selected && p->succPC[k] == pc))
            ++k;
        if (k == NW_VU1_LINK_SLOTS) {
            for (k = NW_VU1_LINK_SLOTS - 1; k > 0; --k) {
                p->succ[k] = p->succ[k - 1];
                p->succPC[k] = p->succPC[k - 1];
            }
            p->succ[0] = selected;
            p->succPC[0] = pc;
        }
#else
        const unsigned k = (p->succ[0] == selected || !p->succ[0]) ? 0u : 1u;
        p->succ[k] = selected;
        p->succPC[k] = pc;
#endif
    }
    job.lastEntry = nullptr;
#endif
    Invocation invocation{selected, &job};
#if NW_NOJIT_VU_SCOPED_NORMAL
    const auto scopedOutcome=NWVU1CachedScopedBlock::Run(job.arithmetic,
        job.scopedSlot,selected->scopedRegion,[&]() {
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
            return Commands::TrustedOwnedRunFromPackedEntry<Arithmetic>(selected->block,VU1,budget,
                store.pool,&invocation,signature,tracing,&job.verifiedState);
#else
            return Commands::RunFromPackedEntry<Arithmetic>(selected->block,VU1,budget,
                store.pool,&invocation,signature,Pipeline::NoObserver{},tracing,&job.verifiedState);
#endif
        });
    if(scopedOutcome.controlFault) {++store.counters.faults;return Result::Fault;}
    const auto& result=scopedOutcome.result;
#else
#if NW_NOJIT_VU1_DEFERRED_CONTROLS
#if defined(NW_NOJIT_VU1_ENTRY_ID_PROVEN) && NW_NOJIT_VU1_ENTRY_ID_PROVEN && NW_NOJIT_VU1_CACHED_FAST_INDEX
    const auto result = Commands::TrustedOwnedRunFromPackedEntry<Arithmetic>(selected->block,VU1,budget,
        store.pool,&invocation,signature,tracing,&job.verifiedState,identityProven
#if NW_NOJIT_VU1_BLOCK_CHAIN
#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK
        ,store.diffNoChain?nullptr:&Link
#else
        ,&Link
#endif
#endif
        );
#else
    const auto result = Commands::TrustedOwnedRunFromPackedEntry<Arithmetic>(selected->block,VU1,budget,
        store.pool,&invocation,signature,tracing,&job.verifiedState);
#endif
#else
    const auto result = Commands::RunFromPackedEntry<Arithmetic>(selected->block, VU1, budget,
        store.pool, &invocation, signature, Pipeline::NoObserver{}, tracing, &job.verifiedState);
#endif
#endif
    if (result.reason != Pipeline::Reason::Complete && result.reason != Pipeline::Reason::Budget) {
        ++store.counters.faults;
        return Result::Fault;
    }
#if NW_NOJIT_VU1_BLOCK_CHAIN
    selected = invocation.entry;
    const unsigned chainPairs = invocation.chainPairs;
    store.counters.blocksExecuted += invocation.chainBlocks;
#else
    constexpr unsigned chainPairs = 0;
#endif
#if NW_NOJIT_VU1_PENDING_LIVE_EXIT || NW_NOJIT_VU1_CACHED_BRANCH
    if (result.reason == Pipeline::Reason::Budget && result.completed == 0 && chainPairs == 0) {
        NW_VU1_FB(FbBudget0);
        ++store.counters.fallbacks;
        return Result::Fallback;
    }
#endif
    ++store.counters.blocksExecuted;
    store.counters.pairs += result.completed + chainPairs;
    job.verifiedCycle = VU1.cycle;
    job.verifiedPC = VU1.VI[REG_TPC].UL;
#if NW_NOJIT_VU1_CACHED_FAST_INDEX
    job.verifiedID=result.completed?selected->block.records[result.completed-1].afterID:
        selected->block.entryID;
    job.verifiedPoolEpoch=selected->block.poolEpoch;
#endif
    job.stateReady = true;
#if NW_NOJIT_VU1_CACHED_EBIT || NW_NOJIT_VU1_CACHED_XGKICK
    if(selected->block.tailSpecial)job.stateReady=false;
#endif
#if NW_NOJIT_VU1_BLOCK_CHAIN
    if (result.reason == Pipeline::Reason::Complete && job.stateReady)
        job.lastEntry = selected;
#endif
    return Result::Executed;
}
}
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC
extern "C" unsigned long long NWVU1DiagCachedPairs() { return NWVU1CachedRunner::store.counters.pairs; }
extern "C" unsigned long long NWVU1DiagFallbacks() {
    return NWVU1CachedRunner::store.counters.fallbacks
#if NW_NOJIT_VU1_CACHED_REJECT_MEMO
        + NWVU1CachedRunner::store.packFallbacks
#endif
        ;
}
extern "C" unsigned long long NWVU1DiagBlocks() { return NWVU1CachedRunner::store.counters.blocksExecuted; }
extern "C" unsigned long long NWVU1DiagChainHits() {
#if NW_NOJIT_VU1_BLOCK_CHAIN && NW_NOJIT_VU1_CACHED_REJECT_MEMO
    return NWVU1CachedRunner::store.chainHits;
#else
    return 0;
#endif
}
#endif
#endif
