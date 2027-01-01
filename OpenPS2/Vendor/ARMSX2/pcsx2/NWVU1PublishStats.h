// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_PUBLISH_STATS
#define NW_NOJIT_VU1_PUBLISH_STATS 0
#endif
#if NW_NOJIT_VU1_PUBLISH_STATS
#include <array>
#include <atomic>
#include <cstdint>
namespace NWVU1PublishStats {
enum : unsigned { Blocks, Selected, Retirements, DeadPublish, DeadCapture, DeadIalu,
    FlagReader, SpecialForm, Pipe, Checkpoint, Other, EntrySlot, Bounded, Pending, EligiblePublish, EligibleCapture, QPublish, Count };
using Counts=std::array<std::uint64_t,Count>;
inline std::array<std::atomic<std::uint64_t>,Count> totals{};
inline Counts Read(){Counts a{};for(unsigned i=0;i<Count;++i)a[i]=totals[i].load(std::memory_order_relaxed);return a;}
inline void Add(const Counts& a){for(unsigned i=0;i<Count;++i)totals[i].store(totals[i].load(std::memory_order_relaxed)+a[i],std::memory_order_relaxed);}
template<class Print> void Report(std::uint64_t from,std::uint64_t to,const Counts& a,const Counts& b,Print print){
    static constexpr const char* names[]={"blocks","eligible_blocks","retirements","dead_publish","dead_capture","dead_ialu",
        "barrier_flag","barrier_form","barrier_pipe","barrier_checkpoint","barrier_other","entry_slot","bounded_blocks","pending_blocks","eligible_publish","eligible_capture","barrier_qp_publish"};
    for(unsigned i=0;i<Count;++i)print("@@NW_STATIC_FRAME_VU1_PUBLISH@@ from=%llu to=%llu kind=%s per_frame=%.3f",
        (unsigned long long)from,(unsigned long long)to,names[i],to>from?double(b[i]-a[i])/double(to-from):0.0);
}
}
#endif
