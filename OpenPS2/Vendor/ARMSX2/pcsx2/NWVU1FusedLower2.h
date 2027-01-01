// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWVU1Lower128.h"
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
#include "NWVU1MoveNeon.h"
#endif
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
#include "NWVU1IntLowers.h"
#endif
namespace NWVU1FusedLower {
enum class Kind : u8 { None,LQ,LQI,SQ,SQI,IADDIU,IADDI,IADD,ISUB,IAND,IOR
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    ,ISUBIU,MTIR,MFIR,ILW,ILWR,ISW,ISWR
#endif
#if (defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER) || (defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER)
    ,Nop
#endif
#if defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED
    ,LQMasked,LQIMasked,LQDMasked,SQMasked,SQIMasked,SQDMasked
#endif
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
    ,FCAND,FCOR,FCEQ,FCSET,FCGET,FSAND,FSEQ,FSOR,FSSET,FMAND,FMEQ,FMOR,MFP,MOVE,MR32
#endif
};
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
static_assert(unsigned(Kind::MR32)<63);
#endif
struct Selection {Kind kind{};bool backup=true;};
Selection Select(void(*)(),u32);
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
#include "NWVU1FusedMiscLower.inl"
#endif
template<Kind K,bool Backup,unsigned M=15>
[[gnu::always_inline]] inline void Run(VURegs& v,u32 code){
    if constexpr(K==Kind::LQ) NWVU1Lower128::Run<NWVU1Lower128::Op::LQ>(v,code);
    else if constexpr(K==Kind::LQI) NWVU1Lower128::Run<NWVU1Lower128::Op::LQI,Backup>(v,code);
    else if constexpr(K==Kind::SQ) NWVU1Lower128::Run<NWVU1Lower128::Op::SQ>(v,code);
    else if constexpr(K==Kind::SQI) NWVU1Lower128::Run<NWVU1Lower128::Op::SQI,Backup>(v,code);
#if (defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER) || (defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER)
    else if constexpr(K==Kind::Nop) {(void)v;(void)code;}
#endif
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    else if constexpr(K==Kind::ISUBIU){const unsigned it=(code>>16)&15;if(it)NWVU1IntLowers::ISUBIU<Backup>(v,it,(code>>11)&15,code);}
    else if constexpr(K==Kind::MTIR){const unsigned it=(code>>16)&15;if(it)NWVU1IntLowers::MTIR<Backup>(v,it,(code>>11)&31,(code>>21)&3);}
    else if constexpr(K==Kind::MFIR){const unsigned ft=(code>>16)&31;if(ft)NWVU1IntLowers::MFIR(v,ft,(code>>11)&15,NWVU1IntLowers::LaneMask((code>>21)&15));}
    else if constexpr(K==Kind::ILW){const unsigned it=(code>>16)&15;if(it)NWVU1IntLowers::ILW<Backup>(v,it,(code>>11)&15,code,NWVU1IntLowers::IlwHalf(code));}
    else if constexpr(K==Kind::ILWR){const unsigned it=(code>>16)&15;if(it)NWVU1IntLowers::ILWR<Backup>(v,it,(code>>11)&15,NWVU1IntLowers::IlwHalf(code));}
    else if constexpr(K==Kind::ISW)NWVU1IntLowers::ISW(v,(code>>16)&15,(code>>11)&15,code,NWVU1IntLowers::LaneMask((code>>21)&15));
    else if constexpr(K==Kind::ISWR)NWVU1IntLowers::ISWR(v,(code>>16)&15,(code>>11)&15,NWVU1IntLowers::LaneMask((code>>21)&15));
#endif
#if defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED
#define NW_RUN_MASKED(O) else if constexpr(K==Kind::O##Masked) NWVU1Lower128::Run<NWVU1Lower128::Op::O,Backup,M>(v,code)
    NW_RUN_MASKED(LQ);NW_RUN_MASKED(LQI);NW_RUN_MASKED(LQD);
    NW_RUN_MASKED(SQ);NW_RUN_MASKED(SQI);NW_RUN_MASKED(SQD);
#undef NW_RUN_MASKED
#endif
#if defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS
    else if constexpr(K>=Kind::FCAND) RunMisc<K,M>(v,code);
#endif
    else {
        const unsigned is=(code>>11)&15,it=(code>>16)&15,id=(code>>6)&15;
        constexpr bool immediate=K==Kind::IADDIU||K==Kind::IADDI;
        const unsigned dest=immediate?it:id;
        if(!dest)return;
        if constexpr(Backup)NWVU1FastLower::BackupVI(v,dest);
        if constexpr(K==Kind::IADDIU)v.VI[dest].SS[0]=v.VI[is].SS[0]+(((code>>10)&0x7800)|(code&0x7ff));
        else if constexpr(K==Kind::IADDI){const s32 raw=(code>>6)&31;const s16 imm=raw>=16?raw-32:raw;v.VI[dest].SS[0]=v.VI[is].SS[0]+imm;}
        else if constexpr(K==Kind::IADD)v.VI[dest].SS[0]=v.VI[is].SS[0]+v.VI[it].SS[0];
        else if constexpr(K==Kind::ISUB)v.VI[dest].SS[0]=v.VI[is].SS[0]-v.VI[it].SS[0];
        else if constexpr(K==Kind::IAND)v.VI[dest].US[0]=v.VI[is].US[0]&v.VI[it].US[0];
        else if constexpr(K==Kind::IOR)v.VI[dest].US[0]=v.VI[is].US[0]|v.VI[it].US[0];
    }
}
}
