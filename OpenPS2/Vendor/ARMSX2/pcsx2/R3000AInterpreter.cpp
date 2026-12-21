// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "NWCodeGeneration.h"
#include "NWEventBatch.h"
#include "IopThread/IopThreadMode.h"
#include <array>
#include <cstring>
#include "R3000A.h"
#include "Common.h"
#include "Config.h"
#include "VMManager.h"

#include "R5900OpcodeTables.h"

static __fi u32 nwIopFetch32(u32 pc)
{
#if defined(NW_NOJIT_IOP_INLINE_FETCH) && NW_NOJIT_IOP_INLINE_FETCH
	const u32 m = pc & 0x1fffffffu;
	const u32 t = m >> 16;
	if (t != 0x1f80u && t != 0x1d00u) [[likely]]
	{
		const u8* p = reinterpret_cast<const u8*>(psxMemRLUT[t]);
		if (p) [[likely]]
			return *reinterpret_cast<const u32*>(p + (m & 0xffffu));
	}
#endif
	return iopMemRead32(pc);
}
#include "DebugTools/Breakpoints.h"
#include "IopBios.h"
#include "IopHw.h"
#include "IopThread/EeBridge.h"
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
#include "no-jit-improvements.h"
#endif

#if defined(NW_NOJIT_IOP_IDLE_SKIP) && NW_NOJIT_IOP_IDLE_SKIP
#include "NWIOPIdleSkip.h"
#include "IopMem.h"
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
#include "NWHleTrace.h"
#endif
#endif

using namespace R3000A;

// Used to flag delay slot instructions when throwig exceptions.
bool iopIsDelaySlot = false;

static bool branch2 = 0;
static u32 branchPC;
#if defined(NW_NOJIT_IOP_IDLE_FUSED) && NW_NOJIT_IOP_IDLE_FUSED
static u32 s_nw_idle_words_pc = ~0u;
static u32 s_nw_idle_branch_word = 0;
#endif

static void doBranch(s32 tar);	// forward declared prototype

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, offset                                 *
*********************************************************/

void psxBGEZ()         // Branch if Rs >= 0
{
	if (_i32(_rRs_) >= 0) doBranch(_BranchTarget_);
}

void psxBGEZAL()   // Branch if Rs >= 0 and link
{
	_SetLink(31);
	if (_i32(_rRs_) >= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void psxBGTZ()          // Branch if Rs >  0
{
	if (_i32(_rRs_) > 0) doBranch(_BranchTarget_);
}

void psxBLEZ()         // Branch if Rs <= 0
{
	if (_i32(_rRs_) <= 0) doBranch(_BranchTarget_);
}
void psxBLTZ()          // Branch if Rs <  0
{
	if (_i32(_rRs_) < 0) doBranch(_BranchTarget_);
}

void psxBLTZAL()    // Branch if Rs <  0 and link
{
	_SetLink(31);
	if (_i32(_rRs_) < 0)
		{
			doBranch(_BranchTarget_);
		}
}

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, rt, offset                             *
*********************************************************/

void psxBEQ()   // Branch if Rs == Rt
{
	if (_i32(_rRs_) == _i32(_rRt_)) doBranch(_BranchTarget_);
}

void psxBNE()   // Branch if Rs != Rt
{
	if (_i32(_rRs_) != _i32(_rRt_)) doBranch(_BranchTarget_);
}

/*********************************************************
* Jump to target                                         *
* Format:  OP target                                     *
*********************************************************/
void psxJ()
{
	// check for iop module import table magic
	u32 delayslot = nwIopFetch32(psxRegs.pc);
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
	if (delayslot >> 16 == 0x2400)
		NWCodeGeneration::BoundaryIOP();
#endif
	if (delayslot >> 16 == 0x2400 && irxImportExec(irxImportTableAddr(psxRegs.pc), delayslot & 0xffff))
		return;

	doBranch(_JumpTarget_);
}

void psxJAL()
{
	_SetLink(31);
	doBranch(_JumpTarget_);
}

/*********************************************************
* Register jump                                          *
* Format:  OP rs, rd                                     *
*********************************************************/
void psxJR()
{
	doBranch(_u32(_rRs_));
}

void psxJALR()
{
	const u32 target = _u32(_rRs_); // latch the target before linking
	if (_Rd_)
	{
		_SetLink(_Rd_);
	}
	doBranch(target);
}

void psxBreakpoint(bool memcheck)
{
	u32 pc = psxRegs.pc;
	if (CBreakPoints::CheckSkipFirst(BREAKPOINT_IOP, pc) != 0)
	{
		CBreakPoints::ClearSkipFirst(BREAKPOINT_IOP);
		return;
	}

	if (!memcheck)
	{
		auto cond = CBreakPoints::GetBreakPointCondition(BREAKPOINT_IOP, pc);
		if (cond && !cond->Evaluate())
			return;

		if (!CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, pc))
			return;
	}

	CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_IOP);
	EeBridge::RequestPause();
}

void psxMemcheck(u32 op, u32 bits, bool store)
{
	// compute accessed address
	u32 start = psxRegs.GPR.r[(op >> 21) & 0x1F];
	if ((s16)op != 0)
		start += (s16)op;

	u32 end = start + bits / 8;

	const auto checks = CBreakPoints::GetMemChecks(BREAKPOINT_IOP);
	for (size_t i = 0; i < checks.size(); i++)
	{
		const auto& check = checks[i];

		if (check.result == 0)
			continue;
		if ((check.memCond & MEMCHECK_WRITE) == 0 && store)
			continue;
		if ((check.memCond & MEMCHECK_READ) == 0 && !store)
			continue;

		if (check.hasCond)
		{
			if (!check.cond.Evaluate())
				continue;
		}

		if (start < check.end && check.start < end)
			psxBreakpoint(true);
	}
}

void psxCheckMemcheck()
{
	u32 pc = psxRegs.pc;
	int needed = psxIsMemcheckNeeded(pc);
	if (needed == 0)
		return;

	u32 op = iopMemRead32(needed == 2 ? pc + 4 : pc);
	// Yeah, we use the R5900 opcode table for the R3000
	const R5900::OPCODE& opcode = R5900::GetInstruction(op);

	bool store = (opcode.flags & IS_STORE) != 0;
	switch (opcode.flags & MEMTYPE_MASK)
	{
	case MEMTYPE_BYTE:
		psxMemcheck(op, 8, store);
		break;
	case MEMTYPE_HALF:
		psxMemcheck(op, 16, store);
		break;
	case MEMTYPE_WORD:
		psxMemcheck(op, 32, store);
		break;
	case MEMTYPE_DWORD:
		psxMemcheck(op, 64, store);
		break;
	}
}

///////////////////////////////////////////
// These macros are used to assemble the repassembler functions

static __fi void execI();
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
#include "NWIOPRecords.inl"
#endif

static __fi void execI()
{
	// This function is called for every instruction.
	// Enabling the define below will probably, no, will cause the interpretor to be slower.
//#define EXTRA_DEBUG
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
	if (psxIsBreakpointNeeded(psxRegs.pc))
		psxBreakpoint(false);

	psxCheckMemcheck();
	
	CBreakPoints::CommitClearSkipFirst(BREAKPOINT_IOP);
#endif

	// Inject IRX hack
	if (psxRegs.pc == 0x1630 && EmuConfig.CurrentIRX.length() > 3) {
		if (iopMemRead32(0x20018) == 0x1F) {
			// FIXME do I need to increase the module count (0x1F -> 0x20)
			iopMemWrite32(0x20094, 0xbffc0000);
		}
	}

	psxRegs.code = nwIopFetch32(psxRegs.pc);

		PSXCPU_LOG("%s", disR3000AF(psxRegs.code, psxRegs.pc));

#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
	NWIOPRecords::InterpreterBoundary(psxRegs.code);
#endif
	psxRegs.pc+= 4;
	psxRegs.cycle++;

#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
	if (psxRegs.code == 0)
		return;
#endif
	psxBSC[psxRegs.code >> 26]();
}

#if defined(NW_NOJIT_IOP_DECODED_BLOCKS) && NW_NOJIT_IOP_DECODED_BLOCKS
namespace
{
	using IopHandler = void (*)();
	struct IopDecodedBlock
	{
		u32 pc = ~0u;
		u8 count = 0;
		const u8* source = nullptr;
		u64 generation = 0;
		std::array<u32, 16> code{};
		std::array<IopHandler, 16> handlers{};
	};
	std::array<IopDecodedBlock, 4096> nwIopBlocks{};

	static IopHandler nwDecodeIOP(u32 code)
	{
		switch (code >> 26)
		{
		case 0: return psxSPC[code & 63];
		case 1: return psxREG[(code >> 16) & 31];
		case 16: return psxCP0[(code >> 21) & 31];
		default: return psxBSC[code >> 26];
		}
	}

	static bool nwIOPEndsBlock(u32 code)
	{
		const u32 primary = code >> 26;
		if (primary >= 8 && primary <= 15) return false;
		if (primary != 0) return true;
		switch (code & 63)
		{
		case 0: case 2: case 3: case 4: case 6: case 7:
		case 16: case 17: case 18: case 19:
		case 24: case 25: case 26: case 27:
		case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39:
		case 42: case 43:
			return false;
		default:
			return true;
		}
	}

	static __fi bool nwExecuteIOPDecodedBlock()
	{
#if defined(PCSX2_DEVBUILD) || defined(PCSX2_RECOMPILER_TESTS) || defined(EXTRA_DEBUG)
		return false;
#else
		const u32 pc = psxRegs.pc;
		const u32 physical = pc & 0x1fffffff;
		if (IopThread::GetMode() != IopThreadMode::Off || !psxMemRLUT || (pc & 3) || physical >= 0x800000 ||
			(psxRegs.CP0.n.Status & 0x10000) || EmuConfig.Trace.Enabled || pc == 0x1630)
			return false;
		const u8* source = iopVirtMemR<u8>(pc);
		if (source != iopMem->Main + (physical & (Ps2MemSize::ExposedIopRam - 1))) return false;
		auto& block = nwIopBlocks[((pc >> 2) ^ (pc >> 13)) & (nwIopBlocks.size() - 1)];
		const u64 generation = NWCodeGeneration::ReadIOPGeneration(pc);
		if (block.pc != pc || block.source != source || block.generation != generation ||
			!block.count || std::memcmp(source, block.code.data(), block.count * 4) != 0)
		{
			block.pc = ~0u;
			block.count = 0;
			const u32 capacity = std::min<u32>(16, (4096 - (pc & 4095)) / 4);
			for (u32 i = 0; i < capacity; ++i)
			{
				if (pc + i * 4 == 0x1630) break;
				u32 code;
				std::memcpy(&code, source + i * 4, 4);
				block.code[i] = code;
				block.handlers[i] = nwDecodeIOP(code);
				++block.count;
				if (nwIOPEndsBlock(code)) break;
			}
			if (!block.count) return false;
			block.source = source;
			block.generation = generation;
			block.pc = pc;
		}
		for (u32 i = 0; i < block.count; ++i)
		{
			if (psxRegs.pc != pc + i * 4 || branch2) break;
			psxRegs.code = block.code[i];
			PSXCPU_LOG("%s", disR3000AF(psxRegs.code, psxRegs.pc));
			psxRegs.pc += 4;
			++psxRegs.cycle;
#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
			if (psxRegs.code == 0) continue;
#endif
			block.handlers[i]();
		}
		return true;
#endif
	}
}
#endif

static __fi void nwIopBranchHooks(s32 tar)
{
	if (tar == 0x0)
		DevCon.Warning("[R3000 Interpreter] Warning: Branch to 0x0!");

	// When upgrading the IOP, there are two resets, the second of which is a 'fake' reset
	// This second 'reset' involves UDNL calling SYSMEM and LOADCORE directly, resetting LOADCORE's modules
	// This detects when SYSMEM is called and clears the modules then
	if(tar == 0x890)
	{
		DevCon.WriteLn(Color_Gray, "R3000 Debugger: Branch to 0x890 (SYSMEM). Clearing modules.");
		R3000SymbolGuardian.ClearIrxModules();
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
		NWHleTrace::IopReboot();
#endif
	}

	// Override the memory size argument to IOPBOOT
	if(static_cast<u32>(tar) == 0xbfc4a000) {
		psxRegs.GPR.n.a0 = Ps2MemSize::ExposedIopRam >> 20;
	}
}

static void doBranch(s32 tar) {
	nwIopBranchHooks(tar);

	branch2 = iopIsDelaySlot = true;
	branchPC = tar;
	execI();
	PSXCPU_LOG( "\n" );
	iopIsDelaySlot = false;
	psxRegs.pc = branchPC;

	nwIopEventTestAtBoundary();
}

// Interpret exactly one IOP instruction at psxRegs.pc, then return. This is the
// ARM64 IOP recompiler's per-instruction fallback for opcodes it cannot yet compile.
// It mirrors the interpreter's inner step: execI() reads the op, advances pc, charges
// one cycle and dispatches; for a branch opcode the interpreter's doBranch runs the
// delay slot, redirects pc and runs the IOP event test, exactly as in intExecuteBlock.
// It must NOT end the IOP timeslice (that is driven by the rec's recExecuteBlock loop
// via iopCycleEE).
void iopExecuteOneInst()
{
	execI();
}

static void intReserve() {
}

static void intAlloc() {
}

#if defined(NW_NOJIT_IOP_CHAIN) && NW_NOJIT_IOP_CHAIN
namespace NWIOPChain { static void Reset(); }
#endif

static void intReset() {
#if defined(NW_NOJIT_IOP_CHAIN) && NW_NOJIT_IOP_CHAIN
	NWIOPChain::Reset();
#endif
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
	NWCodeGeneration::BoundaryIOP();
#endif
#if defined(NW_NOJIT_IOP_DECODED_BLOCKS) && NW_NOJIT_IOP_DECODED_BLOCKS
	for (auto& block : nwIopBlocks) { block.pc = ~0u; block.count = 0; }
#endif
	intAlloc();
}

#if defined(NW_NOJIT_IOP_IDLE_SKIP) && NW_NOJIT_IOP_IDLE_SKIP
static __fi void nwTryIOPIdleSkip()
{
#if defined(PCSX2_DEVBUILD) || defined(PCSX2_RECOMPILER_TESTS) || defined(EXTRA_DEBUG)
	return;
#else
#if defined(NW_NOJIT_IOP_IDLE_BUDGET_FIRST) && NW_NOJIT_IOP_IDLE_BUDGET_FIRST
	if (psxRegs.iopCycleEE < 16)
		return;
#endif
#if defined(NW_NOJIT_IOP_IDLE_EARLY_OUT) && NW_NOJIT_IOP_IDLE_EARLY_OUT
	if (!branch2 || iopIsDelaySlot || branchPC != psxRegs.pc || psxRegs.code != 0)
		return;
#endif
	if (!EmuConfig.Speedhacks.WaitLoop || EmuConfig.Trace.Enabled ||
		(psxRegs.CP0.n.Status & 0x10000) || !psxMemRLUT)
		return;
	const u64 ramBytes = std::min<u64>(2 * 1024 * 1024, Ps2MemSize::ExposedIopRam);
	if (ramBytes < 8 || psxRegs.pc > ramBytes - 8 || psxNextDeltaCounter <= 0 ||
		psxNextStartCounter > std::numeric_limits<u64>::max() - static_cast<u64>(psxNextDeltaCounter))
		return;
	const NWIOPIdleSkip::Policy policy{
		.enabled = true,
		.ps2Mode = !(psxHu32(HW_ICFG) & 8),
		.quietReleaseExecution = true,
		.stableBranchBoundary = branch2 && !iopIsDelaySlot && branchPC == psxRegs.pc,
#if defined(NW_NOJIT_IOP_IDLE_PENDING) && NW_NOJIT_IOP_IDLE_PENDING
		.pendingDeviceInterrupt = false,
#else
		.pendingDeviceInterrupt = psxRegs.interrupt != 0,
#endif
		.pendingHardwareIRQ = psxHu32(HW_ICTRL) && (psxHu32(HW_ISTAT) & psxHu32(HW_IMASK)),
		.counterDeadline = psxNextStartCounter + static_cast<u64>(psxNextDeltaCounter),
	};
	u64 unusedDiagnosticPairs = 0;
	NWIOPIdleSkip::TrySkip(psxRegs, policy,
		[](u32 pc, u32& branch, u32& delay) {
#if defined(NW_NOJIT_IOP_IDLE_FUSED) && NW_NOJIT_IOP_IDLE_FUSED
			if (pc == s_nw_idle_words_pc)
			{
				s_nw_idle_words_pc = ~0u;
				branch = s_nw_idle_branch_word;
				delay = 0;
				return true;
			}
#endif
			u32 words[2];
			if (!iopMemSafeReadBytes(pc, words, sizeof(words))) return false;
			branch = words[0]; delay = words[1];
			return true;
		}, []() { nwIopEventTestAtBoundary(); }, unusedDiagnosticPairs);
#endif
}
#endif

#if defined(NW_NOJIT_IOP_PC_STATS) && NW_NOJIT_IOP_PC_STATS
#include "IopMem.h"
#include <cstring>
namespace
{
	struct NWIopPcStat { u32 pc; u64 entries, instructions; };
	static NWIopPcStat s_nw_iop_pc[1u << 14];
	static u64 s_nw_iop_total, s_nw_iop_runs;
	static __fi void NWIopPcNote(u32 pc, u64 instructions)
	{
		s_nw_iop_total += instructions;
		++s_nw_iop_runs;
		u32 h = (pc * 0x9E3779B1u) >> 18;
		for (u32 probe = 0; probe < 32; ++probe, h = (h + 1) & ((1u << 14) - 1))
		{
			NWIopPcStat& e = s_nw_iop_pc[h];
			if (e.entries && e.pc != pc)
				continue;
			e.pc = pc;
			++e.entries;
			e.instructions += instructions;
			return;
		}
	}
}
void NWIOPPcStatsReport(unsigned long long to)
{
	NWIopPcStat* top[24] = {};
	for (NWIopPcStat& e : s_nw_iop_pc)
	{
		if (!e.entries || (top[23] && e.instructions <= top[23]->instructions))
			continue;
		int i = 23;
		for (; i > 0 && (!top[i - 1] || top[i - 1]->instructions < e.instructions); --i)
			top[i] = top[i - 1];
		top[i] = &e;
	}
	Console.WriteLn("@@NW_IOP_PC_STATS@@ to=%llu instructions=%llu runs=%llu", to,
		static_cast<unsigned long long>(s_nw_iop_total), static_cast<unsigned long long>(s_nw_iop_runs));
	for (int i = 0; i < 24 && top[i]; ++i)
	{
		u32 w[8] = {};
		iopMemSafeReadBytes(top[i]->pc, w, sizeof(w));
		Console.WriteLn("@@NW_IOP_PC_TOP@@ pc=%08x entries=%llu instructions=%llu code=%08x %08x %08x %08x %08x %08x %08x %08x", top[i]->pc,
			static_cast<unsigned long long>(top[i]->entries), static_cast<unsigned long long>(top[i]->instructions),
			w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
	}
	std::memset(s_nw_iop_pc, 0, sizeof(s_nw_iop_pc));
	s_nw_iop_total = s_nw_iop_runs = 0;
}
#endif

#if defined(NW_NOJIT_IOP_IDLE_FAST) && NW_NOJIT_IOP_IDLE_FAST
static __fi bool nwIopIdleIteration()
{
#if defined(PCSX2_DEVBUILD) || defined(PCSX2_RECOMPILER_TESTS) || defined(EXTRA_DEBUG)
	return false;
#else
	const u32 pc = psxRegs.pc;
	if ((pc & 3) || pc == 0 || pc == 0x1630 || pc == 0x890 || !psxMemRLUT || EmuConfig.Trace.Enabled)
		return false;
	const u32 m = pc & 0x1fffffffu, t = m >> 16;
	if (t == 0x1f80u || t == 0x1d00u || ((m + 4) >> 16) != t)
		return false;
	const u8* page = reinterpret_cast<const u8*>(psxMemRLUT[t]);
	if (!page)
		return false;
	u32 words[2];
	std::memcpy(words, page + (m & 0xffffu), sizeof(words));
	if (words[1] != 0 || (words[0] != 0x1000ffffu && words[0] != (0x08000000u | ((pc >> 2) & 0x03ffffffu))))
		return false;
	if (words[0] != 0x1000ffffu && (((pc + 4) & 0xf0000000u) | ((pc >> 2 & 0x03ffffffu) << 2)) != pc)
		return false;
	psxRegs.code = 0;
	psxRegs.cycle += 2;
	branch2 = iopIsDelaySlot = true;
	branchPC = pc;
	iopIsDelaySlot = false;
#if defined(NW_NOJIT_IOP_IDLE_FUSED) && NW_NOJIT_IOP_IDLE_FUSED
	if (!psxRegs.interrupt &&
		static_cast<int>(psxRegs.cycle - psxNextStartCounter) < psxNextDeltaCounter &&
		!(psxHu32(HW_ICTRL) && (psxHu32(HW_ISTAT) & psxHu32(HW_IMASK)) &&
		  (psxRegs.CP0.n.Status & 0xFE01) >= 0x401))
	{
		s_nw_idle_words_pc = pc;
		s_nw_idle_branch_word = words[0];
	}
#endif
	nwIopEventTestAtBoundary();
	return true;
#endif
}
#endif

#if defined(NW_NOJIT_IOP_CHAIN) && NW_NOJIT_IOP_CHAIN
#include "NWIOPChain.inl"
#endif

static s32 intExecuteBlock( s32 eeCycles )
{
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
	NWCodeGeneration::BoundaryIOP();
#endif
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
	static thread_local u32 profile_calls = 0;
	const bool profile_sample = (++profile_calls & 255u) == 0;
	const u64 profile_start = profile_sample ? NoJITImprovements::ProfileMonotonicNanoseconds() : 0;
#endif
	psxRegs.iopBreak = 0;
	psxRegs.iopCycleEE = eeCycles;
	u64 lastIOPCycle = 0;

	while (psxRegs.iopCycleEE > 0)
	{
		lastIOPCycle = psxRegs.cycle;
		if ((psxHu32(HW_ICFG) & 8) && ((psxRegs.pc & 0x1fffffffU) == 0xa0 || (psxRegs.pc & 0x1fffffffU) == 0xb0 || (psxRegs.pc & 0x1fffffffU) == 0xc0))
		{
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
			NWCodeGeneration::BoundaryIOP();
#endif
			psxBiosCall();
		}

		branch2 = 0;
#if defined(NW_NOJIT_IOP_PC_STATS) && NW_NOJIT_IOP_PC_STATS
		const u32 nw_run_pc = psxRegs.pc;
		const u32 nw_run_cycle = psxRegs.cycle;
#endif
#if defined(NW_NOJIT_IOP_IDLE_FUSED) && NW_NOJIT_IOP_IDLE_FUSED
		s_nw_idle_words_pc = ~0u;
#endif
#if defined(NW_NOJIT_IOP_IDLE_FAST) && NW_NOJIT_IOP_IDLE_FAST
		if (!nwIopIdleIteration())
#endif
		{
#if defined(NW_NOJIT_IOP_CHAIN) && NW_NOJIT_IOP_CHAIN
			if (NWIOPChain::Run(lastIOPCycle))
				continue;
#endif
			while (!branch2)
			{
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
				if (NWIOPRecords::Execute()) continue;
#elif defined(NW_NOJIT_IOP_DECODED_BLOCKS) && NW_NOJIT_IOP_DECODED_BLOCKS
				if (nwExecuteIOPDecodedBlock()) continue;
#endif
				execI();
			}
		}

		
#if defined(NW_NOJIT_IOP_PC_STATS) && NW_NOJIT_IOP_PC_STATS
		NWIopPcNote(nw_run_pc, static_cast<u32>(psxRegs.cycle - nw_run_cycle));
#endif
		if ((psxHu32(HW_ICFG) & (1 << 3)))
		{
			// F = gcd(PS2CLK, PSXCLK) = 230400
			const u32 cnum = 1280; // PS2CLK / F
			const u32 cdenom = 147; // PSXCLK / F

			//One of the Iop to EE delta clocks to be set in PS1 mode.
			const u32 t = ((cnum * (psxRegs.cycle - lastIOPCycle)) + psxRegs.iopCycleEECarry);
			psxRegs.iopCycleEE -= t / cdenom;
			psxRegs.iopCycleEECarry = t % cdenom;
		}
		else
		{ 
			//default ps2 mode value
			psxRegs.iopCycleEE -= (psxRegs.cycle - lastIOPCycle) * 8;
		}
#if defined(NW_NOJIT_IOP_IDLE_SKIP) && NW_NOJIT_IOP_IDLE_SKIP
		nwTryIOPIdleSkip();
#endif
	}

#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
	if (profile_sample)
		NoJITImprovements::RecordRuntimeProfileSample(NoJITImprovements::RuntimeProfileDomain::IOP,
			NoJITImprovements::ProfileMonotonicNanoseconds() - profile_start, 256);
#endif
	return psxRegs.iopBreak + psxRegs.iopCycleEE;
}

static void intClear(u32 Addr, u32 Size) {
	NWCodeGeneration::WriteIOP(Addr, static_cast<u32>(std::min<u64>(static_cast<u64>(Size) * 4, Ps2MemSize::TotalIopRam)));
}

static void intShutdown() {
#if defined(NW_NOJIT_IOP_CHAIN) && NW_NOJIT_IOP_CHAIN
	NWIOPChain::Reset();
#endif
}

R3000Acpu psxInt = {
	intReserve,
	intReset,
	intExecuteBlock,
	intClear,
	intShutdown
};
