// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(NW_NOJIT_VU1_RECORDS) && NW_NOJIT_VU1_RECORDS
#include "NWVU1RecordsDecode.h"
namespace NWVU1Records {
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_RC2_DECODE
#include "NWVU1RecordsCover2.h"
#undef NW_RC2_DECODE
#endif
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
#define NW_RVP_DECODE
#include "NWVU1RecordsVIPlan.h"
#undef NW_RVP_DECODE
#endif

#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
#define NW_RFL_DECODE
#include "NWVU1RecordsFlagLowers.h"
#undef NW_RFL_DECODE
#endif
#if NW_NOJIT_VU1_RECORDS_QP_FUSE
#define NW_RQP_DECODE
#include "NWVU1RecordsQP.h"
#undef NW_RQP_DECODE
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
bool IsKick(void(*leaf)()){return leaf==VU1MI_XGKICK;}
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
bool IsCoverageLeaf(void(*leaf)(),u32 code){
    if(leaf==VU1MI_FSAND||leaf==VU1MI_FSEQ||leaf==VU1MI_FSOR||leaf==VU1MI_FSSET||
       leaf==VU1MI_FMAND||leaf==VU1MI_FMEQ||leaf==VU1MI_FMOR||
       leaf==VU1MI_FCAND||leaf==VU1MI_FCEQ||leaf==VU1MI_FCOR||leaf==VU1MI_FCGET)return true;
#if defined(NW_NOJIT_VU1_LOWER128) && NW_NOJIT_VU1_LOWER128
#define NW_RC_MEM(O) if(leaf==VU1MI_##O||leaf==NWVU1GetLower128Leaf(VU1MI_##O,code))return true;
#else
#define NW_RC_MEM(O) if(leaf==VU1MI_##O)return true;
#endif
    NW_RC_MEM(LQI) NW_RC_MEM(SQI) NW_RC_MEM(LQD) NW_RC_MEM(SQD)
#undef NW_RC_MEM
    return false;
}
#endif
BranchKind SelectBranch(void(*leaf)()){
#define NW_RB(Leaf,Kind) if(leaf==VU1MI_##Leaf)return BranchKind::Kind;
    NW_RB(IBEQ,Eq) NW_RB(IBNE,Ne) NW_RB(IBLTZ,Ltz) NW_RB(IBGTZ,Gtz)
    NW_RB(IBLEZ,Lez) NW_RB(IBGEZ,Gez) NW_RB(B,B) NW_RB(BAL,Bal)
    NW_RB(JR,Jr) NW_RB(JALR,Jalr)
#undef NW_RB
    return BranchKind::None;
}
PipeKind SelectPipe(void(*leaf)()){
    if(leaf==VU1MI_DIV||leaf==VU1MI_SQRT||leaf==VU1MI_RSQRT)return PipeKind::Q;
    if(leaf==VU1MI_WAITQ)return PipeKind::WaitQ;
    if(leaf==VU1MI_WAITP)return PipeKind::WaitP;
    if(leaf==VU1MI_ESADD||leaf==VU1MI_ERSADD||leaf==VU1MI_ELENG||leaf==VU1MI_ERLENG||
       leaf==VU1MI_EATANxy||leaf==VU1MI_EATANxz||leaf==VU1MI_ESUM||leaf==VU1MI_ERCPR||
       leaf==VU1MI_ESQRT||leaf==VU1MI_ERSQRT||leaf==VU1MI_ESIN||leaf==VU1MI_EATAN||leaf==VU1MI_EEXP)
        return PipeKind::P;
    return PipeKind::None;
}
Extra SelectExtra(void(*leaf)(),u32 code){
    if(leaf==VU1MI_LQ)return Extra::LQ;
    if(leaf==VU1MI_SQ)return Extra::SQ;
    if(leaf==VU1MI_MFP)return Extra::Mfp;
    if(leaf==VU1MI_MOVE||leaf==NWVU1GetMoveNeonLeaf(VU1MI_MOVE,code))return Extra::Move;
    if(leaf==VU1MI_MR32||leaf==NWVU1GetMoveNeonLeaf(VU1MI_MR32,code))return Extra::Rotate;
    return Extra::None;
}
}
#endif
