// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "VU.h"
#include "VUflags.h"

struct _VURegsNum {
	u8 pipe; // if 0xff, COP2
	u8 VFwrite;
	u8 VFwxyzw;
	u8 VFr0xyzw;
	u8 VFr1xyzw;
	u8 VFread0;
	u8 VFread1;
	u32 VIwrite;
	u32 VIread;
	int cycles;
};

using FnPtr_VuVoid = void (*)();
using FnPtr_VuRegsN = void(*)(_VURegsNum *VUregsn);

#if defined(NW_NOJIT_VU1_LOWER128) && NW_NOJIT_VU1_LOWER128
FnPtr_VuVoid NWVU1GetLower128Leaf(FnPtr_VuVoid original, u32 code);
#endif

alignas(16) extern const FnPtr_VuVoid VU0_LOWER_OPCODE[128];
alignas(16) extern const FnPtr_VuVoid VU0_UPPER_OPCODE[64];
alignas(16) extern const FnPtr_VuRegsN VU0regs_LOWER_OPCODE[128];
alignas(16) extern const FnPtr_VuRegsN VU0regs_UPPER_OPCODE[64];

alignas(16) extern const FnPtr_VuVoid VU1_LOWER_OPCODE[128];
alignas(16) extern const FnPtr_VuVoid VU1_UPPER_OPCODE[64];
alignas(16) extern const FnPtr_VuRegsN VU1regs_LOWER_OPCODE[128];
alignas(16) extern const FnPtr_VuRegsN VU1regs_UPPER_OPCODE[64];
extern void _vuClearFMAC(VURegs * VU);
extern void _vuTestPipes(VURegs * VU);
extern void _vuTestUpperStalls(VURegs * VU, _VURegsNum *VUregsn);
extern void _vuTestLowerStalls(VURegs * VU, _VURegsNum *VUregsn);
extern void _vuAddUpperStalls(VURegs * VU, _VURegsNum *VUregsn);
extern void _vuAddLowerStalls(VURegs * VU, _VURegsNum *VUregsn);
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
#include "NWVU1ConstMetadataReaders.h"
#endif
extern void _vuXGKICKTransfer(s32 cycles, bool flush);

#if defined(NW_NOJIT_VU1_VI_BACKUP_ELIDE) && NW_NOJIT_VU1_VI_BACKUP_ELIDE
struct NWVU1VIBackupLeaf { FnPtr_VuVoid withoutBackup{}; u8 reg{}; };
NWVU1VIBackupLeaf NWVU1GetVIBackupLeaf(FnPtr_VuVoid original, u32 code);
#endif

#if defined(NW_NOJIT_VU1_ARITH_COUNTERS) && NW_NOJIT_VU1_ARITH_COUNTERS
FnPtr_VuVoid NWVU1GetCountedUpperLeaf(FnPtr_VuVoid original);
FnPtr_VuVoid NWVU1GetCountedLowerLeaf(FnPtr_VuVoid original);
#endif

#if defined(NW_NOJIT_VU1_MOVE_NEON) && NW_NOJIT_VU1_MOVE_NEON
FnPtr_VuVoid NWVU1GetMoveNeonLeaf(FnPtr_VuVoid original,u32 code);
#endif
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
FnPtr_VuVoid NWVU1GetIntLowerLeaf(FnPtr_VuVoid original,u32 code);
#endif
