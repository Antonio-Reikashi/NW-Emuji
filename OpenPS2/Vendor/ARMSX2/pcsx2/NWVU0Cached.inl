// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#if defined(NW_NOJIT_VU0_UPPER_RECORDS) && NW_NOJIT_VU0_UPPER_RECORDS
#include "NWEEcop2Math.h"
#endif

extern int vu0branch;
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
extern u64 g_nwVU0CachedPairs, g_nwVU0CachedLegacyPairs, g_nwVU0SideEffects;
#endif

#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
u64 g_nwVU0PathStats[16];
#define NW_VU0_STAT(i) (++g_nwVU0PathStats[i])
#else
#define NW_VU0_STAT(i) ((void)0)
#endif

namespace NWVU0Cached
{
	enum : u8 { Empty = 0, Legacy, IBit, Normal };
	struct Slot
	{
		u64 raw;
		FnPtr_VuVoid upperLeaf, lowerLeaf;
		_VURegsNum uregs, lregs;
		u8 state;
		u8 discard, vfreg, vireg, fmac;
		bool upperNop, lowerNop;
#if defined(NW_NOJIT_VU0_HAZARD_MASK) && NW_NOJIT_VU0_HAZARD_MASK
		u64 upperReads, lowerReads;
#endif
	};
	alignas(64) static Slot s_slots[VU0_PROGSIZE / 8];

	static FnPtr_VuVoid UpperLeaf(u32 code)
	{
		const FnPtr_VuVoid top = VU0_UPPER_OPCODE[code & 0x3f];
		const u32 fd = (code >> 6) & 0x1f;
		if (top == VU0_UPPER_FD_00) return VU0_UPPER_FD_00_TABLE[fd];
		if (top == VU0_UPPER_FD_01) return VU0_UPPER_FD_01_TABLE[fd];
		if (top == VU0_UPPER_FD_10) return VU0_UPPER_FD_10_TABLE[fd];
		if (top == VU0_UPPER_FD_11) return VU0_UPPER_FD_11_TABLE[fd];
		return top;
	}

	static FnPtr_VuVoid LowerLeaf(u32 code)
	{
		FnPtr_VuVoid top = VU0_LOWER_OPCODE[code >> 25];
		if (top != VU0LowerOP)
			return top;
		top = VU0LowerOP_OPCODE[code & 0x3f];
		const u32 fd = (code >> 6) & 0x1f;
		if (top == VU0LowerOP_T3_00) return VU0LowerOP_T3_00_OPCODE[fd];
		if (top == VU0LowerOP_T3_01) return VU0LowerOP_T3_01_OPCODE[fd];
		if (top == VU0LowerOP_T3_10) return VU0LowerOP_T3_10_OPCODE[fd];
		if (top == VU0LowerOP_T3_11) return VU0LowerOP_T3_11_OPCODE[fd];
		return top;
	}

#if defined(NW_NOJIT_VU0_HAZARD_MASK) && NW_NOJIT_VU0_HAZARD_MASK
	static __fi u64 NWVU0RegBit(u32 reg) { return 1ull << (reg & 63); }
	static __fi u64 FmacRegs(const VURegs* VU)
	{
		u64 m = 0;
		for (int i = 0; i < 4; i++)
			m |= NWVU0RegBit(VU->fmac[i].regupper) | NWVU0RegBit(VU->fmac[i].reglower);
		return m;
	}
	static __fi u64 ReadBits(const _VURegsNum& r)
	{
		if (r.pipe != VUPIPE_FMAC) return 0;
		return (r.VFread0 ? NWVU0RegBit(r.VFread0) : 0) | (r.VFread1 ? NWVU0RegBit(r.VFread1) : 0);
	}
#endif

	[[gnu::noinline]] static void Build(Slot& s, u64 raw)
	{
		const u32 lower = static_cast<u32>(raw), upper = static_cast<u32>(raw >> 32);
		s = {};
		s.raw = raw;
		if (upper & 0x78000000u)
		{
			s.state = Legacy;
			return;
		}
		const u32 code = VU0.code;
		VU0.code = upper;
		VU0regs_UPPER_OPCODE[upper & 0x3f](&s.uregs);
		s.upperLeaf = UpperLeaf(upper);
		s.upperNop = s.upperLeaf == VU0MI_NOP;
		if (upper & 0x80000000u)
		{
			s.fmac = s.uregs.pipe == VUPIPE_FMAC;
			s.state = IBit;
		}
		else
		{
			VU0.code = lower;
			VU0regs_LOWER_OPCODE[lower >> 25](&s.lregs);
			s.lowerLeaf = LowerLeaf(lower);
			s.lowerNop = s.lowerLeaf == VU0MI_NOP;
			const _VURegsNum& u = s.uregs;
			const _VURegsNum& l = s.lregs;
			if (u.VFwrite)
			{
				if (l.VFwrite == u.VFwrite) s.discard = 1;
				if (l.VFread0 == u.VFwrite || l.VFread1 == u.VFwrite) s.vfreg = u.VFwrite;
			}
			if (u.VIread & (1 << REG_CLIP_FLAG))
			{
				if (l.VIwrite & (1 << REG_CLIP_FLAG)) s.discard = 1;
				if (l.VIread & (1 << REG_CLIP_FLAG)) s.vireg = REG_CLIP_FLAG;
			}
			s.fmac = (u.pipe == VUPIPE_FMAC || l.pipe == VUPIPE_FMAC) ? 1 : 0;
			s.state = Normal;
		}
		VU0.code = code;
#if defined(NW_NOJIT_VU0_HAZARD_MASK) && NW_NOJIT_VU0_HAZARD_MASK
		s.upperReads = ReadBits(s.uregs);
		s.lowerReads = ReadBits(s.lregs);
#endif
	}

#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
#define NWVU0_META(field) (&s.field)
#else
#define NWVU0_META(field) (&field##Copy)
#endif

	[[gnu::always_inline]] static inline void Step()
	{
		VURegs* VU = &VU0;
		VU0.VI[REG_TPC].UL &= VU0_PROGMASK;
		const u32 pc = VU0.VI[REG_TPC].UL;
		NW_VU0_STAT(2);
		if (pc & 7) [[unlikely]]
		{
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
			++g_nwVU0CachedLegacyPairs;
#endif
			NW_VU0_STAT(3);
			vu0Exec(VU);
			return;
		}
		u64 raw;
		std::memcpy(&raw, VU0.Micro + pc, 8);
		Slot& s = s_slots[pc >> 3];
		if (s.raw != raw || s.state == Empty) [[unlikely]]
			Build(s, raw);
		if (s.state == Legacy) [[unlikely]]
		{
			NW_VU0_STAT(3);
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
			++g_nwVU0CachedLegacyPairs;
			if (static_cast<u32>(raw >> 32) & 0x18000000u)
				++g_nwVU0SideEffects;
#endif
			vu0Exec(VU);
			return;
		}
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
		++g_nwVU0CachedPairs;
#endif
		const u32 lowerWord = static_cast<u32>(raw), upperWord = static_cast<u32>(raw >> 32);
#if !(defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA)
		_VURegsNum uregsCopy = s.uregs, lregsCopy = s.lregs;
#endif

		VU->cycle++;
		VU->VI[REG_TPC].UL += 8;
		VU->code = upperWord;
		u64 cyclesBeforeOp = VU0.cycle - 1;
#if defined(NW_NOJIT_VU0_HAZARD_MASK) && NW_NOJIT_VU0_HAZARD_MASK
		const u64 fmacRegs = FmacRegs(VU);
		if (s.upperReads & fmacRegs)
			_vuTestUpperStalls(VU, NWVU0_META(uregs));
#else
		_vuTestUpperStalls(VU, NWVU0_META(uregs));
#endif

		if (s.state == IBit)
		{
			NW_VU0_STAT(4);
			_vuTestPipes(VU);
			if (VU->VIBackupCycles > 0)
				VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);
			VU->code = upperWord;
			if (!s.upperNop)
				s.upperLeaf();
			VU->VI[REG_I].UL = lowerWord;
		}
		else
		{
			NW_VU0_STAT(5);
			VECTOR _VF;
			VECTOR _VFc;
			REG_VI _VI;
			REG_VI _VIc;

			VU->code = lowerWord;
#if defined(NW_NOJIT_VU0_HAZARD_MASK) && NW_NOJIT_VU0_HAZARD_MASK
			if (s.lregs.pipe == VUPIPE_FMAC && !(s.lowerReads & fmacRegs))
				_vuTestALUStalls(VU, &s.lregs);
			else
				_vuTestLowerStalls(VU, NWVU0_META(lregs));
#else
			_vuTestLowerStalls(VU, NWVU0_META(lregs));
#endif
			_vuTestPipes(VU);
			if (VU->VIBackupCycles > 0)
				VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);
			vu0branch = s.lregs.pipe == VUPIPE_BRANCH;

			const int vfreg = s.vfreg, vireg = s.vireg;
			if (vfreg)
				_VF = VU->VF[vfreg];
			if (vireg)
				_VI = VU0.VI[vireg];

			VU->code = upperWord;
			if (!s.upperNop)
				s.upperLeaf();

			if (s.discard == 0)
			{
				if (vfreg)
				{
					_VFc = VU->VF[vfreg];
					VU->VF[vfreg] = _VF;
				}
				if (vireg)
				{
					_VIc = VU->VI[vireg];
					VU->VI[vireg] = _VI;
				}

				VU->code = lowerWord;
				if (!s.lowerNop)
					s.lowerLeaf();

				if (vfreg)
					VU->VF[vfreg] = _VFc;
				if (vireg)
					VU->VI[vireg] = _VIc;
			}
		}

		if (s.fmac)
			_vuClearFMAC(VU);

		_vuAddUpperStalls(VU, NWVU0_META(uregs));
		_vuAddLowerStalls(VU, NWVU0_META(lregs));

		if (VU->branch > 0)
		{
			if (VU->branch-- == 1)
			{
				VU->VI[REG_TPC].UL = VU->branchpc;

				if (VU->takedelaybranch)
				{
					DevCon.Warning("VU0 - Branch/Jump in Delay Slot");
					VU->branch = 1;
					VU->branchpc = VU->delaybranchpc;
					VU->takedelaybranch = false;
				}
			}
		}

		if (VU->ebit > 0)
		{
			if (VU->ebit-- == 1)
			{
				VU->VIBackupCycles = 0;
				_vuFlushAll(VU);
				VU0.VI[REG_VPU_STAT].UL &= ~0x1;
				vif0Regs.stat.VEW = false;
			}
		}

		if (s.fmac)
			VU->fmacwritepos = (VU->fmacwritepos + 1) & 3;
	}
#undef NWVU0_META
}

#if defined(NW_NOJIT_VU0_BLOCKS) && NW_NOJIT_VU0_BLOCKS
namespace NWVU0Blocks
{
	using NWVU0Cached::Slot;
	constexpr u32 kMax = 64;
	enum : u8 { HazNone = 0, HazMask = 1, HazFull = 2 };
#if defined(NW_NOJIT_VU0_UPPER_RECORDS) && NW_NOJIT_VU0_UPPER_RECORDS
	enum : u8 { UpNone = 0, UpAdd, UpSub, UpMul, UpMadd, UpMsub };
	enum : u8 { SrcVector = 0, SrcBroadcast, SrcI, SrcQ, SrcCross };
	struct Upper
	{
		u8 op, src, bc, fs, ft, fd, mask, acc;
	};

	static constexpr u8 kBroadcastOps[4] = {UpAdd, UpSub, UpMadd, UpMsub};

	static Upper DecodeUpper(u32 code)
	{
		Upper u{};
		u.fs = (code >> 11) & 31;
		u.ft = (code >> 16) & 31;
		u.fd = (code >> 6) & 31;
		u.mask = (code >> 21) & 15;
		auto set = [&u](u8 op, u8 src, u8 bc, u8 acc) { u.op = op; u.src = src; u.bc = bc; u.acc = acc; };
		const u32 f = code & 63;
		if (f < 60)
		{
			if (f < 16) set(kBroadcastOps[f >> 2], SrcBroadcast, f & 3, 0);
			else if (f >= 24 && f < 28) set(UpMul, SrcBroadcast, f & 3, 0);
			else switch (f)
			{
				case 28: set(UpMul, SrcQ, 0, 0); break;
				case 30: set(UpMul, SrcI, 0, 0); break;
				case 32: set(UpAdd, SrcQ, 0, 0); break;
				case 33: set(UpMadd, SrcQ, 0, 0); break;
				case 34: set(UpAdd, SrcI, 0, 0); break;
				case 35: set(UpMadd, SrcI, 0, 0); break;
				case 36: set(UpSub, SrcQ, 0, 0); break;
				case 37: set(UpMsub, SrcQ, 0, 0); break;
				case 38: set(UpSub, SrcI, 0, 0); break;
				case 39: set(UpMsub, SrcI, 0, 0); break;
				case 40: set(UpAdd, SrcVector, 0, 0); break;
				case 41: set(UpMadd, SrcVector, 0, 0); break;
				case 42: set(UpMul, SrcVector, 0, 0); break;
				case 44: set(UpSub, SrcVector, 0, 0); break;
				case 45: set(UpMsub, SrcVector, 0, 0); break;
				case 46: set(UpMsub, SrcCross, 0, 0); break;
			}
		}
		else
		{
			const u32 g = (code & 3) | ((code >> 4) & 124);
			if (g < 16) set(kBroadcastOps[g >> 2], SrcBroadcast, g & 3, 1);
			else if (g >= 24 && g < 28) set(UpMul, SrcBroadcast, g & 3, 1);
			else switch (g)
			{
				case 28: set(UpMul, SrcQ, 0, 1); break;
				case 30: set(UpMul, SrcI, 0, 1); break;
				case 32: set(UpAdd, SrcQ, 0, 1); break;
				case 33: set(UpMadd, SrcQ, 0, 1); break;
				case 34: set(UpAdd, SrcI, 0, 1); break;
				case 35: set(UpMadd, SrcI, 0, 1); break;
				case 36: set(UpSub, SrcQ, 0, 1); break;
				case 37: set(UpMsub, SrcQ, 0, 1); break;
				case 38: set(UpSub, SrcI, 0, 1); break;
				case 39: set(UpMsub, SrcI, 0, 1); break;
				case 40: set(UpAdd, SrcVector, 0, 1); break;
				case 41: set(UpMadd, SrcVector, 0, 1); break;
				case 42: set(UpMul, SrcVector, 0, 1); break;
				case 44: set(UpSub, SrcVector, 0, 1); break;
				case 45: set(UpMsub, SrcVector, 0, 1); break;
				case 46: set(UpMul, SrcCross, 0, 1); break;
			}
		}
		return u;
	}

	static __fi bool RunUpper(const Upper& u)
	{
		using namespace NWEEcop2Math;
		VURegs* VU = &VU0;
		uint32x4_t a = vld1q_u32(VU->VF[u.fs].UL);
		uint32x4_t b;
		switch (u.src)
		{
			case SrcBroadcast: b = All(VU->VF[u.ft].UL[u.bc]); break;
			case SrcI: b = All(VU->VI[REG_I].UL); break;
			case SrcQ: b = All(VU->VI[REG_Q].UL); break;
			default: b = vld1q_u32(VU->VF[u.ft].UL); break;
		}
		if (u.src == SrcCross)
		{
			const u8 ai[16] = {4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15};
			const u8 bi[16] = {8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 255, 255, 255, 255};
			a = vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a), vld1q_u8(ai)));
			b = vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(b), vld1q_u8(bi)));
		}
		const uint32x4_t active = Active(u.mask);
		const uint32x4_t acc = vld1q_u32(VU->ACC.UL);
		uint32x4_t bits;
		u32 sticky = 0;
		switch (u.op)
		{
			case UpAdd:
			case UpSub:
				if (!Add(a, b, u.op == UpSub, active, bits)) return false;
				break;
			case UpMul:
				if (!Mul(a, b, active, bits)) return false;
				break;
			default:
			{
				uint32x4_t product;
				if (!Mul(a, b, active, product)) return false;
				sticky = CauseOnly(product, active);
				if (!Add(acc, product, u.op == UpMsub, active, bits)) return false;
				break;
			}
		}
		const u32 packed = Pack(bits, active);
		const u32 cause = Cause(packed);
		VU->macflag = (VU->macflag & 0xffff0000u) | packed;
		VU->statusflag = (VU->statusflag & 0xfc0u) | ((cause | sticky) << 6) | cause;
		if (u.acc)
			vst1q_u32(VU->ACC.UL, vbslq_u32(active, bits, acc));
		else
		{
			u32* dst = u.fd ? VU->VF[u.fd].UL : RDzero.UL;
			vst1q_u32(dst, vbslq_u32(active, bits, vld1q_u32(dst)));
		}
		return true;
	}
	static bool s_upperEnvironment = false;

#if defined(NW_NOJIT_VU0_UPPER_KINDS) && NW_NOJIT_VU0_UPPER_KINDS
	static constexpr u8 UpperKind(u8 op, u8 src, u8 acc) { return static_cast<u8>(1 + ((op - 1) * 5 + src) * 2 + acc); }

	template <u8 op, u8 src, u8 acc>
	static __fi bool UpperOf(const Upper& u)
	{
		using namespace NWEEcop2Math;
		VURegs* VU = &VU0;
		uint32x4_t a = vld1q_u32(VU->VF[u.fs].UL);
		uint32x4_t b;
		if constexpr (src == SrcBroadcast) b = All(VU->VF[u.ft].UL[u.bc]);
		else if constexpr (src == SrcI) b = All(VU->VI[REG_I].UL);
		else if constexpr (src == SrcQ) b = All(VU->VI[REG_Q].UL);
		else b = vld1q_u32(VU->VF[u.ft].UL);
		if constexpr (src == SrcCross)
		{
			const u8 ai[16] = {4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15};
			const u8 bi[16] = {8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 255, 255, 255, 255};
			a = vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a), vld1q_u8(ai)));
			b = vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(b), vld1q_u8(bi)));
		}
		const uint32x4_t active = Active(u.mask);
		const uint32x4_t accv = vld1q_u32(VU->ACC.UL);
		uint32x4_t bits, product;
		if constexpr (op == UpAdd || op == UpSub)
		{
			if (!Add(a, b, op == UpSub, active, bits)) return false;
		}
		else if constexpr (op == UpMul)
		{
			if (!Mul(a, b, active, bits)) return false;
		}
		else
		{
			if (!Mul(a, b, active, product)) return false;
			if (!Add(accv, product, op == UpMsub, active, bits)) return false;
		}
		u32 sticky = 0;
		if constexpr (op == UpMadd || op == UpMsub)
			sticky = CauseOnly(product, active);
		const u32 packed = Pack(bits, active);
		const u32 cause = Cause(packed);
		VU->macflag = (VU->macflag & 0xffff0000u) | packed;
		VU->statusflag = (VU->statusflag & 0xfc0u) | ((cause | sticky) << 6) | cause;
		if constexpr (acc != 0)
			vst1q_u32(VU->ACC.UL, vbslq_u32(active, bits, accv));
		else
		{
			u32* dst = u.fd ? VU->VF[u.fd].UL : RDzero.UL;
			vst1q_u32(dst, vbslq_u32(active, bits, vld1q_u32(dst)));
		}
		return true;
	}

	static __fi bool UpperByKind(u8 kind, const Upper& u)
	{
#define NWVU0_KIND(op, src, acc) case UpperKind(op, src, acc): return UpperOf<op, src, acc>(u);
#define NWVU0_KINDS(op, acc) NWVU0_KIND(op, SrcVector, acc) NWVU0_KIND(op, SrcBroadcast, acc) NWVU0_KIND(op, SrcI, acc) \
	NWVU0_KIND(op, SrcQ, acc) NWVU0_KIND(op, SrcCross, acc)
		switch (kind)
		{
			NWVU0_KINDS(UpAdd, 0) NWVU0_KINDS(UpSub, 0) NWVU0_KINDS(UpMul, 0) NWVU0_KINDS(UpMadd, 0) NWVU0_KINDS(UpMsub, 0)
			NWVU0_KINDS(UpAdd, 1) NWVU0_KINDS(UpSub, 1) NWVU0_KINDS(UpMul, 1) NWVU0_KINDS(UpMadd, 1) NWVU0_KINDS(UpMsub, 1)
			default: return false;
		}
#undef NWVU0_KINDS
#undef NWVU0_KIND
	}
#endif
#endif

	struct Rec
	{
		Slot s;
		fmacPipe entry;
		u8 hazU, hazL, tail, ialu;
		u8 full;
		u8 lfmac;
#if defined(NW_NOJIT_VU0_UPPER_RECORDS) && NW_NOJIT_VU0_UPPER_RECORDS
		Upper up;
#endif
#if defined(NW_NOJIT_VU0_RECORDS) && NW_NOJIT_VU0_RECORDS
		u8 run;
		u8 flagRead;
		s8 lastFmac, lastStatus, lastClip;
		u8 fmacBefore;
		u8 lowKind;
		u8 ialuEntry;
		u8 ialuBefore;
		s8 lastIalu;
		u64 reads;
#endif
#if defined(NW_NOJIT_VU0_UPPER_KINDS) && NW_NOJIT_VU0_UPPER_KINDS
		u8 upKind;
#endif
	};
	struct Block
	{
		u64 raw[kMax];
		Rec rec[kMax];
		u32 n;
		bool built;
		u64 checkedRun;
		bool divides;
	};
	static Block* s_blocks;
	static u64 s_run = 0;

	static bool Admit(const Slot& s)
	{
		if (s.state != NWVU0Cached::Normal) return false;
		return s.lregs.pipe != VUPIPE_XGKICK;
	}

	static bool Hit(const _VURegsNum& w, bool upper, u32 reg, u32 xyzw)
	{
		(void)upper;
		return w.pipe == VUPIPE_FMAC && reg && w.VFwrite == reg && (w.VFwxyzw & xyzw);
	}

	static u8 Plan(const Block& b, u32 k, const _VURegsNum& r)
	{
		if (r.pipe != VUPIPE_FMAC || (!r.VFread0 && !r.VFread1)) return HazNone;
		for (u32 j = (k >= 3 ? k - 3 : 0); j < k; j++)
		{
			const Slot& w = b.rec[j].s;
			if (Hit(w.uregs, true, r.VFread0, r.VFr0xyzw) || Hit(w.uregs, true, r.VFread1, r.VFr1xyzw) ||
				Hit(w.lregs, false, r.VFread0, r.VFr0xyzw) || Hit(w.lregs, false, r.VFread1, r.VFr1xyzw))
				return HazFull;
		}
		return k < 3 ? HazMask : HazNone;
	}

#if defined(NW_NOJIT_VU0_RECORDS) && NW_NOJIT_VU0_RECORDS
	static void FormRuns(Block& b);
#endif

	[[gnu::noinline]] static void Form(Block& b, u32 pc)
	{
		b.built = true;
		b.n = 0;
		b.divides = false;
		for (u32 k = 0; k < kMax; k++)
		{
			const u32 p = pc + k * 8;
			if (p + 8 > VU0_PROGSIZE) break;
			u64 raw;
			std::memcpy(&raw, VU0.Micro + p, 8);
			Rec& r = b.rec[k];
			NWVU0Cached::Build(r.s, raw);
			if (!Admit(r.s))
			{
				if (k == 0) b.raw[0] = raw;
				break;
			}
			b.raw[k] = raw;
			b.n = k + 1;
			if (r.s.lregs.pipe == VUPIPE_BRANCH)
			{
				if (k + 1 < kMax && p + 16 <= VU0_PROGSIZE)
				{
					std::memcpy(&raw, VU0.Micro + p + 8, 8);
					Rec& d = b.rec[k + 1];
					NWVU0Cached::Build(d.s, raw);
					if (Admit(d.s) && d.s.lregs.pipe != VUPIPE_BRANCH)
					{
						b.raw[k + 1] = raw;
						b.n = k + 2;
					}
				}
				break;
			}
		}
		for (u32 k = 0; k < b.n; k++)
		{
			Rec& r = b.rec[k];
			std::memset(&r.entry, 0, sizeof(r.entry));
			if (r.s.uregs.pipe == VUPIPE_FMAC)
			{
				r.entry.regupper = r.s.uregs.VFwrite;
				r.entry.xyzwupper = r.s.uregs.VFwxyzw;
				r.entry.flagreg = r.s.uregs.VIwrite;
			}
			if (r.s.lregs.pipe == VUPIPE_FMAC)
			{
				r.entry.reglower = r.s.lregs.VFwrite;
				r.entry.xyzwlower = r.s.lregs.VFwxyzw;
				r.entry.flagreg |= r.s.lregs.VIwrite;
			}
			r.entry.Cycle = 4;
			r.ialu = r.s.lregs.pipe == VUPIPE_IALU;
			r.full = r.s.lregs.pipe == VUPIPE_FDIV || r.s.lregs.pipe == VUPIPE_EFU;
			r.lfmac = r.s.lregs.pipe == VUPIPE_FMAC;
			b.divides |= r.full != 0;
			r.hazU = Plan(b, k, r.s.uregs);
			r.hazL = Plan(b, k, r.s.lregs);
			r.tail = r.s.lregs.pipe == VUPIPE_BRANCH || (k > 0 && b.rec[k - 1].s.lregs.pipe == VUPIPE_BRANCH);
#if defined(NW_NOJIT_VU0_UPPER_RECORDS) && NW_NOJIT_VU0_UPPER_RECORDS
			r.up = r.s.upperNop ? Upper{} : DecodeUpper(static_cast<u32>(b.raw[k] >> 32));
#if defined(NW_NOJIT_VU0_UPPER_KINDS) && NW_NOJIT_VU0_UPPER_KINDS
			r.upKind = r.up.op ? UpperKind(r.up.op, r.up.src, r.up.acc) : 0;
#endif
#endif
		}
#if defined(NW_NOJIT_VU0_RECORDS) && NW_NOJIT_VU0_RECORDS
		FormRuns(b);
#endif
	}

#if defined(NW_NOJIT_VU0_RECORDS) && NW_NOJIT_VU0_RECORDS
	constexpr u32 kFlagRegs = (1u << REG_MAC_FLAG) | (1u << REG_STATUS_FLAG) | (1u << REG_CLIP_FLAG);

	static bool Timed(const Rec& r)
	{
		const Slot& s = r.s;
		if (r.full || r.tail || r.hazU == HazFull || r.hazL == HazFull) return false;
		if (r.ialu && s.lregs.cycles != 0 && s.lregs.cycles != 4) return false;
		if (s.discard || s.vireg) return false;
		if (s.lregs.pipe == VUPIPE_BRANCH || s.lregs.pipe == VUPIPE_XGKICK) return false;
		if (s.lregs.VIwrite & kFlagRegs) return false;
		return true;
	}

	enum : u8 { LowLeaf = 0, LowLQ, LowLQI, LowSQ, LowSQI, LowMOVE, LowMR32, LowIADD, LowISUB, LowIAND, LowIOR, LowIADDIU, LowISUBIU, LowFCGET };
	static u8 LowerKind(const Slot& s)
	{
		if (s.lowerNop) return LowLeaf;
		const FnPtr_VuVoid f = s.lowerLeaf;
		if (f == VU0MI_LQ) return LowLQ;
		if (f == VU0MI_LQI) return LowLQI;
		if (f == VU0MI_SQ) return LowSQ;
		if (f == VU0MI_SQI) return LowSQI;
		if (f == VU0MI_MOVE) return LowMOVE;
		if (f == VU0MI_MR32) return LowMR32;
		if (f == VU0MI_IADD) return LowIADD;
		if (f == VU0MI_ISUB) return LowISUB;
		if (f == VU0MI_IAND) return LowIAND;
		if (f == VU0MI_IOR) return LowIOR;
		if (f == VU0MI_IADDIU) return LowIADDIU;
		if (f == VU0MI_ISUBIU) return LowISUBIU;
		if (f == VU0MI_FCGET) return LowFCGET;
		return LowLeaf;
	}

	[[gnu::noinline]] static void FormRuns(Block& b)
	{
		s8 lastF = -1, lastS = -1, lastC = -1, lastI = -1;
		u8 before = 0, ialuBefore = 0;
		bool waits[kMax] = {};
		for (u32 k = 0; k < b.n; k++)
		{
			Rec& r = b.rec[k];
			r.ialuEntry = r.ialu && r.s.lregs.cycles != 0;
			r.lowKind = LowerKind(r.s);
			r.ialuBefore = ialuBefore;
			for (u32 j = k >= 3 ? k - 3 : 0; j < k; j++)
				if (b.rec[j].ialu && b.rec[j].s.lregs.cycles != 0 && (b.rec[j].s.lregs.VIwrite & r.s.lregs.VIread & ~1u))
					waits[k] = true;
			if (r.ialuEntry)
			{
				++ialuBefore;
				lastI = static_cast<s8>(k);
			}
			r.lastIalu = lastI;
			r.fmacBefore = before;
			if (r.s.fmac)
			{
				++before;
				lastF = static_cast<s8>(k);
				if (r.entry.flagreg & (1 << REG_STATUS_FLAG)) lastS = static_cast<s8>(k);
				if (r.entry.flagreg & (1 << REG_CLIP_FLAG)) lastC = static_cast<s8>(k);
			}
			r.lastFmac = lastF; r.lastStatus = lastS; r.lastClip = lastC;
			r.flagRead = (r.s.lregs.VIread & kFlagRegs) != 0;
			r.reads = r.s.upperReads | r.s.lowerReads;
		}
		u8 len = 0;
		for (u32 k = b.n; k-- > 0;)
		{
			len = Timed(b.rec[k]) && !waits[k] ? static_cast<u8>(len + 1) : 0;
			b.rec[k].run = len;
		}
	}

	static __fi void RetireInto(const fmacPipe& e, u32& mac, u32& status, u32& clip)
	{
		if (e.flagreg & (1 << REG_CLIP_FLAG))
			clip = e.clipflag;
		if (e.flagreg & (1 << REG_STATUS_FLAG))
			status = (status & 0x30) | (e.statusflag & 0xFC0) | (e.statusflag & 0xF);
		else
			status = (status & 0xFF0) | (e.statusflag & 0x3C0) | (e.statusflag & 0xF);
		mac = e.macflag;
	}

	struct TimedRun
	{
		u64 c;
		u32 s;
		u32 queued;
		u32 rp, wp;
		u32 pos[4];
		u32 mac0, status0, clip0;
		u32 mac[kMax], status[kMax], clip[kMax];
	};

	[[gnu::noinline]] static void Publish(const Block& b, const TimedRun& t, u32 p)
	{
		VURegs* VU = &VU0;
		u32 mac = t.mac0, status = t.status0, clip = t.clip0;
		if (p >= 4)
		{
			const s32 j = b.rec[t.s + p - 4].lastFmac;
			if (j >= static_cast<s32>(t.s) && b.rec[j].lastStatus >= static_cast<s32>(t.s) && b.rec[j].lastClip >= static_cast<s32>(t.s))
			{
				const s32 ls = b.rec[j].lastStatus;
				VU->VI[REG_MAC_FLAG].UL = t.mac[j];
				VU->VI[REG_STATUS_FLAG].UL = (status & 0x30) | (t.status[ls] & 0xFC0) | (t.status[j] & 0x3CF);
				VU->VI[REG_CLIP_FLAG].UL = t.clip[b.rec[j].lastClip];
				return;
			}
		}
		for (u32 i = 0; i < t.queued && t.pos[i] <= p; i++)
			RetireInto(VU->fmac[(t.rp + i) & 3], mac, status, clip);
		if (p >= 4)
		{
			const s32 j = b.rec[t.s + p - 4].lastFmac;
			if (j >= static_cast<s32>(t.s))
			{
				const s32 ls = b.rec[j].lastStatus, lc = b.rec[j].lastClip;
				if (ls >= static_cast<s32>(t.s))
					status = (status & 0x30) | (t.status[ls] & 0xFC0) | (t.status[j] & 0x3CF);
				else
					status = (status & 0xFF0) | (t.status[j] & 0x3CF);
				if (lc >= static_cast<s32>(t.s))
					clip = t.clip[lc];
				mac = t.mac[j];
			}
		}
		VU->VI[REG_MAC_FLAG].UL = mac;
		VU->VI[REG_STATUS_FLAG].UL = status;
		VU->VI[REG_CLIP_FLAG].UL = clip;
	}

	static __fi bool FmacWaits(const VURegs* VU, u32 reg, u32 xyzw, u64 at)
	{
		for (u32 i = 0; i < VU->fmaccount; i++)
		{
			const fmacPipe& e = VU->fmac[(VU->fmacreadpos + i) & 3];
			if (at - e.sCycle >= e.Cycle) continue;
			if ((e.regupper == reg && (e.xyzwupper & xyzw)) || (e.reglower == reg && (e.xyzwlower & xyzw))) return true;
		}
		return false;
	}
	static __fi bool HalfWaits(const VURegs* VU, const _VURegsNum& r, u64 at)
	{
		if (r.pipe != VUPIPE_FMAC) return false;
		return (r.VFread0 && FmacWaits(VU, r.VFread0, r.VFr0xyzw, at)) || (r.VFread1 && FmacWaits(VU, r.VFread1, r.VFr1xyzw, at));
	}
	[[gnu::noinline]] static bool CanTime(const Block& b, u32 s, u32 m)
	{
		const VURegs* VU = &VU0;
		if (VU->fdiv.enable || VU->efu.enable || VU->branch) return false;
		const u64 c = VU->cycle;
		for (u32 i = 0; i < VU->fmaccount; i++)
		{
			const fmacPipe& e = VU->fmac[(VU->fmacreadpos + i) & 3];
			if (e.sCycle + e.Cycle > c + 4) return false;
		}
		for (u32 i = 0; i < VU->ialucount; i++)
		{
			const ialuPipe& e = VU->ialu[(VU->ialureadpos + i) & 3];
			if (e.sCycle + e.Cycle > c + 4) return false;
		}
		u64 regs = 0;
		for (u32 i = 0; i < VU->fmaccount; i++)
		{
			const fmacPipe& e = VU->fmac[(VU->fmacreadpos + i) & 3];
			regs |= NWVU0Cached::NWVU0RegBit(e.regupper) | NWVU0Cached::NWVU0RegBit(e.reglower);
		}
		for (u32 i = 0; i < 4 && i < m; i++)
		{
			const Rec& r = b.rec[s + i];
			const u64 at = c + i + 1;
			if (r.reads & regs)
			{
				if (r.hazU == HazMask && HalfWaits(VU, r.s.uregs, at)) return false;
				if (r.hazL == HazMask && HalfWaits(VU, r.s.lregs, at)) return false;
			}
			for (u32 j = 0; j < VU->ialucount; j++)
			{
				const ialuPipe& e = VU->ialu[(VU->ialureadpos + j) & 3];
				if (at - e.sCycle < e.Cycle && (e.reg & r.s.lregs.VIread & ~1u)) return false;
			}
		}
		return true;
	}

	[[gnu::noinline]] static void RunTimed(const Block& b, u32 s, u32 m)
	{
		VURegs* VU = &VU0;
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
		g_nwVU0CachedPairs += m;
#endif
		TimedRun t;
		t.c = VU->cycle;
		t.s = s;
		t.queued = VU->fmaccount;
		t.rp = VU->fmacreadpos;
		t.wp = VU->fmacwritepos;
		u32 prev = 0;
		for (u32 i = 0; i < t.queued; i++)
		{
			const fmacPipe& e = VU->fmac[(t.rp + i) & 3];
			const s64 own = static_cast<s64>(e.sCycle + e.Cycle) - static_cast<s64>(t.c) - 1;
			prev = std::max<u32>(prev, own > 0 ? static_cast<u32>(own) : 0u);
			t.pos[i] = prev;
		}
		const u32 iqueued = VU->ialucount, irp = VU->ialureadpos, iwp = VU->ialuwritepos;
		u32 iretired = 0;
		{
			u32 ipos = 0;
			for (u32 i = 0; i < iqueued; i++)
			{
				const ialuPipe& e = VU->ialu[(irp + i) & 3];
				const s64 own = static_cast<s64>(e.sCycle + e.Cycle) - static_cast<s64>(t.c) - 1;
				ipos = std::max<u32>(ipos, own > 0 ? static_cast<u32>(own) : 0u);
				if (ipos <= m - 1) iretired++;
			}
		}
		t.mac0 = VU->VI[REG_MAC_FLAG].UL;
		t.status0 = VU->VI[REG_STATUS_FLAG].UL;
		t.clip0 = VU->VI[REG_CLIP_FLAG].UL;
#if defined(NW_NOJIT_VU0_UPPER_KINDS) && NW_NOJIT_VU0_UPPER_KINDS
		const bool environment = s_upperEnvironment;
#endif
		for (u32 p = 0; p < m; p++)
		{
			const Rec& r = b.rec[s + p];
			const Slot& sl = r.s;
			const u64 raw = b.raw[s + p];
			const u32 lowerWord = static_cast<u32>(raw), upperWord = static_cast<u32>(raw >> 32);
			VU->cycle = t.c + p + 1;
			if (VU->VIBackupCycles > 0)
				VU->VIBackupCycles -= 1;
			if (r.flagRead) [[unlikely]]
				Publish(b, t, p);
			const int vfreg = sl.vfreg;
			VECTOR _VF, _VFc;
			if (vfreg)
				_VF = VU->VF[vfreg];
			VU->code = upperWord;
#if defined(NW_NOJIT_VU0_UPPER_KINDS) && NW_NOJIT_VU0_UPPER_KINDS
			if (!(r.upKind && environment && UpperByKind(r.upKind, r.up)) && !sl.upperNop)
				sl.upperLeaf();
#else
			if (!(r.up.op && s_upperEnvironment && RunUpper(r.up)) && !sl.upperNop)
				sl.upperLeaf();
#endif
			if (vfreg)
			{
				_VFc = VU->VF[vfreg];
				VU->VF[vfreg] = _VF;
			}
			VU->code = lowerWord;
			switch (r.lowKind)
			{
				case LowLQ: _vuLQ(VU); break;
				case LowLQI: _vuLQI(VU); break;
				case LowSQ: _vuSQ(VU); break;
				case LowSQI: _vuSQI(VU); break;
				case LowMOVE: _vuMOVE(VU); break;
				case LowMR32: _vuMR32(VU); break;
				case LowIADD: _vuIADD(VU); break;
				case LowISUB: _vuISUB(VU); break;
				case LowIAND: _vuIAND(VU); break;
				case LowIOR: _vuIOR(VU); break;
				case LowIADDIU: _vuIADDIU(VU); break;
				case LowISUBIU: _vuISUBIU(VU); break;
				case LowFCGET: _vuFCGET(VU); break;
				default:
					if (!sl.lowerNop)
						sl.lowerLeaf();
					break;
			}
			if (vfreg)
				VU->VF[vfreg] = _VFc;
			if (sl.fmac)
			{
				t.mac[s + p] = VU->macflag;
				t.status[s + p] = VU->statusflag;
				t.clip[s + p] = VU->clipflag;
			}
		}
		Publish(b, t, m - 1);
		u32 retiredPre = 0;
		while (retiredPre < t.queued && t.pos[retiredPre] <= m - 1) retiredPre++;
		const u32 nf = b.rec[s + m - 1].fmacBefore + (b.rec[s + m - 1].s.fmac ? 1u : 0u) - b.rec[s].fmacBefore;
		const u32 firstLive = m > 4 ? s + m - 4 : s;
		const u32 live = b.rec[s + m - 1].fmacBefore + (b.rec[s + m - 1].s.fmac ? 1u : 0u) - b.rec[firstLive].fmacBefore;
		for (s32 j = b.rec[s + m - 1].lastFmac, written = 0; j >= static_cast<s32>(s) && written < 4; j = j > 0 ? b.rec[j - 1].lastFmac : -1, written++)
		{
			const Rec& r = b.rec[j];
			fmacPipe& e = VU->fmac[(t.wp + r.fmacBefore - b.rec[s].fmacBefore) & 3];
			std::memcpy(&e, &r.entry, sizeof(e));
			e.sCycle = t.c + (j - s) + 1;
			e.macflag = t.mac[j];
			e.statusflag = t.status[j];
			e.clipflag = t.clip[j];
		}
		{
			const Rec& last = b.rec[s + m - 1];
			const u32 ni = last.ialuBefore + last.ialuEntry - b.rec[s].ialuBefore;
			if (ni)
			{
				const u32 ilive = last.ialuBefore + last.ialuEntry - b.rec[firstLive].ialuBefore;
				for (s32 j = last.lastIalu, written = 0; j >= static_cast<s32>(s) && written < 4; j = j > 0 ? b.rec[j - 1].lastIalu : -1, written++)
				{
					const Rec& r = b.rec[j];
					ialuPipe& e = VU->ialu[(iwp + r.ialuBefore - b.rec[s].ialuBefore) & 3];
					e.sCycle = t.c + (j - s) + 1;
					e.Cycle = r.s.lregs.cycles;
					e.reg = r.s.lregs.VIwrite;
				}
				VU->ialuwritepos = (iwp + ni) & 3;
				VU->ialureadpos = (irp + iretired + (ni - ilive)) & 3;
				VU->ialucount = (iqueued - iretired) + ilive;
			}
			else if (iretired)
			{
				VU->ialureadpos = (irp + iretired) & 3;
				VU->ialucount = iqueued - iretired;
			}
		}
		VU->fmacwritepos = (t.wp + nf) & 3;
		VU->fmacreadpos = (t.rp + retiredPre + (nf - live)) & 3;
		VU->fmaccount = (t.queued - retiredPre) + live;
		VU->VI[REG_TPC].UL += 8 * m;
	}
#endif

	static __fi bool QueueOrdinary(const VURegs* VU)
	{
		u32 i = 0;
		for (int p = VU->fmacreadpos; i < VU->fmaccount; p = (p + 1) & 3, i++)
			if (VU->fmac[p].sCycle > VU->cycle || VU->fmac[p].Cycle > 4) return false;
		return true;
	}

	template <bool Upper>
	static __fi void Stall(VURegs* VU, const _VURegsNum& r, u8 haz, u64 reads)
	{
		if (haz == HazNone) return;
		if (haz == HazMask && !(reads & NWVU0Cached::FmacRegs(VU))) return;
		if (Upper) _vuTestUpperStalls(VU, &r);
		else _vuTestFMACStalls(VU, &r);
	}

	static __fi void Pair(const Rec& rec, u64 raw)
	{
		NW_VU0_STAT(0);
		VURegs* VU = &VU0;
		const Slot& s = rec.s;
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
		++g_nwVU0CachedPairs;
#endif
		const u32 lowerWord = static_cast<u32>(raw), upperWord = static_cast<u32>(raw >> 32);
		VU->cycle++;
		VU->VI[REG_TPC].UL += 8;
		u64 cyclesBeforeOp = VU0.cycle - 1;
		Stall<true>(VU, s.uregs, rec.hazU, s.upperReads);

		VECTOR _VF;
		VECTOR _VFc;
		REG_VI _VI;
		REG_VI _VIc;

		if (rec.full) [[unlikely]]
			_vuTestLowerStalls(VU, &s.lregs);
		else
		{
			if (rec.lfmac)
				Stall<false>(VU, s.lregs, rec.hazL, s.lowerReads);
			if (VU->ialucount)
				_vuTestALUStalls(VU, &s.lregs);
		}
		_vuTestPipes(VU);
		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);
		const int vfreg = s.vfreg, vireg = s.vireg;
		if (vfreg)
			_VF = VU->VF[vfreg];
		if (vireg)
			_VI = VU0.VI[vireg];

		VU->code = upperWord;
#if defined(NW_NOJIT_VU0_UPPER_RECORDS) && NW_NOJIT_VU0_UPPER_RECORDS
		if (!(rec.up.op && s_upperEnvironment && RunUpper(rec.up)) && !s.upperNop)
			s.upperLeaf();
#else
		if (!s.upperNop)
			s.upperLeaf();
#endif

		if (s.discard == 0)
		{
			if (vfreg)
			{
				_VFc = VU->VF[vfreg];
				VU->VF[vfreg] = _VF;
			}
			if (vireg)
			{
				_VIc = VU->VI[vireg];
				VU->VI[vireg] = _VI;
			}
			VU->code = lowerWord;
			if (!s.lowerNop)
				s.lowerLeaf();
			if (vfreg)
				VU->VF[vfreg] = _VFc;
			if (vireg)
				VU->VI[vireg] = _VIc;
		}

		if (s.fmac)
		{
			fmacPipe& e = VU->fmac[VU->fmacwritepos];
			std::memcpy(&e, &rec.entry, sizeof(e));
			e.sCycle = VU->cycle;
			e.macflag = VU->macflag;
			e.statusflag = VU->statusflag;
			e.clipflag = VU->clipflag;
			VU->fmaccount++;
		}
		if (rec.ialu)
			_vuAddIALUStalls(VU, &s.lregs);
		else if (rec.full) [[unlikely]]
			_vuAddLowerStalls(VU, &s.lregs);

		if (rec.tail && VU->branch > 0)
		{
			if (VU->branch-- == 1)
			{
				VU->VI[REG_TPC].UL = VU->branchpc;
				if (VU->takedelaybranch)
				{
					DevCon.Warning("VU0 - Branch/Jump in Delay Slot");
					VU->branch = 1;
					VU->branchpc = VU->delaybranchpc;
					VU->takedelaybranch = false;
				}
			}
		}
		if (s.fmac)
			VU->fmacwritepos = (VU->fmacwritepos + 1) & 3;
	}

	static __fi bool Run(u64 startcycles, u32 cycles)
	{
		if (VU0.branch || VU0.ebit) { NW_VU0_STAT(6); return false; }
		VU0.VI[REG_TPC].UL &= VU0_PROGMASK;
		const u32 pc = VU0.VI[REG_TPC].UL;
		if (pc & 7) return false;
		if (!s_blocks) [[unlikely]]
			s_blocks = new Block[VU0_PROGSIZE / 8]();
		Block& b = s_blocks[pc >> 3];
		const u8* micro = VU0.Micro + pc;
		bool same = b.built;
		if (same && b.checkedRun != s_run)
		{
			const u32 words = b.n ? b.n : 1;
			u64 diff = 0;
			for (u32 k = 0; k < words; k++)
			{
				u64 w;
				std::memcpy(&w, micro + k * 8, 8);
				diff |= w ^ b.raw[k];
			}
			same = diff == 0;
		}
		if (!same) [[unlikely]]
			Form(b, pc);
		b.checkedRun = s_run;
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
		if (b.n < 2)
		{
			NW_VU0_STAT(7);
			if (b.n == 1) NW_VU0_STAT(13);
			else if (b.rec[0].s.state == NWVU0Cached::Legacy) NW_VU0_STAT(10);
			else if (b.rec[0].s.state == NWVU0Cached::IBit) NW_VU0_STAT(11);
			else NW_VU0_STAT(12);
		}
		else if (!QueueOrdinary(&VU0)) NW_VU0_STAT(8);
		else if (b.divides && (VU0.fdiv.enable || VU0.efu.enable)) NW_VU0_STAT(9);
#endif
		if (b.n < 2 || !QueueOrdinary(&VU0) || (b.divides && (VU0.fdiv.enable || VU0.efu.enable))) return false;
		NW_VU0_STAT(1);
#if defined(NW_NOJIT_VU0_RECORDS) && NW_NOJIT_VU0_RECORDS
		u32 k = 0;
		while (k < b.n)
		{
			const u64 used = VU0.cycle - startcycles;
			if (k && !(used < cycles))
				break;
			const u32 len = b.rec[k].run;
			if (len >= 2)
			{
				const u64 room = cycles > used ? cycles - used : 1;
				const u32 m = static_cast<u32>(std::min<u64>(len, room));
				if (m >= 2 && CanTime(b, k, m))
				{
					NW_VU0_STAT(14);
					RunTimed(b, k, m);
					k += m;
					continue;
				}
			}
			Pair(b.rec[k], b.raw[k]);
			k++;
		}
#else
		Pair(b.rec[0], b.raw[0]);
		u32 k = 1;
		for (; k < b.n; k++)
		{
			if (!((VU0.cycle - startcycles) < cycles))
				break;
			Pair(b.rec[k], b.raw[k]);
		}
#endif
		vu0branch = b.rec[k - 1].s.lregs.pipe == VUPIPE_BRANCH;
		return true;
	}
}
#endif

void NWVU0CachedRun(u64 startcycles, u32 cycles)
{
#if defined(NW_NOJIT_VU0_BLOCKS) && NW_NOJIT_VU0_BLOCKS
	++NWVU0Blocks::s_run;
#endif
#if defined(NW_NOJIT_VU0_UPPER_RECORDS) && NW_NOJIT_VU0_UPPER_RECORDS
	{
		u64 fpcr;
		asm volatile("mrs %0, fpcr" : "=r"(fpcr));
		NWVU0Blocks::s_upperEnvironment = (fpcr & 0x9f00u) == 0;
	}
#endif
	while ((VU0.cycle - startcycles) < cycles)
	{
		if (!(VU0.VI[REG_VPU_STAT].UL & 0x1))
		{
			// Branches advance the PC to the new location if there was a branch in the E-Bit delay slot
			if (VU0.branch)
			{
				VU0.VI[REG_TPC].UL = VU0.branchpc;
				VU0.branch = 0;
			}
			break;
		}
		if (VU0.flags & VUFLAG_MFLAGSET)
			break;

#if defined(NW_NOJIT_VU0_BLOCKS) && NW_NOJIT_VU0_BLOCKS
		if (NWVU0Blocks::Run(startcycles, cycles))
			continue;
#endif
		NWVU0Cached::Step();
	}
}
