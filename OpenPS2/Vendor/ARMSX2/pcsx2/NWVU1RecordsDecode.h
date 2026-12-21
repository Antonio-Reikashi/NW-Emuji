// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if NW_NOJIT_VU1_RECORDS_QP_FUSE
#include "NWVU1RecordsQP.h"
#endif
namespace NWVU1Records {
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_RC2_DECLARE
#include "NWVU1RecordsCover2.h"
#undef NW_RC2_DECLARE
#endif
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
#define NW_RVP_DECLARE
#include "NWVU1RecordsVIPlan.h"
#undef NW_RVP_DECLARE
#endif

#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
enum class FlagLower : u8 { None, FSAND, FSEQ, FSOR, FSSET, FMAND, FMEQ, FMOR,
    FCAND, FCEQ, FCOR, FCGET, LQI, SQI, LQD, SQD };
FlagLower SelectFlagLower(void(*)(),u32);
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
bool IsKick(void(*leaf)());
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
bool IsCoverageLeaf(void(*)(),u32);
#endif
enum class Extra : u8 { None, LQ, SQ, Move, Rotate, Mfp };
Extra SelectExtra(void(*)(),u32);
enum class BranchKind : u8 { None, Eq, Ne, Ltz, Gtz, Lez, Gez, B, Bal, Jr, Jalr };
BranchKind SelectBranch(void(*)());
enum class PipeKind : u8 { None, Q, P, WaitQ, WaitP };
PipeKind SelectPipe(void(*)());
}
