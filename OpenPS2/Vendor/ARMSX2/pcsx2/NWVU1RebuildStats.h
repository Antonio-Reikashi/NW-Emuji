// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_REBUILD_STATS
#define NW_NOJIT_VU1_REBUILD_STATS 0
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
#include <atomic>
namespace NWVU1RebuildStats {
enum : unsigned { Cold, Eviction, MicroChange, KeyMismatch, PoolReset,
    Attempts, Built, Failed, Evicted, Keyed, RawInvalidated, PoolInvalidated, Count };
inline constexpr const char* Names[Count]={"cold","eviction","micro_change","key_mismatch","pool_reset",
    "attempts","built","failed","evicted","keyed","raw_invalidated","pool_invalidated"};
inline std::atomic<unsigned long long> counts[Count]{};
inline unsigned long long start[Count]{};
inline void Snapshot(){for(unsigned i=0;i<Count;++i)start[i]=counts[i].load(std::memory_order_relaxed);}
inline void Add(unsigned i){counts[i].store(counts[i].load(std::memory_order_relaxed)+1,std::memory_order_relaxed);}
}
#define NW_VU1_REBUILD(i) NWVU1RebuildStats::Add(NWVU1RebuildStats::i)
#else
#define NW_VU1_REBUILD(i) ((void)0)
#endif
