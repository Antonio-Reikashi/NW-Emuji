// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
	static void DelayReturn(const Record*, Context*) {}

#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
	static __fi void BranchEventTest(Context* c)
	{
#if defined(NW_NOJIT_EE_REC_EVENTS) && NW_NOJIT_EE_REC_EVENTS
		if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) < 0)
			return;
#endif
		c->refresh_chain = true;
		intBranchEventTest();
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_INLINE_CYCLES) && NW_NOJIT_EE_CACHED3_INLINE_CYCLES
	static __fi void UpdateBranchCycles()
	{
		if (EECycleRate::IsDefault() && EmuConfig.Speedhacks.EECycleSkip == 0)
		{
			const u32 cycles = cpuBlockCycles >> 3;
			cpuRegs.cycle += cycles < 1 ? 1 : cycles;
			cpuBlockCycles &= 7;
		}
		else
			intUpdateCPUCycles();
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_TAKEN_TRIM) && NW_NOJIT_EE_CACHED3_TAKEN_TRIM
	static __fi void FinishBranchRecord(u32 tar)
	{
		if (cpuRegs.branch != 0)
		{
			if (intLastBranchTo == tar && Cpu == &intCpu && EmuConfig.Speedhacks.WaitLoop)
			{
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_TAIL) && NW_NOJIT_EE_CACHED3_BRANCH_TAIL
				if (EECycleRate::IsDefault())
				{
					const u32 cycles = cpuBlockCycles >> 3;
					cpuRegs.cycle += cycles < 1 ? 1 : cycles;
					cpuBlockCycles &= 7;
				}
				else
					intUpdateCPUCycles();
#else
				intUpdateCPUCycles();
#endif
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
			intLastBranchTo = tar;
			cpuRegs.pc = tar;
			cpuRegs.branch = 0;
		}
	}
#define NW_EE3_FINISH_BRANCH(target) FinishBranchRecord(target)
#else
#define NW_EE3_FINISH_BRANCH(target) intFinishBranch(target)
#endif

	enum class BranchOp { J, Jal, Jr, Jalr, Eq, Ne, Le, Gt, Lt, Ge, Cop1F, Cop1T
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
		, Cop0F, Cop0T
#endif
	};

#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
	template <BranchOp op, bool likely = false, bool link = false, bool idle = false, bool DelayNop = false>
#elif defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
	template <BranchOp op, bool likely = false, bool link = false, bool idle = false>
#else
	template <BranchOp op, bool likely = false, bool link = false>
#endif
	static void Branch(const Record* r, Context* c)
	{
		if constexpr (link && op != BranchOp::Jalr)
			cpuRegs.GPR.r[31].UD[0] = r->pc + 8;
		u32 target = r->target;
		if constexpr (op == BranchOp::Jr || op == BranchOp::Jalr)
			target = static_cast<u32>(Gpr(r->gs).UD[0]);
		bool taken = true;
		if constexpr (op == BranchOp::Eq) taken = Gpr(r->gs).SD[0] == Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Ne) taken = Gpr(r->gs).SD[0] != Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Le) taken = Gpr(r->gs).SD[0] <= 0;
		if constexpr (op == BranchOp::Gt) taken = Gpr(r->gs).SD[0] > 0;
		if constexpr (op == BranchOp::Lt) taken = Gpr(r->gs).SD[0] < 0;
		if constexpr (op == BranchOp::Ge) taken = Gpr(r->gs).SD[0] >= 0;
		if constexpr (op == BranchOp::Cop1F) taken = !(fpuRegs.fprc[31] & 0x00800000);
		if constexpr (op == BranchOp::Cop1T) taken = (fpuRegs.fprc[31] & 0x00800000) != 0;
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
		if constexpr (op == BranchOp::Cop0F) taken = R5900::Interpreter::OpcodeImpl::COP0::CPCOND0() == 0;
		if constexpr (op == BranchOp::Cop0T) taken = R5900::Interpreter::OpcodeImpl::COP0::CPCOND0() == 1;
#endif
		if constexpr (op == BranchOp::Jal)
		{
			cpuRegs.GPR.r[31].UD[0] = r->pc + 8;
		}
		if constexpr (op == BranchOp::Jalr && link)
		{
			Gpr(r->gd).UD[0] = r->pc + 8;
		}
		if (taken)
		{
			branch2 = cpuRegs.branch = 1;
			const Record* delay = r + 1;
			Publish(delay, c);
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
			cpuRegs.code = DelayNop ? 0 : delay->raw;
#else
			cpuRegs.code = delay->raw;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
			if constexpr (!DelayNop)
#endif
			{
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
				c->in_delay = true;
#endif
				delay->handler(delay, c);
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
				c->in_delay = false;
#endif
			}
			NW_EE3_FINISH_BRANCH(target);
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
			if constexpr (op == BranchOp::Cop0F || op == BranchOp::Cop0T)
				if (Cpu != &intCpu) [[unlikely]]
					NW_EE3_CHAIN_TAKEN(c);
#endif
#if defined(NW_NOJIT_EE_CACHED3_INLINE_CYCLES) && NW_NOJIT_EE_CACHED3_INLINE_CYCLES
			UpdateBranchCycles();
#else
			intUpdateCPUCycles();
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
			BranchEventTest(c);
#else
			intBranchEventTest();
#endif
#if defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
			if constexpr (idle)
				IdleSkip(r, c);
#endif
			NW_EE3_CHAIN_TAKEN(c);
		}
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne ||
			(likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
			&& op != BranchOp::Cop0F && op != BranchOp::Cop0T
#endif
			))
		{
			if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) >= 0)
			{
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
				BranchEventTest(c);
#else
				intBranchEventTest();
#endif
				return;
			}
		}
		if constexpr (!likely)
		{
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
			const Record* delay = r + 1;
			Publish(delay, c);
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
			if constexpr (!DelayNop)
#endif
			{
				c->in_delay = true;
				delay->handler(delay, c);
				c->in_delay = false;
			}
#else
			++r;
			Publish(r, c);
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
			if constexpr (DelayNop)
				return;
#endif
			[[clang::musttail]] return r->handler(r, c);
#endif
		}
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
#endif
	}

#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
	template <bool DelayNop>
	static Handler ResolveBranchDelay(u32 code)
	{
		switch (code >> 26)
		{
			case 0: switch (code & 63) {
				case 8: return Branch<BranchOp::Jr, false, false, false, DelayNop>;
				case 9: return ((code >> 11) & 31) ? Branch<BranchOp::Jalr, false, true, false, DelayNop> : Branch<BranchOp::Jalr, false, false, false, DelayNop>;
				default: return nullptr;
			}
			case 1: switch ((code >> 16) & 31) {
				case 0: return Branch<BranchOp::Lt, false, false, false, DelayNop>;
				case 1: return Branch<BranchOp::Ge, false, false, false, DelayNop>;
				case 2: return Branch<BranchOp::Lt, true, false, false, DelayNop>;
				case 3: return Branch<BranchOp::Ge, true, false, false, DelayNop>;
				case 16: return Branch<BranchOp::Lt, false, true, false, DelayNop>;
				case 17: return Branch<BranchOp::Ge, false, true, false, DelayNop>;
				case 18: return Branch<BranchOp::Lt, true, true, false, DelayNop>;
				case 19: return Branch<BranchOp::Ge, true, true, false, DelayNop>;
				default: return nullptr;
			}
			case 2: return Branch<BranchOp::J, false, false, false, DelayNop>;
			case 3: return Branch<BranchOp::Jal, false, false, false, DelayNop>;
			case 4: return Branch<BranchOp::Eq, false, false, false, DelayNop>;
			case 5: return Branch<BranchOp::Ne, false, false, false, DelayNop>;
			case 6: return Branch<BranchOp::Le, false, false, false, DelayNop>;
			case 7: return Branch<BranchOp::Gt, false, false, false, DelayNop>;
			case 0x14: return Branch<BranchOp::Eq, true, false, false, DelayNop>;
			case 0x15: return Branch<BranchOp::Ne, true, false, false, DelayNop>;
			case 0x16: return Branch<BranchOp::Le, true, false, false, DelayNop>;
			case 0x17: return Branch<BranchOp::Gt, true, false, false, DelayNop>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return Branch<BranchOp::Cop1F, false, false, false, DelayNop>;
					case 1: return Branch<BranchOp::Cop1T, false, false, false, DelayNop>;
					case 2: return Branch<BranchOp::Cop1F, true, false, false, DelayNop>;
					case 3: return Branch<BranchOp::Cop1T, true, false, false, DelayNop>;
					default: return nullptr;
				}
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
			case 0x10:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 3) {
					case 0: return Branch<BranchOp::Cop0F, false, false, false, DelayNop>;
					case 1: return Branch<BranchOp::Cop0T, false, false, false, DelayNop>;
					case 2: return Branch<BranchOp::Cop0F, true, false, false, DelayNop>;
					default: return Branch<BranchOp::Cop0T, true, false, false, DelayNop>;
				}
#endif
			default: return nullptr;
		}
	}

	static Handler ResolveBranch(u32 code, bool delay_nop = false)
	{
		return delay_nop ? ResolveBranchDelay<true>(code) : ResolveBranchDelay<false>(code);
	}
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
#include "NWEEcached3Fallthru.inl"
#endif
#else
	static Handler ResolveBranch(u32 code)
	{
		switch (code >> 26)
		{
			case 0: switch (code & 63) {
				case 8: return Branch<BranchOp::Jr>;
				case 9: return ((code >> 11) & 31) ? Branch<BranchOp::Jalr, false, true> : Branch<BranchOp::Jalr>;
				default: return nullptr;
			}
			case 1: switch ((code >> 16) & 31) {
				case 0: return Branch<BranchOp::Lt>;
				case 1: return Branch<BranchOp::Ge>;
				case 2: return Branch<BranchOp::Lt, true>;
				case 3: return Branch<BranchOp::Ge, true>;
				case 16: return Branch<BranchOp::Lt, false, true>;
				case 17: return Branch<BranchOp::Ge, false, true>;
				case 18: return Branch<BranchOp::Lt, true, true>;
				case 19: return Branch<BranchOp::Ge, true, true>;
				default: return nullptr;
			}
			case 2: return Branch<BranchOp::J>;
			case 3: return Branch<BranchOp::Jal>;
			case 4: return Branch<BranchOp::Eq>;
			case 5: return Branch<BranchOp::Ne>;
			case 6: return Branch<BranchOp::Le>;
			case 7: return Branch<BranchOp::Gt>;
			case 0x14: return Branch<BranchOp::Eq, true>;
			case 0x15: return Branch<BranchOp::Ne, true>;
			case 0x16: return Branch<BranchOp::Le, true>;
			case 0x17: return Branch<BranchOp::Gt, true>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return Branch<BranchOp::Cop1F>;
					case 1: return Branch<BranchOp::Cop1T>;
					case 2: return Branch<BranchOp::Cop1F, true>;
					case 3: return Branch<BranchOp::Cop1T, true>;
					default: return nullptr;
				}
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
			case 0x10:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 3) {
					case 0: return Branch<BranchOp::Cop0F>;
					case 1: return Branch<BranchOp::Cop0T>;
					case 2: return Branch<BranchOp::Cop0F, true>;
					default: return Branch<BranchOp::Cop0T, true>;
				}
#endif
			default: return nullptr;
		}
	}

#endif

	bool IsBranchRecord(u32 code)
	{
		if (EmuConfig.Gamefixes.GoemonTlbHack &&
			((code >> 26) == 3 || ((code >> 26) == 0 && (code & 63) == 8)))
			return false;
		return ResolveBranch(code) != nullptr;
	}
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU

	bool IsFallthroughBranch(u32 code, u32 delay)
	{
		if (!ResolveBranchMid(code, false) || !IsBranchRecord(code))
			return false;
		if (s16(code & 0xffff) < 0)
			return false;
		if ((delay >> 26) == 0x10)
			return false;
		if ((delay >> 26) == 0x12 && ((delay >> 21) & 31) == 8)
			return false;
		return IsLikelyBranch(code) || InertDelay(delay);
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
#if !(defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3) || !(defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC) || \
	!(defined(NW_NOJIT_EE_CACHED3_INLINE_CYCLES) && NW_NOJIT_EE_CACHED3_INLINE_CYCLES)
#error "NW_NOJIT_EE_CACHED3_LOOPSKIP requires CACHED3 BATCH3, SUCC and INLINE_CYCLES"
#endif
	template <BranchOp op, bool likely, bool DelayNop>
	static void BranchLoop(const Record* r, Context* c)
	{
		const u32 target = r->target;
		bool taken = true;
		if constexpr (op == BranchOp::Eq) taken = Gpr(r->gs).SD[0] == Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Ne) taken = Gpr(r->gs).SD[0] != Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Le) taken = Gpr(r->gs).SD[0] <= 0;
		if constexpr (op == BranchOp::Gt) taken = Gpr(r->gs).SD[0] > 0;
		if constexpr (op == BranchOp::Lt) taken = Gpr(r->gs).SD[0] < 0;
		if constexpr (op == BranchOp::Ge) taken = Gpr(r->gs).SD[0] >= 0;
		if constexpr (op == BranchOp::Cop1F) taken = !(fpuRegs.fprc[31] & 0x00800000);
		if constexpr (op == BranchOp::Cop1T) taken = (fpuRegs.fprc[31] & 0x00800000) != 0;
		if (taken)
		{
			branch2 = cpuRegs.branch = 1;
			const Record* delay = r + 1;
			Publish(delay, c);
			cpuRegs.code = DelayNop ? 0 : delay->raw;
			if constexpr (!DelayNop)
			{
				c->in_delay = true;
				delay->handler(delay, c);
				c->in_delay = false;
			}
			const bool again = intLastBranchTo == target;
			if (cpuRegs.branch && !c->Irregular() && !(again && LeanRests(r, target, DelayNop))) [[likely]]
			{
				cpuRegs.branch = 0;
				const u32 word = cpuRegs.code;
				const bool due = LeanSettle(delay, c, target, again);
				c->charged = delay->cycles;
				LeanPosition(target, word);
				if (!due) [[likely]]
				{
					LoopTaken(r, c);
					NW_EE3_ENTER(0, target);
					NW_EE3_CHAIN_TAKEN(c);
				}
				BranchEventTest(c);
				LoopTaken(r, c);
				NW_EE3_CHAIN_TAKEN(c);
			}
			NW_EE3_FINISH_BRANCH(target);
			UpdateBranchCycles();
			BranchEventTest(c);
			LoopTaken(r, c);
			NW_EE3_CHAIN_TAKEN(c);
		}
		LoopBreak();
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne || (likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
		{
			if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) >= 0)
			{
				BranchEventTest(c);
				return;
			}
		}
		if constexpr (!likely)
		{
			const Record* delay = r + 1;
			Publish(delay, c);
			if constexpr (!DelayNop)
			{
				c->in_delay = true;
				delay->handler(delay, c);
				c->in_delay = false;
			}
		}
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	template <BranchOp op, bool likely, bool DelayNop>
	static void BranchLoopNest(const Record* r, Context* c)
	{
		const u32 target = r->target;
		bool taken = true;
		if constexpr (op == BranchOp::Eq) taken = Gpr(r->gs).SD[0] == Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Ne) taken = Gpr(r->gs).SD[0] != Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Le) taken = Gpr(r->gs).SD[0] <= 0;
		if constexpr (op == BranchOp::Gt) taken = Gpr(r->gs).SD[0] > 0;
		if constexpr (op == BranchOp::Lt) taken = Gpr(r->gs).SD[0] < 0;
		if constexpr (op == BranchOp::Ge) taken = Gpr(r->gs).SD[0] >= 0;
		if constexpr (op == BranchOp::Cop1F) taken = !(fpuRegs.fprc[31] & 0x00800000);
		if constexpr (op == BranchOp::Cop1T) taken = (fpuRegs.fprc[31] & 0x00800000) != 0;
		if (taken)
		{
			branch2 = cpuRegs.branch = 1;
			const Record* delay = r + 1;
			Publish(delay, c);
			cpuRegs.code = DelayNop ? 0 : delay->raw;
			if constexpr (!DelayNop)
			{
				c->in_delay = true;
				delay->handler(delay, c);
				c->in_delay = false;
			}
			NW_EE3_LOOP_CHARGE_NOTE();
			const bool again = intLastBranchTo == target;
			if (cpuRegs.branch && !c->Irregular() && !(again && LeanRests(r, target, DelayNop))) [[likely]]
			{
				cpuRegs.branch = 0;
				const u32 word = cpuRegs.code;
				const bool due = LeanSettle(delay, c, target, again);
				c->charged = delay->cycles;
				LeanPosition(target, word);
				NW_EE3_LOOP_CHARGE_SET();
				if (!due) [[likely]]
				{
					LoopTakenNest(r, c);
					NW_EE3_ENTER(0, target);
					NW_EE3_CHAIN_TAKEN(c);
				}
				BranchEventTest(c);
				LoopTakenNest(r, c);
				NW_EE3_CHAIN_TAKEN(c);
			}
			NW_EE3_FINISH_BRANCH(target);
			UpdateBranchCycles();
			NW_EE3_LOOP_CHARGE_SET();
			BranchEventTest(c);
			LoopTakenNest(r, c);
			NW_EE3_CHAIN_TAKEN(c);
		}
		LoopContinue(r, c);
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne || (likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
		{
			if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) >= 0)
			{
				BranchEventTest(c);
				return;
			}
		}
		if constexpr (!likely)
		{
			const Record* delay = r + 1;
			Publish(delay, c);
			if constexpr (!DelayNop)
			{
				c->in_delay = true;
				delay->handler(delay, c);
				c->in_delay = false;
			}
		}
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}
#endif

#if defined(NW_EE3_LOOP_SPIN)
	template <BranchOp op>
	static void BranchSpin(const Record* r, Context* c)
	{
		bool taken = true;
		if constexpr (op == BranchOp::Eq) taken = Gpr(r->gs).SD[0] == Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Ne) taken = Gpr(r->gs).SD[0] != Gpr(r->gt).SD[0];
		if constexpr (op == BranchOp::Le) taken = Gpr(r->gs).SD[0] <= 0;
		if constexpr (op == BranchOp::Gt) taken = Gpr(r->gs).SD[0] > 0;
		if constexpr (op == BranchOp::Lt) taken = Gpr(r->gs).SD[0] < 0;
		if constexpr (op == BranchOp::Ge) taken = Gpr(r->gs).SD[0] >= 0;
		if constexpr (op == BranchOp::Cop1F) taken = !(fpuRegs.fprc[31] & 0x00800000);
		if constexpr (op == BranchOp::Cop1T) taken = (fpuRegs.fprc[31] & 0x00800000) != 0;
		if (!taken)
			[[clang::musttail]] return BranchLoop<op, false, true>(r, c);
		const u32 target = r->target;
		branch2 = cpuRegs.branch = 1;
		Publish(r + 1, c);
		cpuRegs.code = 0;
		NW_EE3_FINISH_BRANCH(target);
		UpdateBranchCycles();
		BranchEventTest(c);
		if (!LoopSpin(r, c))
			LoopTaken(r, c);
		NW_EE3_CHAIN_TAKEN(c);
	}

	static Handler ResolveSpinBranch(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchSpin<BranchOp::Lt>;
				case 1: return BranchSpin<BranchOp::Ge>;
				default: return nullptr;
			}
			case 2: return BranchSpin<BranchOp::J>;
			case 4: return BranchSpin<BranchOp::Eq>;
			case 5: return BranchSpin<BranchOp::Ne>;
			case 6: return BranchSpin<BranchOp::Le>;
			case 7: return BranchSpin<BranchOp::Gt>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchSpin<BranchOp::Cop1F>;
					case 1: return BranchSpin<BranchOp::Cop1T>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	template <BranchOp op, bool DelayNop>
	static void BranchTransfer(const Record* r, Context* c)
	{
		static_assert(op == BranchOp::Jal || op == BranchOp::Jr);
		u32 target = r->target;
		if constexpr (op == BranchOp::Jr)
			target = static_cast<u32>(Gpr(r->gs).UD[0]);
		if constexpr (op == BranchOp::Jal)
			cpuRegs.GPR.r[31].UD[0] = r->pc + 8;
		branch2 = cpuRegs.branch = 1;
		const Record* delay = r + 1;
		Publish(delay, c);
		cpuRegs.code = DelayNop ? 0 : delay->raw;
		if constexpr (!DelayNop)
		{
			c->in_delay = true;
			delay->handler(delay, c);
			c->in_delay = false;
		}
		NW_EE3_LOOP_CHARGE_NOTE();
		NW_EE3_FINISH_BRANCH(target);
		UpdateBranchCycles();
		NW_EE3_LOOP_CHARGE_SET();
		BranchEventTest(c);
		LoopTransferTo(target, c);
		NW_EE3_CHAIN_TAKEN(c);
	}

#endif

	template <bool DelayNop>
	static Handler ResolveLoopBranchDelay(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchLoop<BranchOp::Lt, false, DelayNop>;
				case 1: return BranchLoop<BranchOp::Ge, false, DelayNop>;
				case 2: return BranchLoop<BranchOp::Lt, true, DelayNop>;
				case 3: return BranchLoop<BranchOp::Ge, true, DelayNop>;
				default: return nullptr;
			}
			case 2: return BranchLoop<BranchOp::J, false, DelayNop>;
			case 4: return BranchLoop<BranchOp::Eq, false, DelayNop>;
			case 5: return BranchLoop<BranchOp::Ne, false, DelayNop>;
			case 6: return BranchLoop<BranchOp::Le, false, DelayNop>;
			case 7: return BranchLoop<BranchOp::Gt, false, DelayNop>;
			case 0x14: return BranchLoop<BranchOp::Eq, true, DelayNop>;
			case 0x15: return BranchLoop<BranchOp::Ne, true, DelayNop>;
			case 0x16: return BranchLoop<BranchOp::Le, true, DelayNop>;
			case 0x17: return BranchLoop<BranchOp::Gt, true, DelayNop>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchLoop<BranchOp::Cop1F, false, DelayNop>;
					case 1: return BranchLoop<BranchOp::Cop1T, false, DelayNop>;
					case 2: return BranchLoop<BranchOp::Cop1F, true, DelayNop>;
					case 3: return BranchLoop<BranchOp::Cop1T, true, DelayNop>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	template <bool DelayNop>
	static Handler ResolveLoopBranchNestDelay(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchLoopNest<BranchOp::Lt, false, DelayNop>;
				case 1: return BranchLoopNest<BranchOp::Ge, false, DelayNop>;
				case 2: return BranchLoopNest<BranchOp::Lt, true, DelayNop>;
				case 3: return BranchLoopNest<BranchOp::Ge, true, DelayNop>;
				default: return nullptr;
			}
			case 2: return BranchLoopNest<BranchOp::J, false, DelayNop>;
			case 4: return BranchLoopNest<BranchOp::Eq, false, DelayNop>;
			case 5: return BranchLoopNest<BranchOp::Ne, false, DelayNop>;
			case 6: return BranchLoopNest<BranchOp::Le, false, DelayNop>;
			case 7: return BranchLoopNest<BranchOp::Gt, false, DelayNop>;
			case 0x14: return BranchLoopNest<BranchOp::Eq, true, DelayNop>;
			case 0x15: return BranchLoopNest<BranchOp::Ne, true, DelayNop>;
			case 0x16: return BranchLoopNest<BranchOp::Le, true, DelayNop>;
			case 0x17: return BranchLoopNest<BranchOp::Gt, true, DelayNop>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchLoopNest<BranchOp::Cop1F, false, DelayNop>;
					case 1: return BranchLoopNest<BranchOp::Cop1T, false, DelayNop>;
					case 2: return BranchLoopNest<BranchOp::Cop1F, true, DelayNop>;
					case 3: return BranchLoopNest<BranchOp::Cop1T, true, DelayNop>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
	template <bool DelayNop>
	static Handler ResolveLoopBranchMidDelay(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchMidLoop<BranchOp::Lt, false, DelayNop>;
				case 1: return BranchMidLoop<BranchOp::Ge, false, DelayNop>;
				case 2: return BranchMidLoop<BranchOp::Lt, true, DelayNop>;
				case 3: return BranchMidLoop<BranchOp::Ge, true, DelayNop>;
				default: return nullptr;
			}
			case 4: return BranchMidLoop<BranchOp::Eq, false, DelayNop>;
			case 5: return BranchMidLoop<BranchOp::Ne, false, DelayNop>;
			case 6: return BranchMidLoop<BranchOp::Le, false, DelayNop>;
			case 7: return BranchMidLoop<BranchOp::Gt, false, DelayNop>;
			case 0x14: return BranchMidLoop<BranchOp::Eq, true, DelayNop>;
			case 0x15: return BranchMidLoop<BranchOp::Ne, true, DelayNop>;
			case 0x16: return BranchMidLoop<BranchOp::Le, true, DelayNop>;
			case 0x17: return BranchMidLoop<BranchOp::Gt, true, DelayNop>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchMidLoop<BranchOp::Cop1F, false, DelayNop>;
					case 1: return BranchMidLoop<BranchOp::Cop1T, false, DelayNop>;
					case 2: return BranchMidLoop<BranchOp::Cop1F, true, DelayNop>;
					case 3: return BranchMidLoop<BranchOp::Cop1T, true, DelayNop>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	template <bool DelayNop>
	static Handler ResolveLoopBranchMidNestDelay(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchMidLoopNest<BranchOp::Lt, false, DelayNop>;
				case 1: return BranchMidLoopNest<BranchOp::Ge, false, DelayNop>;
				case 2: return BranchMidLoopNest<BranchOp::Lt, true, DelayNop>;
				case 3: return BranchMidLoopNest<BranchOp::Ge, true, DelayNop>;
				default: return nullptr;
			}
			case 4: return BranchMidLoopNest<BranchOp::Eq, false, DelayNop>;
			case 5: return BranchMidLoopNest<BranchOp::Ne, false, DelayNop>;
			case 6: return BranchMidLoopNest<BranchOp::Le, false, DelayNop>;
			case 7: return BranchMidLoopNest<BranchOp::Gt, false, DelayNop>;
			case 0x14: return BranchMidLoopNest<BranchOp::Eq, true, DelayNop>;
			case 0x15: return BranchMidLoopNest<BranchOp::Ne, true, DelayNop>;
			case 0x16: return BranchMidLoopNest<BranchOp::Le, true, DelayNop>;
			case 0x17: return BranchMidLoopNest<BranchOp::Gt, true, DelayNop>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchMidLoopNest<BranchOp::Cop1F, false, DelayNop>;
					case 1: return BranchMidLoopNest<BranchOp::Cop1T, false, DelayNop>;
					case 2: return BranchMidLoopNest<BranchOp::Cop1F, true, DelayNop>;
					case 3: return BranchMidLoopNest<BranchOp::Cop1T, true, DelayNop>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}
#endif
#endif

	static bool LoopSkipPurePrefix(const Block& b, u32 last)
	{
		for (u32 i = 0; i <= last; ++i)
		{
			const u32 code = b.code[i];
			const Handler h = b.records[i].handler;
			if (h == Generic || h == GenericLean<0> || h == GenericLean<IS_STORE> || h == GenericLean<IS_BRANCH>)
				return false;
			u32 reads, writes, target;
			if (NWEEIdle::DecodeBranch(code, b.records[i].pc, reads, target))
				continue;
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
			if (LoopSkipQuietWord(code))
				continue;
#endif
			if (NWEEIdle::Decode(code, reads, writes) > NWEEIdle::OpLoad)
				return false;
		}
		return true;
	}

	static constexpr u32 LOOPSKIP_SPAN = 64;
	static bool LoopSkipWord(u32 a, u32& w)
	{
		using namespace vtlb_private;
		const auto vmv = vtlbdata.vmap[a >> VTLB_PAGE_BITS];
		if (vmv.isHandler(a))
			return false;
		std::memcpy(&w, reinterpret_cast<const void*>(vmv.assumePtr(a)), sizeof(w));
		return true;
	}
	static bool LoopSkipPureWord(u32 w)
	{
		u32 reads, writes;
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
		if (LoopSkipQuietWord(w))
			return true;
#endif
		return NWEEIdle::Decode(w, reads, writes) <= NWEEIdle::OpLoad;
	}
	static bool LoopSkipPurePath(u32 from, u32 goal, u32 lo)
	{
		u64 seen = 0;
		u32 stack[16], sp = 0;
		stack[sp++] = from;
		while (sp)
		{
			u32 a = stack[--sp];
			for (;;)
			{
				if (a == goal)
					return true;
				if (a < lo || a - lo >= 4 * LOOPSKIP_SPAN || (a & 3))
					break;
				const u64 bit = u64(1) << ((a - lo) >> 2);
				if (seen & bit)
					break;
				seen |= bit;
				u32 w, reads, target;
				if (!LoopSkipWord(a, w))
					return false;
				if (NWEEIdle::DecodeBranch(w, a, reads, target))
				{
					u32 d;
					if (!LoopSkipWord(a + 4, d) || NWEEIdle::DecodeBranch(d, a + 4, reads, target) || !LoopSkipPureWord(d))
						break;
					NWEEIdle::DecodeBranch(w, a, reads, target);
					if ((w >> 26) != 2 && sp < 16)
						stack[sp++] = a + 8;
					a = target;
					continue;
				}
				if (!LoopSkipPureWord(w))
					break;
				a += 4;
			}
		}
		return false;
	}
	static bool LoopSkipInShortLoop(u32 block_pc, u32 branch_pc, u32 target)
	{
		if (target <= branch_pc)
		{
			if (branch_pc - target > 4 * LOOPSKIP_SPAN)
				return false;
			return target == block_pc || LoopSkipPurePath(target, block_pc, target);
		}
		const u32 lo = block_pc >= 4 * (LOOPSKIP_SPAN / 2) ? block_pc - 4 * (LOOPSKIP_SPAN / 2) : 0;
		for (u32 a = target, n = 0; n < LOOPSKIP_SPAN; a += 4, ++n)
		{
			u32 w, reads, t;
			if (!LoopSkipWord(a, w))
				return false;
			if (NWEEIdle::DecodeBranch(w, a, reads, t) && t <= block_pc && t >= lo &&
				LoopSkipPurePath(target, a, lo) && (t == block_pc || LoopSkipPurePath(t, block_pc, lo)))
				return true;
		}
		return false;
	}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	static bool LoopNestPureWord(u32 w)
	{
		return LoopSkipPureWord(w) || MmiPure(w);
	}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
	static bool IsSilentStore(Handler h);
#endif
	static bool LoopNestPurePrefix(const Block& b, u32 last, u32 bi)
	{
		for (u32 i = 0; i <= last; ++i)
		{
			if (i == bi)
				continue;
			const u32 code = b.code[i];
			const Handler h = b.records[i].handler;
			if (h == Generic || h == GenericLean<0> || h == GenericLean<IS_STORE> || h == GenericLean<IS_BRANCH>)
				return false;
			u32 reads, target;
			if (NWEEIdle::DecodeBranch(code, b.records[i].pc, reads, target))
				continue;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
			if (IsSilentStore(h))
				continue;
#endif
			if (!LoopNestPureWord(code))
				return false;
		}
		return true;
	}

	static bool LoopNestLeaf(u32 a)
	{
		for (u32 n = 0; n < 16; ++n, a += 4)
		{
			u32 w, reads, writes, target;
			if (!LoopSkipWord(a, w))
				return false;
			const bool ret = w == 0x03e00008u;
			if (ret)
			{
				a += 4;
				if (!LoopSkipWord(a, w))
					return false;
			}
			if (NWEEIdle::DecodeBranch(w, a, reads, target) || !LoopNestPureWord(w))
				return false;
			NWEEIdle::Decode(w, reads, writes);
			if (((writes >> 31) & 1u) || (MmiPure(w) && ((w >> 11) & 31) == 31))
				return false;
			if (ret)
				return true;
		}
		return false;
	}

	struct LoopNestRange { u32 lo = 0, hi = 0; };
	static LoopNestRange s_nest_range[64];
	static u32 s_nest_range_next = 0;
	static u64 s_nest_pages[4];
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
	static constexpr u32 NEST_WORDS = Ps2MemSize::MainRam / 4;
	static u8 s_nest_marks[NEST_WORDS / 4];
	static __fi u32 LoopNestMark(u32 pc)
	{
		const u32 w = (pc & 0x1fffffffu) >> 2;
		return w < NEST_WORDS ? (s_nest_marks[w >> 2] >> ((w & 3) * 2)) & 3u : 0u;
	}
	static bool LoopNestInRange(u32 pc) { return LoopNestMark(pc) != 0; }
	static u8 s_nest_demoted[NEST_WORDS / 8];
	static bool LoopNestDemoted(u32 lo, u32 hi)
	{
		for (u32 pc = lo; pc < hi; pc += 4)
		{
			const u32 w = (pc & 0x1fffffffu) >> 2;
			if (w < NEST_WORDS && ((s_nest_demoted[w >> 3] >> (w & 7)) & 1u))
				return true;
		}
		return false;
	}
	static bool LoopNestMarkRange(u32 lo, u32 hi, u32 kind)
	{
		if (LoopNestDemoted(lo, hi))
			return false;
		bool changed = false;
		for (u32 pc = lo; pc < hi; pc += 4)
		{
			const u32 w = (pc & 0x1fffffffu) >> 2;
			if (w >= NEST_WORDS)
				return changed;
			u8& m = s_nest_marks[w >> 2];
			const u8 bit = static_cast<u8>(kind << ((w & 3) * 2));
			changed |= !(m & bit);
			m |= bit;
		}
		return changed;
	}
#else
	static bool LoopNestInRange(u32 pc)
	{
		if (!((s_nest_pages[(pc >> 18) & 3] >> ((pc >> 12) & 63)) & 1u))
			return false;
		for (const LoopNestRange& n : s_nest_range)
			if (pc - n.lo < n.hi - n.lo)
				return true;
		return false;
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
	static bool LoopNestInCallee(u32 pc) { return (LoopNestMark(pc) & 2u) != 0; }

	static bool LoopNestCallee(u32 entry, u32& hi)
	{
		u64 seen = 0;
		u32 stack[16], sp = 0;
		stack[sp++] = entry;
		hi = entry;
		bool found = false;
		while (sp)
		{
			u32 a = stack[--sp];
			for (;;)
			{
				if (a < entry || a - entry >= 4 * LOOPSKIP_SPAN || (a & 3))
					break;
				const u64 bit = u64(1) << ((a - entry) >> 2);
				if (seen & bit)
					break;
				seen |= bit;
				u32 w, reads, target, d;
				if (!LoopSkipWord(a, w))
					return false;
				if (a + 8 > hi)
					hi = a + 8;
				if (w == 0x03e00008u)
				{
					if (LoopSkipWord(a + 4, d) && !NWEEIdle::DecodeBranch(d, a + 4, reads, target) && LoopNestPureWord(d))
						found = true;
					break;
				}
				const u32 major = w >> 26;
				const bool frame_store = ((w >> 21) & 31) == 29 &&
					(major == 0x28 || major == 0x29 || major == 0x2b || major == 0x3f || major == 0x1f);
				if (NWEEIdle::DecodeBranch(w, a, reads, target))
				{
					if (!LoopSkipWord(a + 4, d) || NWEEIdle::DecodeBranch(d, a + 4, reads, target) || !LoopNestPureWord(d))
						break;
					NWEEIdle::DecodeBranch(w, a, reads, target);
					if ((w >> 26) != 2 && sp < 16)
						stack[sp++] = a + 8;
					a = target;
					continue;
				}
				if (!frame_store && !LoopNestPureWord(w))
					break;
				a += 4;
			}
		}
		return found;
	}
	static bool LoopNestCallTarget(u32 a)
	{
		u32 hi;
		return LoopNestLeaf(a) || LoopNestCallee(a, hi);
	}
	static void BindSilentStores(Block& b, u32 count);
#endif

	static bool s_nest_call = false;
	static u32 s_nest_leaf[64];

	static bool LoopNestPurePath(u32 from, u32 goal, u32 lo)
	{
		u64 seen = 0;
		u32 stack[16], sp = 0;
		stack[sp++] = from;
		while (sp)
		{
			u32 a = stack[--sp];
			for (;;)
			{
				if (a == goal)
					return true;
				if (a < lo || a - lo >= 4 * LOOPSKIP_SPAN || (a & 3))
					break;
				const u64 bit = u64(1) << ((a - lo) >> 2);
				if (seen & bit)
					break;
				seen |= bit;
				u32 w, reads, target;
				if (!LoopSkipWord(a, w))
					return false;
				if ((w >> 26) == 3)
				{
					u32 d;
					const u32 callee = ((a + 4) & 0xf0000000u) | ((w & 0x03ffffffu) << 2);
					if (!LoopSkipWord(a + 4, d) || NWEEIdle::DecodeBranch(d, a + 4, reads, target) || !LoopNestPureWord(d) ||
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
						!LoopNestCallTarget(callee))
#else
						!LoopNestLeaf(callee))
#endif
						break;
					s_nest_call = true;
					a += 8;
					continue;
				}
				if (NWEEIdle::DecodeBranch(w, a, reads, target))
				{
					u32 d;
					if (!LoopSkipWord(a + 4, d) || NWEEIdle::DecodeBranch(d, a + 4, reads, target) || !LoopNestPureWord(d))
						break;
					NWEEIdle::DecodeBranch(w, a, reads, target);
					if ((w >> 26) != 2 && sp < 16)
						stack[sp++] = a + 8;
					a = target;
					continue;
				}
				if (!LoopNestPureWord(w))
					break;
				a += 4;
			}
		}
		return false;
	}

	static bool LoopNestInLoop(u32 block_pc, u32 branch_pc, u32 target)
	{
		if (target <= branch_pc)
		{
			if (branch_pc - target > 4 * LOOPSKIP_SPAN)
				return false;
			return target == block_pc || LoopNestPurePath(target, block_pc, target);
		}
		const u32 lo = block_pc >= 4 * (LOOPSKIP_SPAN / 2) ? block_pc - 4 * (LOOPSKIP_SPAN / 2) : 0;
		for (const u32 from : {target, branch_pc + 8})
		{
			for (u32 a = from, n = 0; n < LOOPSKIP_SPAN; a += 4, ++n)
			{
				u32 w, reads, t;
				if (!LoopSkipWord(a, w))
					break;
				if (!NWEEIdle::DecodeBranch(w, a, reads, t) || t > block_pc || t < lo)
					continue;
				s_nest_call = false;
				if (LoopNestPurePath(from, a, lo) && (t == block_pc || LoopNestPurePath(t, block_pc, lo)) &&
					(from == target || s_nest_call))
					return true;
			}
		}
		return false;
	}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
	struct LoopNestLoop { u32 head = 0, hi = 0, callee_lo = 0, callee_hi = 0, passes = 0; };
	static LoopNestLoop s_nest_loops[64];
	static constexpr u32 NEST_PASSES = 1024;
	static void LoopNestUnmark(u32 lo, u32 hi)
	{
		for (u32 pc = lo; pc < hi; pc += 4)
		{
			const u32 w = (pc & 0x1fffffffu) >> 2;
			if (w >= NEST_WORDS)
				break;
			s_nest_marks[w >> 2] &= static_cast<u8>(~(3u << ((w & 3) * 2)));
			s_nest_demoted[w >> 3] |= static_cast<u8>(1u << (w & 7));
		}
		NoJITImprovements::Cached2::Clear(lo, (hi - lo) / 4);
	}
	static void LoopNestPassed(u32 head, bool skipped)
	{
		LoopNestLoop& l = s_nest_loops[(head >> 2) & 63];
		if (l.head != head)
			return;
		if (skipped)
		{
			l.passes = 0;
			return;
		}
		if (++l.passes < NEST_PASSES)
			return;
		LoopNestUnmark(l.head, l.hi);
		if (l.callee_hi)
			LoopNestUnmark(l.callee_lo, l.callee_hi);
		l = {};
	}
#endif

	static bool LoopNestCallLoop(const Block& b, u32 bi)
	{
		const u32 block_pc = b.records[0].pc, ret = b.records[bi].pc + 8;
		const u32 lo = block_pc >= 4 * (LOOPSKIP_SPAN / 2) ? block_pc - 4 * (LOOPSKIP_SPAN / 2) : 0;
		for (u32 a = ret, n = 0; n < LOOPSKIP_SPAN; a += 4, ++n)
		{
			u32 w, reads, t;
			if (!LoopSkipWord(a, w))
				return false;
			if (!NWEEIdle::DecodeBranch(w, a, reads, t) || t > block_pc || t < lo)
				continue;
			if (!LoopNestPurePath(ret, a, lo) || (t != block_pc && !LoopNestPurePath(t, block_pc, lo)))
				continue;
			const u32 hi = a + 8;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
			if (LoopNestDemoted(t, hi))
				return false;
			if (LoopNestMarkRange(t, hi, 1))
				NoJITImprovements::Cached2::Clear(t, (hi - t) / 4);
			LoopNestLoop& l = s_nest_loops[(t >> 2) & 63];
			if (l.head != t)
				l = LoopNestLoop{t, hi};
			return true;
#endif
			for (const LoopNestRange& r : s_nest_range)
				if (r.lo == t && r.hi == hi)
					return true;
			s_nest_range[s_nest_range_next++ & 63] = LoopNestRange{t, hi};
			for (const u32 e : {t, hi - 4})
				s_nest_pages[(e >> 18) & 3] |= u64(1) << ((e >> 12) & 63);
			NoJITImprovements::Cached2::Clear(t, (hi - t) / 4);
			return true;
		}
		return false;
	}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
	static void LoopNestAddCallee(u32 lo, u32 hi)
	{
		if (LoopNestMarkRange(lo, hi, 2))
			NoJITImprovements::Cached2::Clear(lo, (hi - lo) / 4);
	}

#endif

	static void BindLoopNestTerminal(Block& b, u32 count)
	{
		if (count < 2)
			return;
		const u32 bi = count - 2;
		const u32 code = b.code[bi];
		const bool nop = b.code[bi + 1] == 0;
		Record& br = b.records[bi];
		if (br.handler == ResolveBranch(code, nop) && LoopNestPurePrefix(b, bi + 1, bi))
		{
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
			u32 callee_hi = 0;
			const bool callee = (code >> 26) == 3 && !LoopNestLeaf(br.target) && LoopNestCallee(br.target, callee_hi);
			if ((code >> 26) == 3 && (callee || LoopNestLeaf(br.target)) && LoopNestCallLoop(b, bi))
#else
			if ((code >> 26) == 3 && LoopNestLeaf(br.target) && LoopNestCallLoop(b, bi))
#endif
			{
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
				if (callee)
				{
					LoopNestAddCallee(br.target, callee_hi);
					for (LoopNestLoop& l : s_nest_loops)
						if (l.head && b.records[0].pc - l.head < l.hi - l.head)
						{
							l.callee_lo = br.target;
							l.callee_hi = callee_hi;
						}
				}
#endif
				br.handler = nop ? BranchTransfer<BranchOp::Jal, true> : BranchTransfer<BranchOp::Jal, false>;
				if (s_nest_leaf[(br.target >> 2) & 63] != br.target)
				{
					s_nest_leaf[(br.target >> 2) & 63] = br.target;
					NoJITImprovements::Cached2::Clear(br.target, 1);
				}
			}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
			else if (code == 0x03e00008u && count <= 8 && (s_nest_leaf[(b.records[0].pc >> 2) & 63] == b.records[0].pc ||
				LoopNestInCallee(b.records[0].pc)))
#else
			else if (code == 0x03e00008u && count <= 8 && s_nest_leaf[(b.records[0].pc >> 2) & 63] == b.records[0].pc)
#endif
				br.handler = nop ? BranchTransfer<BranchOp::Jr, true> : BranchTransfer<BranchOp::Jr, false>;
		}
		const Handler th = br.handler;
		bool next_tracked = th != ResolveBranch(code, nop) && ResolveLoopBranchDelay<true>(code) &&
			(th == ResolveLoopBranchDelay<true>(code) || th == ResolveLoopBranchDelay<false>(code) ||
			th == ResolveLoopBranchNestDelay<true>(code) || th == ResolveLoopBranchNestDelay<false>(code)
#if defined(NW_EE3_LOOP_SPIN)
			|| th == ResolveSpinBranch(code)
#endif
			);
		next_tracked = next_tracked || th == BranchTransfer<BranchOp::Jal, true> || th == BranchTransfer<BranchOp::Jal, false> ||
			th == BranchTransfer<BranchOp::Jr, true> || th == BranchTransfer<BranchOp::Jr, false>;
		for (u32 i = bi; i-- > 0;)
		{
			const u32 mcode = b.code[i];
			const bool mnop = b.code[i + 1] == 0;
			if (!ResolveBranchMid(mcode, mnop))
				continue;
			const Handler mid = mnop ? ResolveLoopBranchMidDelay<true>(mcode) : ResolveLoopBranchMidDelay<false>(mcode);
			const Handler nest = mnop ? ResolveLoopBranchMidNestDelay<true>(mcode) : ResolveLoopBranchMidNestDelay<false>(mcode);
			if (b.records[i].handler != mid && b.records[i].handler != nest)
			{
				next_tracked = false;
				continue;
			}
			if (b.records[i].handler == nest)
				b.records[i].delay_op = next_tracked;
			next_tracked = true;
		}
	}
#endif

	static void BindLoopSkip(Block& b, u32 count)
	{
		if (!s_lp_enabled)
			return;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
		bool silent_bound = false;
#endif
		for (u32 i = 0; i + 1 < count; ++i)
		{
			const u32 code = b.code[i];
			u32 reads, target;
			if (!NWEEIdle::DecodeBranch(code, b.records[i].pc, reads, target))
				continue;
			const bool nop = b.code[i + 1] == 0;
			Handler tracked = nullptr;
			if (b.records[i].handler == ResolveBranch(code, nop))
			{
				tracked = nop ? ResolveLoopBranchDelay<true>(code) : ResolveLoopBranchDelay<false>(code);
#if defined(NW_EE3_LOOP_SPIN)
				if (tracked && nop && LoopSpinShape(b, count, i))
					if (const Handler spin = ResolveSpinBranch(code))
						tracked = spin;
#endif
			}
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			else if (b.records[i].handler == ResolveBranchMid(code, nop))
				tracked = nop ? ResolveLoopBranchMidDelay<true>(code) : ResolveLoopBranchMidDelay<false>(code);
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
			if (LoopNestInRange(b.records[i].pc))
			{
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
				if (!silent_bound)
				{
					BindSilentStores(b, count);
					silent_bound = true;
				}
				const bool any_path = LoopNestInCallee(b.records[i].pc);
#else
				constexpr bool any_path = false;
#endif
				if (tracked && tracked == (nop ? ResolveLoopBranchDelay<true>(code) : ResolveLoopBranchDelay<false>(code)))
					tracked = nop ? ResolveLoopBranchNestDelay<true>(code) : ResolveLoopBranchNestDelay<false>(code);
				else if (tracked && tracked == (nop ? ResolveLoopBranchMidDelay<true>(code) : ResolveLoopBranchMidDelay<false>(code)))
					tracked = nop ? ResolveLoopBranchMidNestDelay<true>(code) : ResolveLoopBranchMidNestDelay<false>(code);
				if (tracked && LoopNestPurePrefix(b, i + 1, i) &&
					(any_path || LoopNestInLoop(b.records[0].pc, b.records[i].pc, b.records[i].target)))
					b.records[i].handler = tracked;
			}
			else if (tracked && LoopSkipPurePrefix(b, i + 1) && LoopSkipInShortLoop(b.records[0].pc, b.records[i].pc, b.records[i].target))
				b.records[i].handler = tracked;
#else
			if (tracked && LoopSkipPurePrefix(b, i + 1) && LoopSkipInShortLoop(b.records[0].pc, b.records[i].pc, b.records[i].target))
				b.records[i].handler = tracked;
#endif
		}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
		BindLoopNestTerminal(b, count);
#endif
	}
#endif
