// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_LEGACY_REASONS
#define NW_NOJIT_VU1_LEGACY_REASONS 0
#endif
#if NW_NOJIT_VU1_LEGACY_REASONS
#include <atomic>
namespace NWVU1LegacyReasons {
inline constexpr const char* Names[]={"legacy_ebit","legacy_dt","legacy_kick_pending","legacy_kick_issue","legacy_other",
 "pack_fmaccount","pack_ialucount","pack_fmacreadpos","pack_fmacwritepos","pack_ialureadpos","pack_ialuwritepos",
 "pack_fdiv","pack_efu","pack_kick","pack_branch","pack_ebit","pack_delaybranch",
 "pack_fmac_sCycle","pack_fmac_Cycle","pack_fmac_regupper","pack_fmac_reglower","pack_fmac_xyzw",
 "pack_ialu_sCycle","pack_ialu_Cycle","pack_pending_enable","pack_pending_Cycle","pack_pending_sCycle","pack_pending_overflow"};
inline std::atomic<unsigned long long> counts[sizeof(Names)/sizeof(*Names)]{};
inline void Add(unsigned i){counts[i].fetch_add(1,std::memory_order_relaxed);}
inline void Legacy(const VURegs& v){
 u32 w[2];std::memcpy(w,v.Micro+(v.VI[REG_TPC].UL&0x3ff8),8);
 const bool kick=!(w[1]&0x80000000u)&&(w[0]&0xfe0007ffu)==0x800006fcu;
 Add(v.ebit||(w[1]&0x40000000u)?0:(w[1]&0x18000000u)?1:v.xgkickenable?2:kick?3:4);
}
inline void PackRefusal(const VURegs& v){
 if(v.fmaccount>4)Add(5);if(v.ialucount>4)Add(6);
 if(v.fmacreadpos>3)Add(7);if(v.fmacwritepos>3)Add(8);if(v.ialureadpos>3)Add(9);if(v.ialuwritepos>3)Add(10);
#if !NW_NOJIT_VU1_PENDING_QP && !NW_NOJIT_VU1_PENDING_LIVE_EXIT
 if(v.fdiv.enable)Add(11);if(v.efu.enable)Add(12);
#endif
#if !NW_NOJIT_VU1_CACHED_XGKICK
 if(v.xgkickenable)Add(13);
#endif
 if(v.branch)Add(14);if(v.ebit)Add(15);if(v.takedelaybranch)Add(16);
 for(unsigned n=0;n<std::min(v.fmaccount,4u);++n){const auto& p=v.fmac[(v.fmacreadpos+n)&3];
  if(p.sCycle>v.cycle)Add(17);if(p.Cycle>16)Add(18);if(p.regupper>31)Add(19);if(p.reglower>31)Add(20);
  if((p.xyzwupper|p.xyzwlower)&~15u)Add(21);}
 for(unsigned n=0;n<std::min(v.ialucount,4u);++n){const auto& p=v.ialu[(v.ialureadpos+n)&3];
  if(p.sCycle>v.cycle)Add(22);if(p.Cycle>16)Add(23);}
#if NW_NOJIT_VU1_PENDING_QP
 const auto pending=[&](const auto& p){if(!p.enable)return;
  if(p.enable!=1)Add(24);if(p.Cycle>128)Add(25);if(p.sCycle>v.cycle)Add(26);if(p.sCycle>~u64(0)-p.Cycle)Add(27);};
 pending(v.fdiv);pending(v.efu);
#endif
}
}
#endif
