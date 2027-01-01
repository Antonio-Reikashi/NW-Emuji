// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if (defined(NW_NOJIT_VU1_FUSED_NOP_UPPER) && NW_NOJIT_VU1_FUSED_NOP_UPPER) || (defined(NW_NOJIT_VU1_LOWER128_MASKED) && NW_NOJIT_VU1_LOWER128_MASKED) || (defined(NW_NOJIT_VU1_FUSED_MISC_LOWERS) && NW_NOJIT_VU1_FUSED_MISC_LOWERS)
#include "NWVU1FusedLower2.h"
#else
#include "NWVU1Lower128.h"
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
#include "NWVU1IntLowers.h"
#endif
namespace NWVU1FusedLower {
enum class Kind : u8 { None,LQ,LQI,SQ,SQI,IADDIU,IADDI,IADD,ISUB,IAND,IOR
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    ,ISUBIU,MTIR,MFIR,ILW,ILWR,ISW,ISWR
#endif
#if defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER
    ,Nop
#endif
};
struct Selection {Kind kind{};bool backup=true;};
Selection Select(void(*)(),u32);
template<Kind K,bool Backup>
[[gnu::always_inline]] inline void Run(VURegs& v,u32 code){
    if constexpr(K==Kind::LQ) NWVU1Lower128::Run<NWVU1Lower128::Op::LQ>(v,code);
    else if constexpr(K==Kind::LQI) NWVU1Lower128::Run<NWVU1Lower128::Op::LQI,Backup>(v,code);
    else if constexpr(K==Kind::SQ) NWVU1Lower128::Run<NWVU1Lower128::Op::SQ>(v,code);
    else if constexpr(K==Kind::SQI) NWVU1Lower128::Run<NWVU1Lower128::Op::SQI,Backup>(v,code);
#if defined(NW_NOJIT_VU1_FUSED_NOP_LOWER) && NW_NOJIT_VU1_FUSED_NOP_LOWER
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

#endif
