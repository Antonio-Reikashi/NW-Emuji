// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3) || !(defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC) || \
	!(defined(NW_NOJIT_EE_CACHED3_CHAIN) && NW_NOJIT_EE_CACHED3_CHAIN) || !(defined(NW_NOJIT_EE_CACHED3_INLINE_CYCLES) && NW_NOJIT_EE_CACHED3_INLINE_CYCLES)
#error "NW_NOJIT_EE_CACHED3_FALLTHRU requires CACHED3 BATCH3, SUCC, CHAIN and INLINE_CYCLES"
#endif
#if (defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE) || (defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS)
#error "NW_NOJIT_EE_CACHED3_FALLTHRU does not support the idle classifier (it assumes one branch per block)"
#endif

	template <bool likely>
	static __noinline void BranchMidEvent(const Record* r, Context* c)
	{
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		BranchEventTest(c);
	}

	static_assert(FALLTHRU_MID == 3);
#define NW_EE3_CHAIN_MID(k, c) do { switch (k) { \
		case 0: [[clang::musttail]] return ChainNext<2>(nullptr, c); \
		case 1: [[clang::musttail]] return ChainNext<3>(nullptr, c); \
		default: [[clang::musttail]] return ChainNext<4>(nullptr, c); } } while (0)

	template <BranchOp op, bool DelayNop>
	static __noinline void BranchMidTaken(const Record* r, Context* c)
	{
		const u32 target = r->target;
		const u32 k = r->sa;
		branch2 = cpuRegs.branch = 1;
		const Record* delay = r + 1;
		Publish(delay, c);
		cpuRegs.code = DelayNop ? 0 : delay->raw;
		if constexpr (!DelayNop)
		{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			const Record* copy = c->block->records + c->block->mid_base + 2 * k;
#else
			const Record* copy = c->block->records + (CAPACITY + 1) + 2 * k;
#endif
			c->in_delay = true;
			copy->handler(copy, c);
			c->in_delay = false;
		}
		NW_EE3_FINISH_BRANCH(target);
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
		if constexpr (op == BranchOp::Cop0F || op == BranchOp::Cop0T)
			if (Cpu != &intCpu) [[unlikely]]
				NW_EE3_CHAIN_MID(k, c);
#endif
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_CHAIN_MID(k, c);
	}

	template <bool likely, bool DelayNop>
	static __noinline void BranchMidRevalidate(const Record* r, Context* c)
	{
		const Block* b = c->block;
		if (b->vmv == NW_EE3_VMAP[b->pc >> vtlb_private::VTLB_PAGE_BITS].raw() &&
			(!b->generation || b->gen == b->generation->load(std::memory_order_relaxed)))
		{
			if constexpr (likely || DelayNop)
				r += 2;
			else
				++r;
			[[clang::musttail]] return r->handler(r, c);
		}
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		else
		{
			const Record* delay = r + 1;
			Publish(delay, c);
			if constexpr (!DelayNop)
			{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
				const Record* copy = c->block->records + c->block->mid_base + 2 * r->sa;
#else
				const Record* copy = c->block->records + (CAPACITY + 1) + 2 * r->sa;
#endif
				c->in_delay = true;
				copy->handler(copy, c);
				c->in_delay = false;
			}
		}
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}

	template <BranchOp op, bool likely, bool link, bool DelayNop>
	static void BranchMid(const Record* r, Context* c)
	{
		static_assert(op != BranchOp::J && op != BranchOp::Jal && op != BranchOp::Jr && op != BranchOp::Jalr);
		if constexpr (link)
			cpuRegs.GPR.r[31].UD[0] = r->pc + 8;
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
		if (taken)
		{
			[[clang::musttail]] return BranchMidTaken<op, DelayNop>(r, c);
		}
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne ||
			(likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
			&& op != BranchOp::Cop0F && op != BranchOp::Cop0T
#endif
			))
		{
			const u32 pending = cpuBlockCycles + (r->cycles - c->charged) * c->mult;
			if (static_cast<s64>(cpuRegs.cycle + (pending >> 3) - cpuRegs.nextEventCycle) >= 0)
			{
				[[clang::musttail]] return BranchMidEvent<likely>(r, c);
			}
		}
		if (c->refresh_chain) [[unlikely]]
		{
			[[clang::musttail]] return BranchMidRevalidate<likely, DelayNop>(r, c);
		}
		if constexpr (likely || DelayNop)
			r += 2;
		else
			++r;
		[[clang::musttail]] return r->handler(r, c);
	}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
	template <BranchOp op, bool DelayNop>
	static __noinline void BranchMidTakenLoop(const Record* r, Context* c)
	{
		const u32 target = r->target;
		const u32 k = r->sa;
		branch2 = cpuRegs.branch = 1;
		const Record* delay = r + 1;
		Publish(delay, c);
		cpuRegs.code = DelayNop ? 0 : delay->raw;
		if constexpr (!DelayNop)
		{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			const Record* copy = c->block->records + c->block->mid_base + 2 * k;
#else
			const Record* copy = c->block->records + (CAPACITY + 1) + 2 * k;
#endif
			c->in_delay = true;
			copy->handler(copy, c);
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
				NW_EE3_ENTER(2 + k, target);
				NW_EE3_CHAIN_MID(k, c);
			}
			BranchEventTest(c);
			LoopTaken(r, c);
			NW_EE3_CHAIN_MID(k, c);
		}
		NW_EE3_FINISH_BRANCH(target);
		UpdateBranchCycles();
		BranchEventTest(c);
		LoopTaken(r, c);
		NW_EE3_CHAIN_MID(k, c);
	}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	template <BranchOp op, bool DelayNop>
	static __noinline void BranchMidTakenLoopNest(const Record* r, Context* c)
	{
		const u32 target = r->target;
		const u32 k = r->sa;
		branch2 = cpuRegs.branch = 1;
		const Record* delay = r + 1;
		Publish(delay, c);
		cpuRegs.code = DelayNop ? 0 : delay->raw;
		if constexpr (!DelayNop)
		{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			const Record* copy = c->block->records + c->block->mid_base + 2 * k;
#else
			const Record* copy = c->block->records + (CAPACITY + 1) + 2 * k;
#endif
			c->in_delay = true;
			copy->handler(copy, c);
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
				NW_EE3_ENTER(2 + k, target);
				NW_EE3_CHAIN_MID(k, c);
			}
			BranchEventTest(c);
			LoopTakenNest(r, c);
			NW_EE3_CHAIN_MID(k, c);
		}
		NW_EE3_FINISH_BRANCH(target);
		UpdateBranchCycles();
		NW_EE3_LOOP_CHARGE_SET();
		BranchEventTest(c);
		LoopTakenNest(r, c);
		NW_EE3_CHAIN_MID(k, c);
	}
#endif

	template <BranchOp op, bool likely, bool DelayNop>
	static void BranchMidLoop(const Record* r, Context* c)
	{
		static_assert(op != BranchOp::J && op != BranchOp::Jal && op != BranchOp::Jr && op != BranchOp::Jalr);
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
			[[clang::musttail]] return BranchMidTakenLoop<op, DelayNop>(r, c);
		}
		LoopBreak();
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne || (likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
		{
			const u32 pending = cpuBlockCycles + (r->cycles - c->charged) * c->mult;
			if (static_cast<s64>(cpuRegs.cycle + (pending >> 3) - cpuRegs.nextEventCycle) >= 0)
			{
				[[clang::musttail]] return BranchMidEvent<likely>(r, c);
			}
		}
		if (c->refresh_chain) [[unlikely]]
		{
			[[clang::musttail]] return BranchMidRevalidate<likely, DelayNop>(r, c);
		}
		if constexpr (likely || DelayNop)
			r += 2;
		else
			++r;
		[[clang::musttail]] return r->handler(r, c);
	}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	template <BranchOp op, bool likely, bool DelayNop>
	static void BranchMidLoopNest(const Record* r, Context* c)
	{
		static_assert(op != BranchOp::J && op != BranchOp::Jal && op != BranchOp::Jr && op != BranchOp::Jalr);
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
			[[clang::musttail]] return BranchMidTakenLoopNest<op, DelayNop>(r, c);
		}
		if (!r->delay_op)
			LoopBreak();
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne || (likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
		{
			const u32 pending = cpuBlockCycles + (r->cycles - c->charged) * c->mult;
			if (static_cast<s64>(cpuRegs.cycle + (pending >> 3) - cpuRegs.nextEventCycle) >= 0)
			{
				[[clang::musttail]] return BranchMidEvent<likely>(r, c);
			}
		}
		if (c->refresh_chain) [[unlikely]]
		{
			[[clang::musttail]] return BranchMidRevalidate<likely, DelayNop>(r, c);
		}
		if constexpr (likely || DelayNop)
			r += 2;
		else
			++r;
		[[clang::musttail]] return r->handler(r, c);
	}
#endif
#endif
#undef NW_EE3_CHAIN_MID

	template <bool DelayNop>
	static Handler ResolveBranchMidDelay(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchMid<BranchOp::Lt, false, false, DelayNop>;
				case 1: return BranchMid<BranchOp::Ge, false, false, DelayNop>;
				case 2: return BranchMid<BranchOp::Lt, true, false, DelayNop>;
				case 3: return BranchMid<BranchOp::Ge, true, false, DelayNop>;
				case 16: return BranchMid<BranchOp::Lt, false, true, DelayNop>;
				case 17: return BranchMid<BranchOp::Ge, false, true, DelayNop>;
				case 18: return BranchMid<BranchOp::Lt, true, true, DelayNop>;
				case 19: return BranchMid<BranchOp::Ge, true, true, DelayNop>;
				default: return nullptr;
			}
			case 4: return BranchMid<BranchOp::Eq, false, false, DelayNop>;
			case 5: return BranchMid<BranchOp::Ne, false, false, DelayNop>;
			case 6: return BranchMid<BranchOp::Le, false, false, DelayNop>;
			case 7: return BranchMid<BranchOp::Gt, false, false, DelayNop>;
			case 0x14: return BranchMid<BranchOp::Eq, true, false, DelayNop>;
			case 0x15: return BranchMid<BranchOp::Ne, true, false, DelayNop>;
			case 0x16: return BranchMid<BranchOp::Le, true, false, DelayNop>;
			case 0x17: return BranchMid<BranchOp::Gt, true, false, DelayNop>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchMid<BranchOp::Cop1F, false, false, DelayNop>;
					case 1: return BranchMid<BranchOp::Cop1T, false, false, DelayNop>;
					case 2: return BranchMid<BranchOp::Cop1F, true, false, DelayNop>;
					case 3: return BranchMid<BranchOp::Cop1T, true, false, DelayNop>;
					default: return nullptr;
				}
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
			case 0x10:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 3) {
					case 0: return BranchMid<BranchOp::Cop0F, false, false, DelayNop>;
					case 1: return BranchMid<BranchOp::Cop0T, false, false, DelayNop>;
					case 2: return BranchMid<BranchOp::Cop0F, true, false, DelayNop>;
					default: return BranchMid<BranchOp::Cop0T, true, false, DelayNop>;
				}
#endif
			default: return nullptr;
		}
	}

	static Handler ResolveBranchMid(u32 code, bool delay_nop)
	{
		return delay_nop ? ResolveBranchMidDelay<true>(code) : ResolveBranchMidDelay<false>(code);
	}

	static bool IsLikelyBranch(u32 code)
	{
		const u32 major = code >> 26;
		if (major >= 0x14 && major <= 0x17)
			return true;
		if (major == 1)
			return ((code >> 16) & 2) != 0;
		if (major == 0x11 || major == 0x10)
			return ((code >> 16) & 2) != 0;
		return false;
	}

	static bool InertDelay(u32 d)
	{
		if (d == 0)
			return true;
		const u32 major = d >> 26;
		if (major == 0)
		{
			switch (d & 63)
			{
				case 0x00: case 0x02: case 0x03: case 0x04: case 0x06: case 0x07: case 0x0a: case 0x0b: case 0x0f:
				case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x16: case 0x17: case 0x18: case 0x19:
				case 0x1a: case 0x1b: case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26:
				case 0x27: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f: case 0x38: case 0x3a:
				case 0x3b: case 0x3c: case 0x3e: case 0x3f:
					return true;
				default:
					return false;
			}
		}
		return (major >= 0x08 && major <= 0x0f) || major == 0x18 || major == 0x19 || major == 0x1c ||
			major == 0x28 || major == 0x29 || major == 0x2b || major == 0x3f || major == 0x1f;
	}
