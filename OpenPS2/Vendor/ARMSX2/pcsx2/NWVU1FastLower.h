// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include "VU.h"
#include <cstddef>
#include <cstring>
#if NW_NOJIT_VU1_FAST_BLEND_STORE || NW_NOJIT_VU1_FLAGS_SHORT
#include "NWVU1IPC.h"
#endif

#if defined(NW_NOJIT_VU1_VI_HISTORY_WORD) && NW_NOJIT_VU1_VI_HISTORY_WORD
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
using NWVICycle = u64;
#else
using NWVICycle = u8;
#endif
static __forceinline void NWVIPushWrite(VURegs& v, u16 old, u32 reg, NWVICycle cycle)
{
	static_assert(sizeof(VIWriteRec) == 4 && offsetof(VIWriteRec, old) == 0 && offsetof(VIWriteRec, reg) == 2 && offsetof(VIWriteRec, cyc) == 3);
	u64 newest;
	std::memcpy(&newest, &v.VIWrites[0], sizeof(newest));
	const u32 oldest = static_cast<u32>(newest >> 32);
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS && defined(__aarch64__)
	u64 record = static_cast<u64>(old) | (static_cast<u64>(static_cast<u8>(reg)) << 16);
	asm("bfi %0, %1, #24, #8" : "+r"(record) : "r"(cycle));
#else
	const u32 record = static_cast<u32>(old) | (static_cast<u32>(static_cast<u8>(reg)) << 16) | (static_cast<u32>(static_cast<u8>(cycle)) << 24);
#endif
	newest = (newest << 32) | record;
	std::memcpy(&v.VIWrites[0], &newest, sizeof(newest));
	std::memcpy(&v.VIWrites[2], &oldest, sizeof(oldest));
}
#define NW_VI_PUSH(v, oldValue, reg, cycle) NWVIPushWrite((v), (oldValue), (reg), (cycle))
#else
#define NW_VI_PUSH(v, oldValue, reg, cycle) \
	((v).VIWrites[2] = (v).VIWrites[1], (v).VIWrites[1] = (v).VIWrites[0], (v).VIWrites[0] = VIWriteRec{(oldValue), (u8)(reg), (cycle)})
#endif

namespace NWVU1FastLower
{
	enum Kind : u8
	{
		None = 0,
		LQ,
		LQI,
		SQ,
		SQI,
		IADDIU,
		IADD,
		MOVE,
		MR32,
	};

	static constexpr u8 kBackupWindow = 4;

	__forceinline void BackupVI(VURegs& VU, u32 reg)
	{
		if (reg == 0)
			return;

		if (VU.VIBackupCycles == 0)
			std::memset(VU.VIWrites, 0, sizeof(VU.VIWrites));

		const u8 now = (u8)VU.cycle;
		const u16 cur = VU.VI[reg].US[0];

		// Oldest first: the earliest write to this VI that is 3 cycles back or less
		u16 old = cur;
		for (int i = 2; i >= 0; i--)
		{
			const VIWriteRec& w = VU.VIWrites[i];
			if (w.reg == reg && (u8)(now - w.cyc) <= 3)
			{
				old = w.old;
				break;
			}
		}

		NW_VI_PUSH(VU, cur, reg, now);

		VU.VIBackupCycles = kBackupWindow;
		VU.VIRegNumber = reg;
		VU.VIOldValue = old;
	}

	struct Fields
	{
		u8 ft, fs, it, is, id, mask;
		s16 imm11;
		s16 immIADDIU;
	};

	inline Fields Decode(u32 code)
	{
		Fields f;
		f.ft = (code >> 16) & 0x1F;
		f.fs = (code >> 11) & 0x1F;
		f.it = f.ft & 0xF;
		f.is = f.fs & 0xF;
		f.id = ((code >> 6) & 0x1F) & 0xF;
		f.mask = (code >> 21) & 0xF;
		f.imm11 = (code & 0x400) ? (s16)((code & 0x3ff) | 0xfc00) : (s16)(code & 0x3ff);
		f.immIADDIU = (s16)(((code >> 10) & 0x7800) | (code & 0x7ff));
		return f;
	}

	__forceinline void CopyMasked(u32* dst, const u32* src, u8 mask)
	{
		if (mask & 8) dst[0] = src[0];
		if (mask & 4) dst[1] = src[1];
		if (mask & 2) dst[2] = src[2];
		if (mask & 1) dst[3] = src[3];
	}

#if NW_NOJIT_VU1_FAST_BLEND_STORE
	__forceinline void CopyMaskedVF(u32* dst,const u32* src,u8 mask){
		NWVU1IPC::Copy(dst,src,mask);
	}
#endif
	__forceinline u32* Mem1(VURegs& VU, u32 addr) { return (u32*)(VU.Mem + (addr & 0x3fff)); }

	__forceinline void Execute(VURegs& VU, Kind kind, const Fields& f)
	{
		switch (kind)
		{
			case LQ:
			{
				if (f.ft == 0)
					return;
				const u16 addr = (u16)((f.imm11 + VU.VI[f.is].SS[0]) * 16);
#if NW_NOJIT_VU1_FAST_BLEND_STORE
				CopyMaskedVF(VU.VF[f.ft].UL, Mem1(VU, addr), f.mask);
#else
				CopyMasked(VU.VF[f.ft].UL, Mem1(VU, addr), f.mask);
#endif
				return;
			}
			case LQI:
			{
				BackupVI(VU, f.is);
				if (f.ft)
				{
					const u32 addr = (VU.VI[f.is].US[0] * 16);
#if NW_NOJIT_VU1_FAST_BLEND_STORE
					CopyMaskedVF(VU.VF[f.ft].UL, Mem1(VU, addr), f.mask);
#else
					CopyMasked(VU.VF[f.ft].UL, Mem1(VU, addr), f.mask);
#endif
				}
				if (f.fs != 0)
					VU.VI[f.is].US[0]++;
				return;
			}
			case SQ:
			{
				const u16 addr = (u16)((f.imm11 + VU.VI[f.it].SS[0]) * 16);
				CopyMasked(Mem1(VU, addr), VU.VF[f.fs].UL, f.mask);
				return;
			}
			case SQI:
			{
				BackupVI(VU, f.it);
				const u32 addr = (VU.VI[f.it].US[0] * 16);
				CopyMasked(Mem1(VU, addr), VU.VF[f.fs].UL, f.mask);
				if (f.ft != 0)
					VU.VI[f.it].US[0]++;
				return;
			}
			case IADDIU:
			{
				if (f.it == 0)
					return;
				BackupVI(VU, f.it);
				VU.VI[f.it].SS[0] = VU.VI[f.is].SS[0] + f.immIADDIU;
				return;
			}
			case IADD:
			{
				if (f.id == 0)
					return;
				BackupVI(VU, f.id);
				VU.VI[f.id].SS[0] = VU.VI[f.is].SS[0] + VU.VI[f.it].SS[0];
				return;
			}
			case MOVE:
			{
				if (f.ft == 0)
					return;
#if NW_NOJIT_VU1_FAST_BLEND_STORE
				CopyMaskedVF(VU.VF[f.ft].UL, VU.VF[f.fs].UL, f.mask);
#else
				CopyMasked(VU.VF[f.ft].UL, VU.VF[f.fs].UL, f.mask);
#endif
				return;
			}
			case MR32:
			{
				if (f.ft == 0)
					return;
#if NW_NOJIT_VU1_FAST_BLEND_STORE
                if(f.mask){
                    auto bits=vld1q_u32(VU.VF[f.fs].UL);
                    bits=vextq_u32(bits,bits,1);
                    if(f.mask==15)vst1q_u32(VU.VF[f.ft].UL,bits);
                    else {
                        const uint32x4_t mask={f.mask&8?~0u:0u,f.mask&4?~0u:0u,f.mask&2?~0u:0u,f.mask&1?~0u:0u};
                        NWVU1IPC::Blend(VU.VF[f.ft].UL,bits,mask);
                    }
                }
#else
				const u32 tx = VU.VF[f.fs].i.x;
				if (f.mask & 8) VU.VF[f.ft].i.x = VU.VF[f.fs].i.y;
				if (f.mask & 4) VU.VF[f.ft].i.y = VU.VF[f.fs].i.z;
				if (f.mask & 2) VU.VF[f.ft].i.z = VU.VF[f.fs].i.w;
				if (f.mask & 1) VU.VF[f.ft].i.w = tx;
#endif
				return;
			}
			default:
				return;
		}
	}
}
