// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"

#include "EECycleRate.h"
#include "VUmicro.h"
#include "microVU_Divtrace.h"
#include "vu_capture.h"
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
#include "no-jit-improvements.h"
#endif

#include <atomic>
#include <cfenv>
#include <cstring>
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
#include <cstdio>
#endif

extern void _vuFlushAll(VURegs* VU);

static void _vu0ExecUpper(VURegs* VU, u32* ptr)
{
	VU->code = ptr[1];
	IdebugUPPER(VU0);
#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
	if ((VU->code & 0x7ffu) == 0x2ffu)
		return;
#endif
	VU0_UPPER_OPCODE[VU->code & 0x3f]();
}

static void _vu0ExecLower(VURegs* VU, u32* ptr)
{
	VU->code = ptr[0];
	IdebugLOWER(VU0);
	VU0_LOWER_OPCODE[VU->code >> 25]();
}

int vu0branch = 0;
#if defined(NW_NOJIT_VU0_CACHED) && NW_NOJIT_VU0_CACHED
void NWVU0CachedRun(u64 startcycles, u32 cycles);
#endif
#if defined(NW_NOJIT_VU0_DECODE_CACHE) && NW_NOJIT_VU0_DECODE_CACHE
namespace
{
	struct NWVu0Decoded
	{
		u32 upper, lower;
		bool upperValid, lowerValid;
		_VURegsNum uregs, lregs;
#if defined(NW_NOJIT_VU0_LEAN_PAIR) && NW_NOJIT_VU0_LEAN_PAIR
		bool planValid;
		u8 discard, vfreg, vireg, fmac;
#endif
	};
	static NWVu0Decoded s_nw_vu0_decoded[VU0_PROGSIZE / 8];
}
#endif
static void _vu0Exec(VURegs* VU)
{
	_VURegsNum lregs;
	_VURegsNum uregs;
	u32* ptr;
	bool stopbit = false;

	ptr = (u32*)&VU->Micro[VU->VI[REG_TPC].UL];
#if defined(NW_NOJIT_VU0_DECODE_CACHE) && NW_NOJIT_VU0_DECODE_CACHE
	NWVu0Decoded& nw_dc = s_nw_vu0_decoded[(VU->VI[REG_TPC].UL >> 3) & (VU0_PROGSIZE / 8 - 1)];
#endif
	VU->VI[REG_TPC].UL += 8;

	if (ptr[1] & 0x40000000) // E flag
	{
		VU->ebit = 2;
	}
	if (ptr[1] & 0x20000000 && VU == &VU0) // M flag
	{
		VU->flags |= VUFLAG_MFLAGSET;
		//		Console.WriteLn("fixme: M flag set");
	}
	if (ptr[1] & 0x10000000) // D flag
	{
		if (VU0.VI[REG_FBRST].UL & 0x4)
		{
			VU0.VI[REG_VPU_STAT].UL |= 0x2;
			hwIntcIrq(INTC_VU0);
			stopbit = true;
		}
	}
	if (ptr[1] & 0x08000000) // T flag
	{
		if (VU0.VI[REG_FBRST].UL & 0x8)
		{
			VU0.VI[REG_VPU_STAT].UL |= 0x4;
			hwIntcIrq(INTC_VU0);
			stopbit = true;
		}
	}

	VU->code = ptr[1];
#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
	if ((VU->code & 0x7ffu) == 0x2ffu)
	{
		uregs = {};
		uregs.pipe = VUPIPE_NONE;
	}
	else
#endif
#if defined(NW_NOJIT_VU0_DECODE_CACHE) && NW_NOJIT_VU0_DECODE_CACHE
	if (nw_dc.upperValid && nw_dc.upper == ptr[1])
		uregs = nw_dc.uregs;
	else
	{
		VU0regs_UPPER_OPCODE[VU->code & 0x3f](&uregs);
		nw_dc.upper = ptr[1];
		nw_dc.uregs = uregs;
		nw_dc.upperValid = true;
		nw_dc.lowerValid = false;
#if defined(NW_NOJIT_VU0_LEAN_PAIR) && NW_NOJIT_VU0_LEAN_PAIR
		nw_dc.planValid = false;
#endif
	}
#else
	VU0regs_UPPER_OPCODE[VU->code & 0x3f](&uregs);
#endif

	u64 cyclesBeforeOp = VU0.cycle - 1;

	_vuTestUpperStalls(VU, &uregs);

	/* check upper flags */
	if (ptr[1] & 0x80000000) // I flag
	{
		_vuTestPipes(VU);

		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);

		_vu0ExecUpper(VU, ptr);

		VU->VI[REG_I].UL = ptr[0];
		memset(&lregs, 0, sizeof(lregs));
	}
	else
	{
		VECTOR _VF;
		VECTOR _VFc;
		REG_VI _VI;
		REG_VI _VIc;
		int vfreg = 0;
		int vireg = 0;
		int discard = 0;

		VU->code = ptr[0];
		lregs.cycles = 0;
#if defined(NW_NOJIT_VU0_DECODE_CACHE) && NW_NOJIT_VU0_DECODE_CACHE
		if (nw_dc.lowerValid && nw_dc.lower == ptr[0])
			lregs = nw_dc.lregs;
		else
		{
			VU0regs_LOWER_OPCODE[VU->code >> 25](&lregs);
			nw_dc.lower = ptr[0];
			nw_dc.lregs = lregs;
			nw_dc.lowerValid = true;
#if defined(NW_NOJIT_VU0_LEAN_PAIR) && NW_NOJIT_VU0_LEAN_PAIR
			nw_dc.planValid = false;
#endif
		}
#else
		VU0regs_LOWER_OPCODE[VU->code >> 25](&lregs);
#endif
		_vuTestLowerStalls(VU, &lregs);

		_vuTestPipes(VU);
		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);
		vu0branch = lregs.pipe == VUPIPE_BRANCH;

#if defined(NW_NOJIT_VU0_LEAN_PAIR) && NW_NOJIT_VU0_LEAN_PAIR
		if (!nw_dc.planValid)
		{
			u8 d = 0, f = 0, v = 0;
			if (uregs.VFwrite)
			{
				if (lregs.VFwrite == uregs.VFwrite) d = 1;
				if (lregs.VFread0 == uregs.VFwrite || lregs.VFread1 == uregs.VFwrite) f = static_cast<u8>(uregs.VFwrite);
			}
			if (uregs.VIread & (1 << REG_CLIP_FLAG))
			{
				if (lregs.VIwrite & (1 << REG_CLIP_FLAG)) d = 1;
				if (lregs.VIread & (1 << REG_CLIP_FLAG)) v = REG_CLIP_FLAG;
			}
			nw_dc.discard = d; nw_dc.vfreg = f; nw_dc.vireg = v;
			nw_dc.fmac = (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC) ? 1 : 0;
			nw_dc.planValid = true;
		}
		discard = nw_dc.discard;
		vfreg = nw_dc.vfreg;
		vireg = nw_dc.vireg;
		if (vfreg)
			_VF = VU->VF[vfreg];
		if (vireg)
			_VI = VU0.VI[vireg];
#else
		if (uregs.VFwrite)
		{
			if (lregs.VFwrite == uregs.VFwrite)
			{
				//				Console.Warning("*PCSX2*: Warning, VF write to the same reg in both lower/upper cycle");
				discard = 1;
			}
			if (lregs.VFread0 == uregs.VFwrite ||
				lregs.VFread1 == uregs.VFwrite)
			{
				//				Console.WriteLn("saving reg %d at pc=%x", i, VU->VI[REG_TPC].UL);
				_VF = VU->VF[uregs.VFwrite];
				vfreg = uregs.VFwrite;
			}
		}
		if (uregs.VIread & (1 << REG_CLIP_FLAG))
		{
			if (lregs.VIwrite & (1 << REG_CLIP_FLAG))
			{
				//Console.Warning("*PCSX2*: Warning, VI write to the same reg in both lower/upper cycle");
				discard = 1;
			}
			if (lregs.VIread & (1 << REG_CLIP_FLAG))
			{
				_VI = VU0.VI[REG_CLIP_FLAG];
				vireg = REG_CLIP_FLAG;
			}
		}
#endif

		_vu0ExecUpper(VU, ptr);

		if (discard == 0)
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

			_vu0ExecLower(VU, ptr);

			if (vfreg)
			{
				VU->VF[vfreg] = _VFc;
			}
			if (vireg)
			{
				VU->VI[vireg] = _VIc;
			}
		}
	}

	if (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC)
		_vuClearFMAC(VU);

	_vuAddUpperStalls(VU, &uregs);
	_vuAddLowerStalls(VU, &lregs);

	// A D- or T-bit stop cannot land between a branch and its delay slot, so
	// on a branch the countdown gets the extra pair the E bit gets. One
	// already running keeps its own schedule.
	if (stopbit)
		VU->ebit = (VU->ebit == 0 && lregs.pipe == VUPIPE_BRANCH) ? 2 : 1;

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
			VU0.VI[REG_VPU_STAT].UL &= ~0x1; /* E flag */
			vif0Regs.stat.VEW = false;
		}
	}

	// Progress the write position of the FMAC pipeline by one place
	if (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC)
		VU->fmacwritepos = (VU->fmacwritepos + 1) & 3;
}

void vu0Exec(VURegs* VU)
{
	VU0.VI[REG_TPC].UL &= VU0_PROGMASK;
	VU->cycle++;
	_vu0Exec(VU);

	if (VU->VI[0].UL != 0)
		DbgCon.Error("VI[0] != 0!!!!\n");
	if (VU->VF[0].f.x != 0.0f)
		DbgCon.Error("VF[0].x != 0.0!!!!\n");
	if (VU->VF[0].f.y != 0.0f)
		DbgCon.Error("VF[0].y != 0.0!!!!\n");
	if (VU->VF[0].f.z != 0.0f)
		DbgCon.Error("VF[0].z != 0.0!!!!\n");
	if (VU->VF[0].f.w != 1.0f)
		DbgCon.Error("VF[0].w != 1.0!!!!\n");
}

// --------------------------------------------------------------------------------------
//  VU0microInterpreter
// --------------------------------------------------------------------------------------

InterpVU0 CpuIntVU0;

InterpVU0::InterpVU0()
{
	m_Idx = 0;
	IsInterpreter = true;
}

void InterpVU0::Reset()
{
	DevCon.Warning("VU0 Int Reset");
	VU0.fmacwritepos = 0;
	VU0.fmacreadpos = 0;
	VU0.fmaccount = 0;
	VU0.ialuwritepos = 0;
	VU0.ialureadpos = 0;
	VU0.ialucount = 0;
}
void InterpVU0::SetStartPC(u32 startPC)
{
	VU0.start_pc = startPC;
}

void InterpVU0::Step()
{
	vu0Exec(&VU0);
}

#if defined(NW_NOJIT_VU0_PC_STATS) && NW_NOJIT_VU0_PC_STATS
namespace
{
	struct NWVu0PcStat { u32 pc; u64 calls, cycles; };
	static NWVu0PcStat s_nw_vu0_pc[512];
	static u64 s_nw_vu0_calls, s_nw_vu0_cycles, s_nw_vu0_idle_calls;
}
void NWVU0PcStatsReport(unsigned long long to)
{
	const NWVu0PcStat* top[16] = {};
	for (const NWVu0PcStat& e : s_nw_vu0_pc)
	{
		if (!e.calls || (top[15] && e.cycles <= top[15]->cycles))
			continue;
		int i = 15;
		for (; i > 0 && (!top[i - 1] || top[i - 1]->cycles < e.cycles); --i)
			top[i] = top[i - 1];
		top[i] = &e;
	}
	Console.WriteLn("@@NW_VU0_PC_STATS@@ to=%llu calls=%llu idle_calls=%llu cycles=%llu", to,
		static_cast<unsigned long long>(s_nw_vu0_calls), static_cast<unsigned long long>(s_nw_vu0_idle_calls),
		static_cast<unsigned long long>(s_nw_vu0_cycles));
	for (int i = 0; i < 16 && top[i]; ++i)
		Console.WriteLn("@@NW_VU0_PC_TOP@@ pc=%04x calls=%llu cycles=%llu", top[i]->pc,
			static_cast<unsigned long long>(top[i]->calls), static_cast<unsigned long long>(top[i]->cycles));
	std::memset(s_nw_vu0_pc, 0, sizeof(s_nw_vu0_pc));
	s_nw_vu0_calls = s_nw_vu0_cycles = s_nw_vu0_idle_calls = 0;
}
#endif

#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
u64 g_nwVU0CachedPairs = 0, g_nwVU0CachedLegacyPairs = 0, g_nwVU0SideEffects = 0;
namespace NWVU0Diff {
static VURegs s_before, s_cached, s_legacy;
alignas(16) static u8 s_memBefore[VU0_MEMSIZE], s_memCached[VU0_MEMSIZE];
static int s_branchBefore = 0, s_branchCached = 0;
static u64 s_sideBefore = 0, s_pairsBefore = 0, s_legacyBefore = 0;
static u64 s_calls = 0, s_checked = 0, s_pairs = 0, s_mismatchRuns = 0, s_codeOnly = 0, s_skipped = 0, s_reported = 0;
static void Begin()
{
	++s_calls;
	std::memcpy(&s_before, &VU0, sizeof(VURegs));
	std::memcpy(s_memBefore, VU0.Mem, sizeof(s_memBefore));
	s_branchBefore = vu0branch;
	s_sideBefore = g_nwVU0SideEffects;
	s_pairsBefore = g_nwVU0CachedPairs;
	s_legacyBefore = g_nwVU0CachedLegacyPairs;
}
struct Report { char text[1024]; int n = 0; int fields = 0; bool codeOnly = true;
	void add(const char* name, unsigned idx, unsigned long long a, unsigned long long b, bool isCode = false) {
		++fields; if (!isCode) codeOnly = false;
		if (n < 900) n += std::snprintf(text + n, sizeof(text) - n, " %s[%u]:c=%llx,l=%llx", name, idx, a, b);
	} };
#define NWDIFF_F(field) if (std::memcmp(&c.field, &l.field, sizeof(c.field))) { unsigned long long a = 0, b = 0; std::memcpy(&a, &c.field, std::min<size_t>(8, sizeof(c.field))); std::memcpy(&b, &l.field, std::min<size_t>(8, sizeof(c.field))); r.add(#field, 0, a, b); }
static void Compare(const VURegs& c, const VURegs& l, const u8* cm, const u8* lm, Report& r)
{
	for (unsigned i = 0; i < 32; ++i) for (unsigned k = 0; k < 4; ++k) if (c.VF[i].UL[k] != l.VF[i].UL[k]) r.add("VF", i * 4 + k, c.VF[i].UL[k], l.VF[i].UL[k]);
	for (unsigned i = 0; i < 32; ++i) if (c.VI[i].UL != l.VI[i].UL) r.add("VI", i, c.VI[i].UL, l.VI[i].UL);
	for (unsigned k = 0; k < 4; ++k) if (c.ACC.UL[k] != l.ACC.UL[k]) r.add("ACC", k, c.ACC.UL[k], l.ACC.UL[k]);
	NWDIFF_F(q) NWDIFF_F(p) NWDIFF_F(cycle) NWDIFF_F(flags) NWDIFF_F(branch) NWDIFF_F(branchpc) NWDIFF_F(delaybranchpc)
	NWDIFF_F(takedelaybranch) NWDIFF_F(ebit) NWDIFF_F(pending_q) NWDIFF_F(pending_p)
	NWDIFF_F(micro_macflags) NWDIFF_F(micro_clipflags) NWDIFF_F(micro_statusflags)
	NWDIFF_F(macflag) NWDIFF_F(statusflag) NWDIFF_F(clipflag)
	NWDIFF_F(xgkickaddr) NWDIFF_F(xgkickdiff) NWDIFF_F(xgkicksizeremaining) NWDIFF_F(xgkicklastcycle) NWDIFF_F(xgkickcyclecount) NWDIFF_F(xgkickenable) NWDIFF_F(xgkickendpacket)
	NWDIFF_F(VIBackupCycles) NWDIFF_F(VIOldValue) NWDIFF_F(VIRegNumber)
	for (unsigned i = 0; i < 4; ++i) {
		const auto &a = c.fmac[i], &b = l.fmac[i];
		if (a.regupper != b.regupper) r.add("fmac.regupper", i, a.regupper, b.regupper);
		if (a.reglower != b.reglower) r.add("fmac.reglower", i, a.reglower, b.reglower);
		if (a.flagreg != b.flagreg) r.add("fmac.flagreg", i, (unsigned)a.flagreg, (unsigned)b.flagreg);
		if (a.regupper && a.xyzwupper != b.xyzwupper) r.add("fmac.xyzwupper", i, a.xyzwupper, b.xyzwupper);
		if (a.reglower && a.xyzwlower != b.xyzwlower) r.add("fmac.xyzwlower", i, a.xyzwlower, b.xyzwlower);
		if (a.sCycle != b.sCycle) r.add("fmac.sCycle", i, a.sCycle, b.sCycle);
		if (a.Cycle != b.Cycle) r.add("fmac.Cycle", i, a.Cycle, b.Cycle);
		if (a.macflag != b.macflag) r.add("fmac.macflag", i, a.macflag, b.macflag);
		if (a.statusflag != b.statusflag) r.add("fmac.statusflag", i, a.statusflag, b.statusflag);
		if (a.clipflag != b.clipflag) r.add("fmac.clipflag", i, a.clipflag, b.clipflag);
	}
	NWDIFF_F(fmacreadpos) NWDIFF_F(fmacwritepos) NWDIFF_F(fmaccount)
	if (c.fdiv.enable != l.fdiv.enable) r.add("fdiv.enable", 0, c.fdiv.enable, l.fdiv.enable);
	if (c.fdiv.enable || l.fdiv.enable) {
		if (c.fdiv.reg.UL != l.fdiv.reg.UL) r.add("fdiv.reg", 0, c.fdiv.reg.UL, l.fdiv.reg.UL);
		if (c.fdiv.sCycle != l.fdiv.sCycle) r.add("fdiv.sCycle", 0, c.fdiv.sCycle, l.fdiv.sCycle);
		if (c.fdiv.Cycle != l.fdiv.Cycle) r.add("fdiv.Cycle", 0, c.fdiv.Cycle, l.fdiv.Cycle);
		if (c.fdiv.statusflag != l.fdiv.statusflag) r.add("fdiv.statusflag", 0, c.fdiv.statusflag, l.fdiv.statusflag);
	}
	if (c.efu.enable != l.efu.enable) r.add("efu.enable", 0, c.efu.enable, l.efu.enable);
	if (c.efu.enable || l.efu.enable) {
		if (c.efu.reg.UL != l.efu.reg.UL) r.add("efu.reg", 0, c.efu.reg.UL, l.efu.reg.UL);
		if (c.efu.sCycle != l.efu.sCycle) r.add("efu.sCycle", 0, c.efu.sCycle, l.efu.sCycle);
		if (c.efu.Cycle != l.efu.Cycle) r.add("efu.Cycle", 0, c.efu.Cycle, l.efu.Cycle);
	}
	for (unsigned i = 0; i < 4; ++i) {
		if (c.ialu[i].reg != l.ialu[i].reg) r.add("ialu.reg", i, (unsigned)c.ialu[i].reg, (unsigned)l.ialu[i].reg);
		if (c.ialu[i].sCycle != l.ialu[i].sCycle) r.add("ialu.sCycle", i, c.ialu[i].sCycle, l.ialu[i].sCycle);
		if (c.ialu[i].Cycle != l.ialu[i].Cycle) r.add("ialu.Cycle", i, c.ialu[i].Cycle, l.ialu[i].Cycle);
	}
	NWDIFF_F(ialureadpos) NWDIFF_F(ialuwritepos) NWDIFF_F(ialucount)
	for (unsigned i = 0; i < 3; ++i)
		if (c.VIWrites[i].old != l.VIWrites[i].old || c.VIWrites[i].reg != l.VIWrites[i].reg || c.VIWrites[i].cyc != l.VIWrites[i].cyc)
			r.add("VIWrites", i, (u64(c.VIWrites[i].old) << 16) | (u64(c.VIWrites[i].reg) << 8) | c.VIWrites[i].cyc,
				(u64(l.VIWrites[i].old) << 16) | (u64(l.VIWrites[i].reg) << 8) | l.VIWrites[i].cyc);
	if (c.code != l.code) r.add("code", 0, c.code, l.code, true);
	for (unsigned off = 0; off < VU0_MEMSIZE; off += 4) {
		u32 a, b; std::memcpy(&a, cm + off, 4); std::memcpy(&b, lm + off, 4);
		if (a != b) r.add("Mem", off, a, b);
	}
}
#undef NWDIFF_F
static void End(u64 startcycles, u32 cycles)
{
	const u64 pairs = (g_nwVU0CachedPairs - s_pairsBefore) + (g_nwVU0CachedLegacyPairs - s_legacyBefore);
	if (pairs == 0)
		return;
	if (g_nwVU0SideEffects != s_sideBefore) { ++s_skipped; return; }
	std::memcpy(&s_cached, &VU0, sizeof(VURegs));
	std::memcpy(s_memCached, VU0.Mem, sizeof(s_memCached));
	s_branchCached = vu0branch;
	std::memcpy(&VU0, &s_before, sizeof(VURegs));
	std::memcpy(VU0.Mem, s_memBefore, sizeof(s_memBefore));
	vu0branch = s_branchBefore;
	while ((VU0.cycle - startcycles) < cycles)
	{
		if (!(VU0.VI[REG_VPU_STAT].UL & 0x1))
		{
			if (VU0.branch)
			{
				VU0.VI[REG_TPC].UL = VU0.branchpc;
				VU0.branch = 0;
			}
			break;
		}
		if (VU0.flags & VUFLAG_MFLAGSET)
			break;
		vu0Exec(&VU0);
	}
	const bool sideInReplay = g_nwVU0SideEffects != s_sideBefore;
	std::memcpy(&s_legacy, &VU0, sizeof(VURegs));
	const int branchLegacy = vu0branch;
	Report r;
	Compare(s_cached, s_legacy, s_memCached, VU0.Mem, r);
	if (s_branchCached != branchLegacy) r.add("vu0branch", 0, s_branchCached, branchLegacy);
	std::memcpy(&VU0, &s_cached, sizeof(VURegs));
	std::memcpy(VU0.Mem, s_memCached, sizeof(s_memCached));
	vu0branch = s_branchCached;
	++s_checked; s_pairs += pairs;
	if (r.fields) {
		if (r.codeOnly) ++s_codeOnly; else ++s_mismatchRuns;
		if (s_reported < 60 && !r.codeOnly) {
			++s_reported;
			char raw[640]; int rn = 0;
			const u32 pc = s_before.VI[REG_TPC].UL;
			for (u64 i = 0; i < pairs && i < 32 && rn < 600; ++i) {
				u32 w[2]; std::memcpy(w, VU0.Micro + ((pc + i * 8) & 0xff8), 8);
				rn += std::snprintf(raw + rn, sizeof(raw) - rn, "%08x:%08x ", w[1], w[0]);
			}
			Console.WriteLn("@@NW_VU0_DIFF@@ pc=0x%x pairs=%llu side_in_replay=%d fields=%d%s raw=%s",
				pc, (unsigned long long)pairs, sideInReplay ? 1 : 0, r.fields, r.text, raw);
		}
	}
	if ((s_checked & 4095) == 0 || (r.fields && !r.codeOnly && s_mismatchRuns <= 3))
		Console.WriteLn("@@NW_VU0_DIFF_STATS@@ calls=%llu checked=%llu pairs=%llu cached_pairs=%llu legacy_pairs=%llu skipped_side=%llu mismatch_runs=%llu code_only=%llu",
			(unsigned long long)s_calls, (unsigned long long)s_checked, (unsigned long long)s_pairs,
			(unsigned long long)g_nwVU0CachedPairs, (unsigned long long)g_nwVU0CachedLegacyPairs,
			(unsigned long long)s_skipped, (unsigned long long)s_mismatchRuns, (unsigned long long)s_codeOnly);
}
}
#endif

void InterpVU0::Execute(u32 cycles)
{
	const FPControlRegisterBackup fpcr_backup(EmuConfig.Cpu.VU0FPCR);
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
	static thread_local u32 profile_calls = 0;
	const bool profile_sample = (++profile_calls & 255u) == 0;
	const u64 profile_start = profile_sample ? NoJITImprovements::ProfileMonotonicNanoseconds() : 0;
#endif

	VU0.VI[REG_TPC].UL <<= 3;
	VU0.flags &= ~VUFLAG_MFLAGSET;

#ifdef PCSX2_RECOMPILER_TESTS
	// Live-game capture probe — mirror of the mVU JIT-side probe in mVUexecute
	// (microVU-arm64.cpp) and the VU1 interp probe. Micro-mode VU0 programs
	// only; COP2 macro-mode single ops don't route through here (same as JIT
	// side). No-op unless PCSX2_VU_CAPTURE_DIR / PCSX2_VU_RANK_OUT is set.
	vu_capture::MaybeCapture(0, VU0.VI[REG_TPC].UL & 0xff8, cycles,
		(const u8*)VU0.Micro, VU0_PROGSIZE,
		(const u8*)VU0.Mem, VU0_MEMSIZE, VU0);
#endif

	u64 startcycles = VU0.cycle;
#if defined(NW_NOJIT_VU0_PC_STATS) && NW_NOJIT_VU0_PC_STATS
	const u32 nw_start_pc = VU0.VI[REG_TPC].UL & 0x3ff8;
	struct NWVu0Note { u32 pc; u64 start; ~NWVu0Note() {
		const u64 used = VU0.cycle - start; ++s_nw_vu0_calls; s_nw_vu0_cycles += used;
		if (!used) { ++s_nw_vu0_idle_calls; return; }
		NWVu0PcStat& e = s_nw_vu0_pc[(pc >> 3) & 511]; e.pc = pc; ++e.calls; e.cycles += used; } } nw_note{nw_start_pc, startcycles};
#endif
#if defined(NW_NOJIT_VU0_CACHED) && NW_NOJIT_VU0_CACHED && !defined(PCSX2_RECOMPILER_TESTS)
	if (!TraceActive(EE.COP2))
	{
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
		NWVU0Diff::Begin();
#endif
		NWVU0CachedRun(startcycles, cycles);
#if defined(NW_NOJIT_VU0_DIFF_CHECK) && NW_NOJIT_VU0_DIFF_CHECK
		NWVU0Diff::End(startcycles, cycles);
#endif
	}
	else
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

#ifdef PCSX2_RECOMPILER_TESTS
		// REG_TPC was shifted to byte-PC at function entry; already a byte addr.
		const u32 dt_pre_xPC = VU0.VI[REG_TPC].UL;
#endif
		vu0Exec(&VU0);

#ifdef PCSX2_RECOMPILER_TESTS
		// vudivtrace: snapshot VU0 architectural state after each interp op.
		// Test-hook-only; release builds drop the per-op probe entirely.
		if (mvu_divtrace::g_enabled.load(std::memory_order_relaxed)
			&& mvu_divtrace::g_vu_index == 0
			&& mvu_divtrace::g_interp_op_idx < mvu_divtrace::g_interp_fps.size())
		{
			const u32 idx = mvu_divtrace::g_interp_op_idx;
			mvu_divtrace::g_interp_fps[idx] = mvu_divtrace::FingerprintRegs(vuRegs[0]);
			mvu_divtrace::g_interp_xpc[idx] = dt_pre_xPC;
			if (idx >= mvu_divtrace::g_full_lo && idx < mvu_divtrace::g_full_hi)
			{
				auto& snap = mvu_divtrace::g_interp_snaps[idx - mvu_divtrace::g_full_lo];
				std::memcpy(&snap.regs, &vuRegs[0], sizeof(VURegs));
				snap.meta_idx = 0xFFFF;
				snap.pre_xPC  = dt_pre_xPC;
			}
			++mvu_divtrace::g_interp_op_idx;
		}
#endif
	}
	VU0.VI[REG_TPC].UL = (VU0.VI[REG_TPC].UL & VU0_PROGMASK) >> 3;

	const s8 ee_cycle_rate = EECycleRate::GetEffective();
	if (ee_cycle_rate != 0 && (!EmuConfig.Gamefixes.VUSyncHack || ee_cycle_rate < 0))
	{
		u64 cycle_change = VU0.cycle - startcycles;
		VU0.cycle -= cycle_change;
		switch (std::min(static_cast<int>(ee_cycle_rate), static_cast<int>(cycle_change)))
		{
			case -3: // 50%
				cycle_change *= 2.0f;
				break;
			case -2: // 60%
				cycle_change *= 1.6666667f;
				break;
			case -1: // 75%
				cycle_change *= 1.3333333f;
				break;
			case 1: // 130%
				cycle_change /= 1.3f;
				break;
			case 2: // 180%
				cycle_change /= 1.8f;
				break;
			case 3: // 300%
				cycle_change /= 3.0f;
				break;
			default:
				break;
		}
		VU0.cycle += cycle_change;
	}

	VU0.nextBlockCycles = (VU0.cycle - cpuRegs.cycle) + 1;
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
	if (profile_sample)
		NoJITImprovements::RecordRuntimeProfileSample(NoJITImprovements::RuntimeProfileDomain::VU0,
			NoJITImprovements::ProfileMonotonicNanoseconds() - profile_start, 256);
#endif
}
