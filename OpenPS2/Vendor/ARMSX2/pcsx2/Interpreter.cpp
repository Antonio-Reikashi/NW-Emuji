// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "NWCodeGeneration.h"
#include "Common.h"
#include "R5900OpcodeTables.h"
#include "VMManager.h"
#include "Elfheader.h"
#include "Cache.h"
#include "EECycleRate.h"
#include "ee_divtrace.h"
#include "no-jit-improvements.h"
#if defined(NW_EMUJI_BIOS) && NW_EMUJI_BIOS && defined(NW_HLE_TRACE) && NW_HLE_TRACE
#include "EmujiBios/EmujiBios.h"
#endif

#include "DebugTools/Breakpoints.h"

#include "common/FastJmp.h"

#include <atomic>
#include <float.h>
#include <array>
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
#include "vtlb.h"
#include <cstring>
#endif

#if (defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2) || (defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2) || (defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2)
#include "VUmicro.h"
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
#include "NWEEcop2Math.h"
#endif

#if defined(NW_NOJIT_EE_CACHED3_COP1) && NW_NOJIT_EE_CACHED3_COP1
#include "NWEECached3Cop1.h"
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
#include "EeFpuCached3.h"
#endif
#endif

using namespace R5900;		// for OPCODE and OpcodeImpl

extern int vu0branch, vu1branch;

static int branch2 = 0;
static u32 cpuBlockCycles = 0;		// 3 bit fixed point version of cycle count
static std::string disOut;
static std::atomic<bool> intExitExecution{false};
static thread_local bool intOwnThread = false;
static fastjmp_buf intJmpBuf;
static bool intJmpArmed = false;
static u32 intLastBranchTo;

void intEventTest();

static __fi void intBranchEventTest()
{
#if defined(NW_NOJIT_EE_REC_EVENTS) && NW_NOJIT_EE_REC_EVENTS
	if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) < 0)
		return;
#endif
	intEventTest();
}

// Charge raw block cycles for a syscall handler the interpreter
// SKIPPED (FlushCache/iFlushCache under g_skip_flushcache_syscall), mirroring the
// JIT's recSYSCALL `s_nBlockCycles += 5650`. cpuBlockCycles is the same 3-bit
// fixed-point accumulator as the JIT's s_nBlockCycles with identical scaling
// (intUpdateCPUCycles == scaleblockcycles_calculation), so adding the same raw
// constant keeps the cycle-derived hardware (EE timers) in lockstep across the
// skip. Gated entirely by the caller; no effect in production.
void intChargeSkippedHandlerCycles(u32 raw_block_cycles)
{
	cpuBlockCycles += raw_block_cycles;
}

void intUpdateCPUCycles()
{
	const bool lowcycles = (cpuBlockCycles <= 40);
	const s8 cyclerate = EECycleRate::GetEffective();
	u32 scale_cycles = 0;

	if (cyclerate == 0 || lowcycles || cyclerate < -99 || cyclerate > 3)
		scale_cycles = cpuBlockCycles >> 3;

	else if (cyclerate > 1)
		scale_cycles = cpuBlockCycles >> (2 + cyclerate);

	else if (cyclerate == 1)
		scale_cycles = (cpuBlockCycles >> 3) / 1.3f; // Adds a mild 30% increase in clockspeed for value 1.

	else if (cyclerate == -1) // the mildest value.
		// These values were manually tuned to yield mild speedup with high compatibility
		scale_cycles = (cpuBlockCycles <= 80 || cpuBlockCycles > 168 ? 5 : 7) * cpuBlockCycles / 32;

	else
		scale_cycles = ((5 + (-2 * (cyclerate + 1))) * cpuBlockCycles) >> 5;

	// Ensure block cycle count is never less than 1.
	cpuRegs.cycle += (scale_cycles < 1) ? 1 : scale_cycles;

	if (cyclerate > 1)
	{
		cpuBlockCycles &= (0x1 << (cyclerate + 2)) - 1;
	}
	else
	{
		cpuBlockCycles &= 0x7;
	}
}

#ifdef PCSX2_RECOMPILER_TESTS
// Test-only counterpart of recEeScaleBlockCyclesForTest: the interpreter keeps
// its own hand-written copy of the same seven formulas, so the characterization
// table drives both and requires them to agree. Restores cpuBlockCycles and
// cpuRegs.cycle.
u32 intScaleBlockCyclesForTest(u32 raw_block_cycles, u32* out_remainder)
{
	const u32 saved_block = cpuBlockCycles;
	const u32 saved_cycle = cpuRegs.cycle;
	cpuBlockCycles = raw_block_cycles;
	intUpdateCPUCycles();
	const u32 charge = cpuRegs.cycle - saved_cycle;
	if (out_remainder)
		*out_remainder = cpuBlockCycles;
	cpuBlockCycles = saved_block;
	cpuRegs.cycle = saved_cycle;
	return charge;
}
#endif

// These macros are used to assemble the repassembler functions

void intBreakpoint(bool memcheck)
{
	const u32 pc = cpuRegs.pc;
 	if (CBreakPoints::CheckSkipFirst(BREAKPOINT_EE, pc) != 0)
	{
		CBreakPoints::ClearSkipFirst(BREAKPOINT_EE);
		return;
	}

	if (!memcheck)
	{
		auto cond = CBreakPoints::GetBreakPointCondition(BREAKPOINT_EE, pc);
		if (cond && !cond->Evaluate())
			return;

		if(!CBreakPoints::HandleBreakpointHit(BREAKPOINT_EE, pc))
			return;
	}

	CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_EE);
	VMManager::SetPaused(true);
	Cpu->ExitExecution();
}

void intMemcheck(u32 op, u32 bits, bool store)
{
	// compute accessed address
	u32 start = cpuRegs.GPR.r[(op >> 21) & 0x1F].UL[0];
	if (static_cast<s16>(op) != 0)
		start += static_cast<s16>(op);
	if (bits == 128)
		start &= ~0x0F;

	start = standardizeBreakpointAddress(start);
	const u32 end = start + bits/8;

	const auto checks = CBreakPoints::GetMemChecks(BREAKPOINT_EE);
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
			intBreakpoint(true);
	}
}

void intCheckMemcheck()
{
	const u32 pc = cpuRegs.pc;
	const int needed = isMemcheckNeeded(pc);
	if (needed == 0)
		return;

	const u32 op = memRead32(needed == 2 ? pc + 4 : pc);
	const OPCODE& opcode = GetInstruction(op);

	const bool store = (opcode.flags & IS_STORE) != 0;
	switch (opcode.flags & MEMTYPE_MASK)
	{
		case MEMTYPE_BYTE:
			intMemcheck(op, 8, store);
			break;
		case MEMTYPE_HALF:
			intMemcheck(op, 16, store);
			break;
		case MEMTYPE_WORD:
			intMemcheck(op, 32, store);
			break;
		case MEMTYPE_DWORD:
			intMemcheck(op, 64, store);
			break;
		case MEMTYPE_QWORD:
			intMemcheck(op, 128, store);
			break;
	}
}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
namespace NoJITImprovements::Cached2::Cached3 { static void LoopBreakCold(); }
#endif
static void execI()
{
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
	NoJITImprovements::Cached2::Cached3::LoopBreakCold();
#endif
	NWCodeGeneration::BoundaryEE();
	// execI is called for every instruction so it must remains as light as possible.
	// If you enable the next define, Interpreter will be much slower (around
	// ~4fps on 3.9GHz Haswell vs ~8fps (even 10fps on dev build))
	// Extra note: due to some cycle count issue PCSX2's internal debugger is
	// not yet usable with the interpreter
//#define EXTRA_DEBUG
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
	// check if any breakpoints or memchecks are triggered by this instruction
	if (isBreakpointNeeded(cpuRegs.pc))
		intBreakpoint(false);

	intCheckMemcheck();

	CBreakPoints::CommitClearSkipFirst(BREAKPOINT_EE);
#endif

	const u32 pc = cpuRegs.pc;
	// We need to increase the pc before executing the memRead32. An exception could appears
	// and it expects the PC counter to be pre-incremented
	cpuRegs.pc += 4;

	// interprete instruction
	cpuRegs.code = memRead32( pc );
#if defined(NW_EMUJI_BIOS) && NW_EMUJI_BIOS && defined(NW_HLE_TRACE) && NW_HLE_TRACE
	if (EmujiBios::g_step_trace)
		EmujiBios::TraceStep(pc, cpuRegs.code);
#endif

	const OPCODE& opcode = GetCurrentInstruction();
#if 0
	static long int runs = 0;
	//use this to find out what opcodes your game uses. very slow! (rama)
	runs++;
	 //leave some time to startup the testgame
	if (runs > 1599999999)
	{
		 //find all opcodes beginning with "L"
		if (opcode.Name[0] == 'L')
		{
			Console.WriteLn ("Load %s", opcode.Name);
		}
	}
#endif

#if 0
	static long int print_me = 0;
	// Based on cycle
	// if ( cpuRegs.cycle > 0x4f24d714 )
	// Or dump from a particular PC (useful to debug handler/syscall)
	if (pc == 0x80000000)
	{
		print_me = 2000;
	}
	if (print_me)
	{
		print_me--;
		disOut.clear();
		disR5900Fasm(disOut, cpuRegs.code, pc);
		CPU_LOG( disOut.c_str() );
	}
#endif


	cpuBlockCycles += opcode.cycles * (2 - ((cpuRegs.CP0.n.Config >> 18) & 0x1));

	opcode.interpret();

#ifdef PCSX2_RECOMPILER_TESTS
	// One sample per retired instruction (including branch delay slots, which also
	// flow through execI). cpuRegs.pc now points at the next instruction to execute,
	// so a sample with pc=X is "architectural state just before executing X" — the
	// same point the JIT block hook captures for block entry X. Off unless
	// ee_divtrace::g_enabled was set for this frame (single relaxed load otherwise).
	// Test-hook only — release builds drop the per-instruction probe entirely.
	if (ee_divtrace::g_enabled.load(std::memory_order_relaxed))
		ee_divtrace::RecordSample(cpuRegs.pc);
#endif
}

static __fi bool execCachedI(u32 pc, u32 code, const OPCODE& opcode)
{
	// A previous instruction can redirect execution without using an opcode
	// marked as a branch (for example, an exception). Stop at that boundary.
	if (cpuRegs.pc != pc)
		return false;

	cpuRegs.pc = pc + 4;
	cpuRegs.code = code;
#if defined(NW_EMUJI_BIOS) && NW_EMUJI_BIOS && defined(NW_HLE_TRACE) && NW_HLE_TRACE
	if (EmujiBios::g_step_trace)
		EmujiBios::TraceStep(pc, code);
#endif
	cpuBlockCycles += opcode.cycles * (2 - ((cpuRegs.CP0.n.Config >> 18) & 0x1));
	opcode.interpret();

#ifdef PCSX2_RECOMPILER_TESTS
	if (ee_divtrace::g_enabled.load(std::memory_order_relaxed))
		ee_divtrace::RecordSample(cpuRegs.pc);
#endif

	return (opcode.flags & IS_BRANCH) == 0 && cpuRegs.pc == (pc + 4);
}

#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
static void intFinishBranch(u32 target);
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
namespace R5900::Interpreter::OpcodeImpl::COP0 { int CPCOND0(); }
#endif
#if (defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE) || (defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS) || \
	(defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP)
#include "NWEEIdle.h"
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
#include "Host.h"
#endif
#include "NWEEcached3.inl"
#endif
#if defined(NW_EMUJI_BIOS) && NW_EMUJI_BIOS
#include "EmujiBios/EmujiBios.h"
#endif
#if defined(NW_NOJIT_EE_CACHED2_LEAN) && NW_NOJIT_EE_CACHED2_LEAN
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
static __noinline u32 runPrepared(const NoJITImprovements::Cached2::Block& b, u32 i, u32 mult)
{
	using namespace NoJITImprovements::Cached2;
	const Prepared& head = b.prepared[i];
	const u32 end = head.end;
	for (; i < end; ++i)
	{
		const Prepared& p = b.prepared[i];
		if (!p.dst)
			continue;
		const u64 rs = cpuRegs.GPR.r[p.rs].UD[0], rt = cpuRegs.GPR.r[p.rt].UD[0];
		u64 result;
		switch (p.kind)
		{
			case PureOp::Sll: result = s64(s32(u32(rt) << p.imm)); break;
			case PureOp::Srl: result = s64(s32(u32(rt) >> p.imm)); break;
			case PureOp::Sra: result = s64(s32(rt) >> p.imm); break;
			case PureOp::Addiu: result = s64(s32(u32(rs) + u32(s32(s16(p.imm))))); break;
			case PureOp::Daddiu: result = rs + u64(s64(s16(p.imm))); break;
			case PureOp::Addu: result = s64(s32(u32(rs) + u32(rt))); break;
			case PureOp::Daddu: result = rs + rt; break;
			case PureOp::Subu: result = s64(s32(u32(rs) - u32(rt))); break;
			case PureOp::Dsubu: result = rs - rt; break;
			case PureOp::And: result = rs & rt; break;
			case PureOp::Or: result = rs | rt; break;
			case PureOp::Xor: result = rs ^ rt; break;
			case PureOp::Nor: result = ~(rs | rt); break;
			case PureOp::Andi: result = rs & p.imm; break;
			case PureOp::Ori: result = rs | p.imm; break;
			case PureOp::Xori: result = rs ^ p.imm; break;
			case PureOp::Lui: result = s64(s32(u32(p.imm) << 16)); break;
			case PureOp::Slt: result = s64(rs) < s64(rt); break;
			case PureOp::Sltu: result = rs < rt; break;
			case PureOp::Slti: result = s64(rs) < s64(s16(p.imm)); break;
			case PureOp::Sltiu: result = rs < u64(s64(s16(p.imm))); break;
			case PureOp::Movz: if (rt) continue; result = rs; break;
			case PureOp::Movn: if (!rt) continue; result = rs; break;
			default: continue;
		}
		cpuRegs.GPR.r[p.dst].UD[0] = result;
	}
	cpuBlockCycles += head.cycles * mult;
	cpuRegs.pc = b.pc + end * 4u;
	if (head.code_index != CAPACITY)
		cpuRegs.code = b.code[head.code_index];
	return end;
}
#endif
static __fi bool runCached2Lean(const u32 start)
{
	const NoJITImprovements::Cached2::Block* b = NoJITImprovements::Cached2::Lookup(start);
	if (!b)
		return false;
	const u32 n = b->count, stores = b->stores;
	const u32 mult = 2 - ((cpuRegs.CP0.n.Config >> 18) & 0x1);
	for (u32 i = 0; i < n; ++i)
	{
		const u32 pc = start + i * 4u;
		if (cpuRegs.pc != pc)
			break;
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
		if (b->prepared[i].kind != NoJITImprovements::Cached2::PureOp::Generic)
		{
			i = runPrepared(*b, i, mult) - 1;
			continue;
		}
#endif
		cpuRegs.pc = pc + 4;
		const u32 code = b->code[i];
		const OPCODE& op = *b->ops[i];
		cpuBlockCycles += op.cycles * mult;
		if (code == 0)
			continue;
		cpuRegs.code = code;
		op.interpret();
		if ((op.flags & IS_BRANCH) || cpuRegs.pc != pc + 4)
			break;
		if (((stores >> i) & 1u) && NoJITImprovements::Cached2::PageChanged(*b)) [[unlikely]]
			break;
	}
	return true;
}
#if defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
static __fi bool runCached2Linked(u32 start)
{
	const NoJITImprovements::Cached2::Block* b = NoJITImprovements::Cached2::Lookup(start);
	if (!b)
		return false;
	for (;;)
	{
		const u32 n = b->count, stores = b->stores;
		const u32 mult = 2 - ((cpuRegs.CP0.n.Config >> 18) & 0x1);
		for (u32 i = 0; i < n; ++i)
		{
			const u32 pc = start + i * 4u;
			if (cpuRegs.pc != pc)
				break;
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
			if (b->prepared[i].kind != NoJITImprovements::Cached2::PureOp::Generic)
			{
				i = runPrepared(*b, i, mult) - 1;
				continue;
			}
#endif
			cpuRegs.pc = pc + 4;
			const u32 code = b->code[i];
			const OPCODE& op = *b->ops[i];
			cpuBlockCycles += op.cycles * mult;
			if (code == 0)
				continue;
			cpuRegs.code = code;
			op.interpret();
			if ((op.flags & IS_BRANCH) || cpuRegs.pc != pc + 4)
				break;
			if (((stores >> i) & 1u) && NoJITImprovements::Cached2::PageChanged(*b)) [[unlikely]]
				break;
		}
		if (CHECK_CACHE || CHECK_EEREC)
			return true;
		start = cpuRegs.pc;
		b = NoJITImprovements::Cached2::LookupSuccessor(*b, start);
		if (!b)
			return true;
	}
}
#endif
#endif

#if defined(NW_NOJIT_EE_PROFILE) && NW_NOJIT_EE_PROFILE
namespace
{
	struct NWEEProfile
	{
		u64 start_ns = 0, boundaries = 0, blocks = 0, fallbacks = 0, planned = 0, samples = 0;
		std::array<u64, 64> primary{}, special{}, mmi{};
	};
	static NWEEProfile s_nw_ee_profile;

	static void nwEEProfileBoundary()
	{
		auto& stats = s_nw_ee_profile;
		if (!stats.start_ns)
			stats.start_ns = NoJITImprovements::ProfileMonotonicNanoseconds();
		if ((++stats.boundaries & 4095) != 0)
			return;
		const auto now = NoJITImprovements::ProfileMonotonicNanoseconds();
		if (now - stats.start_ns < 30000000000ull)
			return;
		const auto histogram = [](const std::array<u64, 64>& values) {
			std::string text;
			text.reserve(640);
			for (const auto value : values) {
				if (!text.empty()) text += ',';
				text += std::to_string(value);
			}
			return text;
		};
		const auto primary = histogram(stats.primary), special = histogram(stats.special), mmi = histogram(stats.mmi);
		const auto iop = NoJITImprovements::ReadRuntimeProfile(NoJITImprovements::RuntimeProfileDomain::IOP);
		const auto vu0 = NoJITImprovements::ReadRuntimeProfile(NoJITImprovements::RuntimeProfileDomain::VU0);
		const auto vu1 = NoJITImprovements::ReadRuntimeProfile(NoJITImprovements::RuntimeProfileDomain::VU1);
		Console.WriteLn("@@NW_STATIC_EE_PROFILE@@ window_ns=%llu boundaries=%llu cached_blocks=%llu fallback_fetches=%llu "
			"planned_cached_ops=%llu decoded_samples=%llu sampling=1/256 excludes_raw_delays=1 "
			"primary=[%s] special=[%s] mmi=[%s] timing_schema=samples/covered_calls/inclusive_ns "
			"iop_cumulative=%llu/%llu/%llu vu0_cumulative=%llu/%llu/%llu vu1_cumulative=%llu/%llu/%llu",
			static_cast<unsigned long long>(now - stats.start_ns), static_cast<unsigned long long>(stats.boundaries),
			static_cast<unsigned long long>(stats.blocks), static_cast<unsigned long long>(stats.fallbacks),
			static_cast<unsigned long long>(stats.planned), static_cast<unsigned long long>(stats.samples),
			primary.c_str(), special.c_str(), mmi.c_str(),
			static_cast<unsigned long long>(iop.samples), static_cast<unsigned long long>(iop.covered_calls), static_cast<unsigned long long>(iop.elapsed_ns),
			static_cast<unsigned long long>(vu0.samples), static_cast<unsigned long long>(vu0.covered_calls), static_cast<unsigned long long>(vu0.elapsed_ns),
			static_cast<unsigned long long>(vu1.samples), static_cast<unsigned long long>(vu1.covered_calls), static_cast<unsigned long long>(vu1.elapsed_ns));
		stats = {};
		stats.start_ns = now;
	}
	static void nwObserveEEBlock(u32, const NoJITImprovements::EEBlockView& block)
	{
		auto& stats = s_nw_ee_profile;
		++stats.blocks;
		stats.planned += *block.instruction_count;
		if ((stats.blocks & 255) == 1)
		{
			++stats.samples;
			for (u32 i = 0; i < *block.instruction_count; ++i)
			{
				const auto code = block.code[i], primary = code >> 26;
				++stats.primary[primary];
				if (!primary) ++stats.special[code & 63];
				if (primary == 0x1c) ++stats.mmi[code & 63];
			}
		}
		nwEEProfileBoundary();
	}
	static void nwProfileFallback()
	{
		++s_nw_ee_profile.fallbacks;
		nwEEProfileBoundary();
	}
}
#endif

#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
static void intFinishBranch(u32 tar)
{
	// branch being 0 means an exception was thrown, since only the exception
	// handler should ever clear it.

	if( cpuRegs.branch != 0 )
	{
		if (Cpu == &intCpu)
		{
			if (intLastBranchTo == tar && EmuConfig.Speedhacks.WaitLoop)
			{
				intUpdateCPUCycles();
				bool can_skip = true;
				if (tar != 0x81fc0)
				{
					if ((cpuRegs.pc - tar) < (4 * 10))
					{
						for (u32 i = tar; i < cpuRegs.pc; i += 4)
						{
							if (PSM(i) != 0)
							{
								can_skip = false;
								break;
							}
						}
					}
					else
						can_skip = false;
				}

				if (can_skip)
				{
					if (static_cast<s64>(cpuRegs.nextEventCycle - cpuRegs.cycle) > 0)
						cpuRegs.cycle = cpuRegs.nextEventCycle;
					else
						cpuRegs.nextEventCycle = cpuRegs.cycle;
					eeFastForwardKind |= IopThread::FastForward::Interpreter;
				}
			}
		}
		intLastBranchTo = tar;
		cpuRegs.pc = tar;
		cpuRegs.branch = 0;
	}
}
#endif

static __fi void _doBranch_shared(u32 tar)
{
	branch2 = cpuRegs.branch = 1;
	execI();

#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
	intFinishBranch(tar);
#else
	// branch being 0 means an exception was thrown, since only the exception
	// handler should ever clear it.

	if( cpuRegs.branch != 0 )
	{
		if (Cpu == &intCpu)
		{
			if (intLastBranchTo == tar && EmuConfig.Speedhacks.WaitLoop)
			{
				intUpdateCPUCycles();
				bool can_skip = true;
				if (tar != 0x81fc0)
				{
					if ((cpuRegs.pc - tar) < (4 * 10))
					{
						for (u32 i = tar; i < cpuRegs.pc; i += 4)
						{
							if (PSM(i) != 0)
							{
								can_skip = false;
								break;
							}
						}
					}
					else
						can_skip = false;
				}

				if (can_skip)
				{
					if (static_cast<s64>(cpuRegs.nextEventCycle - cpuRegs.cycle) > 0)
						cpuRegs.cycle = cpuRegs.nextEventCycle;
					else
						cpuRegs.nextEventCycle = cpuRegs.cycle;
					eeFastForwardKind |= IopThread::FastForward::Interpreter;
				}
			}
		}
		intLastBranchTo = tar;
		cpuRegs.pc = tar;
		cpuRegs.branch = 0;
	}
#endif
}

static void doBranch( u32 target )
{
	_doBranch_shared( target );
	intUpdateCPUCycles();
	intBranchEventTest();
}

void intDoBranch(u32 target)
{
	//Console.WriteLn("Interpreter Branch ");
	_doBranch_shared( target );

	if( Cpu == &intCpu )
	{
		intUpdateCPUCycles();
		intBranchEventTest();
	}
}

void intSetBranch()
{
	branch2 = /*cpuRegs.branch =*/ 1;
}

////////////////////////////////////////////////////////////////////
// R5900 Branching Instructions!
// These are the interpreter versions of the branch instructions.  Unlike other
// types of interpreter instructions which can be called safely from the recompilers,
// these instructions are not "recSafe" because they may not invoke the
// necessary branch test logic that the recs need to maintain sync with the
// cpuRegs.pc and delaySlot instruction and such.

namespace R5900 {
namespace Interpreter {
namespace OpcodeImpl {

/*********************************************************
* Jump to target                                         *
* Format:  OP target                                     *
*********************************************************/
// fixme: looking at the other branching code, shouldn't those _SetLinks in BGEZAL and such only be set
// if the condition is true? --arcum42

void J()
{
	doBranch(_JumpTarget_);
}

void JAL()
{
	// 0x3563b8 is the start address of the function that invalidate entry in TLB cache
	if (EmuConfig.Gamefixes.GoemonTlbHack) {
		if (_JumpTarget_ == 0x3563b8)
			GoemonUnloadTlb(cpuRegs.GPR.n.a0.UL[0]);
	}
	_SetLink(31);
	doBranch(_JumpTarget_);
}

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, rt, offset                             *
*********************************************************/

void BEQ()  // Branch if Rs == Rt
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] == cpuRegs.GPR.r[_Rt_].SD[0])
		doBranch(_BranchTarget_);
	else
		intBranchEventTest();
}

void BNE()  // Branch if Rs != Rt
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] != cpuRegs.GPR.r[_Rt_].SD[0])
		doBranch(_BranchTarget_);
	else
		intBranchEventTest();
}

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, offset                                 *
*********************************************************/

void BGEZ()    // Branch if Rs >= 0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BGEZAL() // Branch if Rs >= 0 and link
{
	_SetLink(31);
	if (cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BGTZ()    // Branch if Rs >  0
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] > 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BLEZ()   // Branch if Rs <= 0
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] <= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BLTZ()    // Branch if Rs <  0
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BLTZAL()  // Branch if Rs <  0 and link
{
	_SetLink(31);
	if (cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
}

/*********************************************************
* Register branch logic  Likely                          *
* Format:  OP rs, offset                                 *
*********************************************************/


void BEQL()    // Branch if Rs == Rt
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] == cpuRegs.GPR.r[_Rt_].SD[0])
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BNEL()     // Branch if Rs != Rt
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] != cpuRegs.GPR.r[_Rt_].SD[0])
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BLEZL()    // Branch if Rs <= 0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] <= 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BGTZL()     // Branch if Rs >  0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] > 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BLTZL()     // Branch if Rs <  0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BGEZL()     // Branch if Rs >= 0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BLTZALL()   // Branch if Rs <  0 and link
{
	_SetLink(31);
	if(cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

void BGEZALL()   // Branch if Rs >= 0 and link
{
	_SetLink(31);
	if(cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intBranchEventTest();
	}
}

/*********************************************************
* Register jump                                          *
* Format:  OP rs, rd                                     *
*********************************************************/
void JR()
{
	// 0x33ad48 and 0x35060c are the return address of the function (0x356250) that populate the TLB cache
	if (EmuConfig.Gamefixes.GoemonTlbHack) {
		const u32 add = cpuRegs.GPR.r[_Rs_].UL[0];
		if (add == 0x33ad48 || add == 0x35060c)
			GoemonPreloadTlb();
	}
	doBranch(cpuRegs.GPR.r[_Rs_].UL[0]);
}

void JALR()
{
	const u32 temp = cpuRegs.GPR.r[_Rs_].UL[0];

	if (_Rd_)  _SetLink(_Rd_);

	doBranch(temp);
}

} } }		// end namespace R5900::Interpreter::OpcodeImpl


// --------------------------------------------------------------------------------------
//  R5900cpu/intCpu interface (implementations)
// --------------------------------------------------------------------------------------

static void intReserve()
{
	// fixme : detect cpu for use the optimize asm code
}

static void intReset()
{
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
	NoJITImprovements::Cached2::Cached3::LoopReset();
#endif
#if defined(NW_NOJIT_EE_CACHED3_FUSED) && NW_NOJIT_EE_CACHED3_FUSED
	NoJITImprovements::Cached2::Cached3::FusedReset();
#endif
	cpuRegs.branch = 0;
	branch2 = 0;
	NoJITImprovements::ResetEEBlockCache();
#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
	NoJITImprovements::Cached2::Reset();
#endif
#if defined(NW_NOJIT_EE_PROFILE) && NW_NOJIT_EE_PROFILE
	s_nw_ee_profile = {};
#endif
}

// The event test instance for the IOP thread mode in effect. The interpreter reaches it through this
// pointer, which the IOP thread code sets with the mode; the JIT has the address baked into its
// dispatcher instead and pays no load.
CpuEventTestFn g_intEventTestShared = &_cpuEventTest_Shared<IopThreadMode::Off>;

void intEventTest()
{
	// Perform counters, ints, and IOP updates:
	g_intEventTestShared();

	if (intExitExecution.load(std::memory_order_relaxed))
	{
		std::atomic_thread_fence(std::memory_order_acquire);
		intExitExecution.store(false, std::memory_order_relaxed);
		if (CHECK_EEREC)
			writebackCache();
		if (intJmpArmed)
			fastjmp_jmp(&intJmpBuf, 1);
	}
}

static void intSafeExitExecution()
{
	if (!intOwnThread)
	{
		intExitExecution.store(true, std::memory_order_release);
		return;
	}

	// If we're currently processing events, we can't safely jump out of the interpreter here, because we'll
	// leave things in an inconsistent state. So instead, we flag it for exiting once cpuEventTest() returns.
	if (eeEventTestIsActive)
		intExitExecution.store(true, std::memory_order_relaxed);
	else
	{
		if (CHECK_EEREC)
			writebackCache();
		if (!intJmpArmed)
			return;
		fastjmp_jmp(&intJmpBuf, 1);
	}
}

static void intCancelInstruction()
{
	// See execute function.
	pxAssertRel(intJmpArmed, "intCancelInstruction outside execution");
	fastjmp_jmp(&intJmpBuf, 0);
}

#if defined(NW_NOJIT_VU0_NORMAL) && NW_NOJIT_VU0_NORMAL
void NWVU0NormalRefresh();
#endif
static void intExecute()
{
	intOwnThread = true;
	// This will come back as zero the first time it runs, or on instruction cancel.
	// It will come back as nonzero when we exit execution.
	if (fastjmp_set(&intJmpBuf) != 0)
	{
		intJmpArmed = false;
		return;
	}
	intJmpArmed = true;
#if defined(NW_NOJIT_VU0_NORMAL) && NW_NOJIT_VU0_NORMAL
	NWVU0NormalRefresh();
#endif
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
	NoJITImprovements::Cached2::Cached3::Cop2NormalRefresh();
#endif

	for (;;)
	{
		if (!VMManager::Internal::HasBootedELF())
		{
			// Avoid reloading every instruction.
			u32 elf_entry_point = VMManager::Internal::GetCurrentELFEntryPoint();
			u32 eeload_main = g_eeloadMain;
			u32 eeload_exec = g_eeloadExec;
#if defined(NW_EMUJI_BIOS) && NW_EMUJI_BIOS
			const bool emuji_boot = EmujiBios::IsActive();
#endif

			while (true)
			{
				execI();

				if (cpuRegs.pc == EELOAD_START)
				{
					// The EELOAD _start function is the same across all BIOS versions afaik
					const u32 mainjump = memRead32(EELOAD_START + 0x9c);
					if (mainjump >> 26 == 3) // JAL
						g_eeloadMain = ((EELOAD_START + 0xa0) & 0xf0000000U) | (mainjump << 2 & 0x0fffffffU);

					eeload_main = g_eeloadMain;
				}
				else if (cpuRegs.pc == eeload_main)
				{
					eeloadHook();
					if (VMManager::Internal::IsFastBootInProgress())
					{
						// See comments on this code in iR5900.cpp's recRecompile()
						const u32 typeAexecjump = memRead32(EELOAD_START + 0x470);
						const u32 typeBexecjump = memRead32(EELOAD_START + 0x5B0);
						const u32 typeCexecjump = memRead32(EELOAD_START + 0x618);
						const u32 typeDexecjump = memRead32(EELOAD_START + 0x600);
						if ((typeBexecjump >> 26 == 3) || (typeCexecjump >> 26 == 3) || (typeDexecjump >> 26 == 3)) // JAL to 0x822B8
							g_eeloadExec = EELOAD_START + 0x2B8;
						else if (typeAexecjump >> 26 == 3) // JAL to 0x82170
							g_eeloadExec = EELOAD_START + 0x170;
						else
							Console.WriteLn("intExecute: Could not enable launch arguments for fast boot mode; unidentified BIOS version! Please report this to the PCSX2 developers.");

						eeload_exec = g_eeloadExec;
					}

					elf_entry_point = VMManager::Internal::GetCurrentELFEntryPoint();
				}
				else if (cpuRegs.pc == eeload_exec)
				{
					eeloadHook2();
				}
#if defined(NW_EMUJI_BIOS) && NW_EMUJI_BIOS
				else if (emuji_boot && EmujiBios::BootEntryReached())
				{
					VMManager::Internal::EntryPointCompilingOnCPUThread();
					break;
				}
#endif
				else if (cpuRegs.pc == elf_entry_point)
				{
					VMManager::Internal::EntryPointCompilingOnCPUThread();
					break;
				}
			}
		}
		else
		{
			static bool nw_reported_block_runner = false;
			if (!nw_reported_block_runner)
			{
#if defined(NW_NOJIT_INLINE_BLOCK_RUNNER) && NW_NOJIT_INLINE_BLOCK_RUNNER
				Console.WriteLn("@@NW_STATIC_INTERPRETER@@ runner=inline codegen=0");
#else
				Console.WriteLn("@@NW_STATIC_INTERPRETER@@ runner=baseline codegen=0");
#endif
				nw_reported_block_runner = true;
			}
			while (true)
			{
#if defined(NW_NOJIT_EE_PROFILE) && NW_NOJIT_EE_PROFILE
				constexpr NoJITImprovements::ObserveBlock observe = nwObserveEEBlock;
#else
				constexpr NoJITImprovements::ObserveBlock observe = nullptr;
#endif
#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
				(void)observe;
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
				const bool executed = !CHECK_CACHE && !CHECK_EEREC && runCached3(cpuRegs.pc);
#elif defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
				const bool executed = !CHECK_CACHE && !CHECK_EEREC && runCached2Linked(cpuRegs.pc);
#elif defined(NW_NOJIT_EE_CACHED2_LEAN) && NW_NOJIT_EE_CACHED2_LEAN
				const bool executed = !CHECK_CACHE && !CHECK_EEREC && runCached2Lean(cpuRegs.pc);
#else
				const bool executed = !CHECK_CACHE && !CHECK_EEREC && NoJITImprovements::Cached2::Run(cpuRegs.pc, execCachedI);
#endif
#elif defined(NW_NOJIT_INLINE_BLOCK_RUNNER) && NW_NOJIT_INLINE_BLOCK_RUNNER
				const bool executed = NoJITImprovements::ExecuteEEBlockInline(cpuRegs.pc, execCachedI, observe);
#else
				const bool executed = NoJITImprovements::ExecuteEEBlockObserved(cpuRegs.pc, execCachedI, observe);
#endif
				if (!executed)
				{
#if defined(NW_NOJIT_EE_PROFILE) && NW_NOJIT_EE_PROFILE
					nwProfileFallback();
#endif
					execI();
				}
			}
		}
	}
}
static void intStep()
{
	intOwnThread = true;
	// Arm the cancel target: intCancelInstruction (TLB miss / vtlb_Miss path)
	// longjmps to intJmpBuf, which only intExecute used to arm — a cancel
	// during a single Step (debugger stepping, recompiler_tests interp
	// oracle) jumped through an unarmed buffer straight to PC=0. A cancelled
	// instruction has already vectored via cpuException, so returning here
	// with pc on the exception vector is exactly one completed "step".
	if (fastjmp_set(&intJmpBuf) != 0)
	{
		intJmpArmed = false;
		return;
	}
	intJmpArmed = true;
	execI();
	intJmpArmed = false;
}
static void intClear(u32 Addr, u32 Size)
{
	NoJITImprovements::InvalidateEEBlockCache(Addr, Size);
#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
	NoJITImprovements::Cached2::Clear(Addr, Size);
#endif
}
static void intShutdown() {
	NoJITImprovements::ResetEEBlockCache();
#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
	NoJITImprovements::Cached2::Reset();
#endif
}
R5900cpu intCpu =
{
	intReserve,
	intShutdown,
	intReset,
	intStep,
	intExecute,
	intSafeExitExecution,
	intCancelInstruction,
	intClear
};
