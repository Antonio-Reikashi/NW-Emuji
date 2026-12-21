// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_RECORDS_STATS
#define NW_NOJIT_VU1_RECORDS_STATS 0
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
#include <array>
#include <atomic>
namespace NWVU1RecordsStats {
enum Reason : unsigned { V2, Bounded, Pending, Ebit, Kick, BranchDelay, Other,
    Upper=7, Lower=Upper+64, OtherSub=Lower+128, OtherOwned=OtherSub, OtherUpperNop,
    OtherSimple, OtherSaveVF, OtherSaveClip, OtherDiscard, OtherUpperBits,
    OtherFastBind, OtherShortFused, OtherEntryHeaders, OtherEntryArithmetic,
    OtherEntryKey, OtherZeroP, OtherConflict, ReasonCount };
enum Kind : unsigned { UpperOp, LowerOp, Branch, Publish, Capture, Ialu,
    RetireQ, RetireP, LeafQ, LeafP, IssueQ, IssueP, EfuAdjust, Terminal,
#if NW_NOJIT_VU1_RECORDS_KICK
    KickCheckpoint, KickIssueOp,
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    BudgetCheck, IncomingPipes, PreparedUpperOp, ExactLowerOp, Loi, MarkEbit,
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    HeaderMaterialize,
#endif
    KindCount };
inline constexpr const char* KindNames[]={"upper","lower","branch","publish","capture","ialu",
    "retire_q","retire_p","leaf_q","leaf_p","issue_q","issue_p","efu_adjust","terminal"
#if NW_NOJIT_VU1_RECORDS_KICK
    ,"kick_checkpoint","kick_issue"
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    ,"budget_check","incoming_pipes","prepared_upper","exact_lower","loi","mark_ebit"
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    ,"header_materialize"
#endif
};
inline constexpr unsigned Pairs=ReasonCount, Records=Pairs+1, Kinds=Records+1, Count=Kinds+KindCount;
using Sample=std::array<unsigned long long,Count>;
inline std::atomic<unsigned long long> counters[Count]{};
inline void Add(unsigned i,unsigned long long n=1){counters[i].store(counters[i].load(std::memory_order_relaxed)+n,std::memory_order_relaxed);}
inline Sample Read(){Sample s{};for(unsigned i=0;i<Count;++i)s[i]=counters[i].load(std::memory_order_relaxed);return s;}
template<class Emit> inline void Report(unsigned long long from,unsigned long long to,const Sample& a,const Sample& b,Emit emit){
    if(to<=from)return;
    const double frames=double(to-from);
    for(unsigned i=0;i<ReasonCount;++i){
        constexpr const char* subs[]={"other_owned","other_upper_nop","other_simple",
            "other_save_vf","other_save_clip","other_discard","other_upper_bits",
            "other_fast_bind","other_short_fused","other_entry_headers",
            "other_entry_arithmetic","other_entry_key","other_zero_p","other_conflict"};
        static_assert(std::size(subs)==ReasonCount-OtherSub);
        const char* reason=i>=OtherSub?subs[i-OtherSub]:i>=Lower?"unsupported_lower":i>=Upper?"unsupported_upper":
            i==V2?"v2":i==Bounded?"bounded":i==Pending?"pending_without_key":
            i==Ebit?"ebit":i==Kick?"kick":i==BranchDelay?"branch_in_delay":"other";
        const unsigned kind=i>=OtherSub?0:i>=Lower?i-Lower:i>=Upper?i-Upper:0;
        if(b[i]!=a[i]||i<Upper)emit("@@NW_STATIC_FRAME_VU1_RECORDS_BLOCKS@@ from=%llu to=%llu reason=%s kind=%u count=%llu per_frame=%.3f",
            from,to,reason,kind,b[i]-a[i],double(b[i]-a[i])/frames);
    }
    emit("@@NW_STATIC_FRAME_VU1_RECORDS@@ from=%llu to=%llu pairs=%llu pairs_per_frame=%.3f records=%llu records_per_frame=%.3f",
        from,to,b[Pairs]-a[Pairs],double(b[Pairs]-a[Pairs])/frames,b[Records]-a[Records],double(b[Records]-a[Records])/frames);
    for(unsigned i=0;i<KindCount;++i)emit("@@NW_STATIC_FRAME_VU1_RECORDS_KIND@@ from=%llu to=%llu kind=%s count=%llu per_frame=%.3f",
        from,to,KindNames[i],b[Kinds+i]-a[Kinds+i],double(b[Kinds+i]-a[Kinds+i])/frames);
}
}
#endif
