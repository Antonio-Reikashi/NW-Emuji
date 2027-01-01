// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3) || \
	!(defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC) || \
	!(defined(NW_NOJIT_EE_CACHED3_TAKEN_TRIM) && NW_NOJIT_EE_CACHED3_TAKEN_TRIM) || \
	!(defined(NW_NOJIT_EE_CACHED3_BRANCH_TAIL) && NW_NOJIT_EE_CACHED3_BRANCH_TAIL) || \
	!(defined(NW_NOJIT_EE_CACHED3_INLINE_CYCLES) && NW_NOJIT_EE_CACHED3_INLINE_CYCLES) || \
	!(defined(NW_NOJIT_EE_REC_EVENTS) && NW_NOJIT_EE_REC_EVENTS) || \
	!(defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2)
#error "NW_NOJIT_EE_CACHED3_BRANCH_LEAN requires BATCH3, SUCC, TAKEN_TRIM, BRANCH_TAIL, INLINE_CYCLES, REC_EVENTS and COP2"
#endif

	enum class LeanKind : u8 { Nop, Alu, Mem };
	enum : int { LEAN_DONE, LEAN_SLOW, LEAN_ENDED };

	template <u32 major>
	static __fi int LeanMemOne(const Record* d, Context* c)
	{
		using namespace vtlb_private;
		using L = MemLeaf::Leaf<major>;
		if constexpr (L::kind == MemLeaf::Kind::Vu)
			if (VU0.VI[REG_VPU_STAT].UL & 1)
				return LEAN_SLOW;
		const u32 addr = L::Address(static_cast<u32>(Gpr(d->gs).UD[0]), d);
		if (!L::Direct(addr))
			return LEAN_SLOW;
		const auto vmv = NW_EE3_VMAP[addr >> VTLB_PAGE_BITS];
		if (vmv.isHandler(addr))
			return LEAN_SLOW;
		L::Access(d, reinterpret_cast<void*>(vmv.assumePtr(addr)));
		if constexpr (L::store)
		{
			const auto generation = c->block->generation;
			if (generation && c->block->gen != generation->load(std::memory_order_acquire))
				return LEAN_ENDED;
		}
		return LEAN_DONE;
	}

	template <int exact = -1>
	static __fi int LeanMem(const Record* d, Context* c)
	{
		switch (exact >= 0 ? exact : d->delay_op)
		{
			case 0x23: return LeanMemOne<0x23>(d, c);
			case 0x2b: return LeanMemOne<0x2b>(d, c);
			case 0x37: return LeanMemOne<0x37>(d, c);
			case 0x3f: return LeanMemOne<0x3f>(d, c);
			case 0x25: return LeanMemOne<0x25>(d, c);
			case 0x21: return LeanMemOne<0x21>(d, c);
			case 0x24: return LeanMemOne<0x24>(d, c);
			case 0x20: return LeanMemOne<0x20>(d, c);
			case 0x28: return LeanMemOne<0x28>(d, c);
			case 0x29: return LeanMemOne<0x29>(d, c);
			case 0x27: return LeanMemOne<0x27>(d, c);
			case 0x31: return LeanMemOne<0x31>(d, c);
			case 0x39: return LeanMemOne<0x39>(d, c);
			case 0x1e: return LeanMemOne<0x1e>(d, c);
			case 0x1f: return LeanMemOne<0x1f>(d, c);
			case 0x36: return LeanMemOne<0x36>(d, c);
			default: return LeanMemOne<0x3e>(d, c);
		}
	}

	static int LeanDelayMemory(Handler h, u32 code)
	{
		const u32 major = code >> 26;
		switch (major)
		{
			case 0x23: case 0x2b: case 0x37: case 0x3f: case 0x25: case 0x21: case 0x24: case 0x20:
			case 0x28: case 0x29: case 0x27: case 0x31: case 0x39: case 0x1e: case 0x1f: case 0x36: case 0x3e:
				break;
			default:
				return -1;
		}
		if (h != SingleMemory<false>(major) && h != SingleMemory<true>(major))
			return -1;
		return static_cast<int>(major);
	}

	template <int exact = -1>
	static __fi void LeanAlu(const Record* d)
	{
		const u64 rs = Gpr(d->gs).UD[0];
		const u64 rt = Gpr(d->gt).UD[0];
		u64 result;
		switch (static_cast<Op>(exact >= 0 ? exact : d->delay_op))
		{
			case Op::Sll: result = s64(s32(u32(rt) << d->sa)); break;
			case Op::Srl: result = s64(s32(u32(rt) >> d->sa)); break;
			case Op::Sra: result = s64(s32(rt) >> d->sa); break;
			case Op::Dsll: result = rt << d->sa; break;
			case Op::Dsrl: result = rt >> d->sa; break;
			case Op::Dsra: result = s64(rt) >> d->sa; break;
			case Op::Dsll32: result = rt << (d->sa + 32); break;
			case Op::Dsrl32: result = rt >> (d->sa + 32); break;
			case Op::Dsra32: result = s64(rt) >> (d->sa + 32); break;
			case Op::Addiu: result = s64(s32(u32(rs) + u32(s32(s16(d->imm))))); break;
			case Op::Daddiu: result = rs + u64(s64(s16(d->imm))); break;
			case Op::Addu: result = s64(s32(u32(rs) + u32(rt))); break;
			case Op::Daddu: result = rs + rt; break;
			case Op::Subu: result = s64(s32(u32(rs) - u32(rt))); break;
			case Op::Dsubu: result = rs - rt; break;
			case Op::And: result = rs & rt; break;
			case Op::Or: result = rs | rt; break;
			case Op::Xor: result = rs ^ rt; break;
			case Op::Nor: result = ~(rs | rt); break;
			case Op::Andi: result = rs & d->imm; break;
			case Op::Ori: result = rs | d->imm; break;
			case Op::Xori: result = rs ^ d->imm; break;
			case Op::Lui: result = s64(s32(u32(d->imm) << 16)); break;
			case Op::Slt: result = s64(rs) < s64(rt); break;
			case Op::Sltu: result = rs < rt; break;
			case Op::Slti: result = s64(rs) < s64(s16(d->imm)); break;
			default: result = rs < u64(s64(s16(d->imm))); break;
		}
		Gpr(d->gd).UD[0] = result;
	}

	static int LeanDelayOp(Handler h)
	{
#define NW_EE3_LEAN(n) if (h == Pure<Op::n> || h == Pure<Op::n, true>) return static_cast<int>(Op::n)
		NW_EE3_LEAN(Sll); NW_EE3_LEAN(Srl); NW_EE3_LEAN(Sra); NW_EE3_LEAN(Dsll); NW_EE3_LEAN(Dsrl); NW_EE3_LEAN(Dsra);
		NW_EE3_LEAN(Dsll32); NW_EE3_LEAN(Dsrl32); NW_EE3_LEAN(Dsra32); NW_EE3_LEAN(Addiu); NW_EE3_LEAN(Daddiu);
		NW_EE3_LEAN(Addu); NW_EE3_LEAN(Daddu); NW_EE3_LEAN(Subu); NW_EE3_LEAN(Dsubu); NW_EE3_LEAN(And); NW_EE3_LEAN(Or);
		NW_EE3_LEAN(Xor); NW_EE3_LEAN(Nor); NW_EE3_LEAN(Andi); NW_EE3_LEAN(Ori); NW_EE3_LEAN(Xori); NW_EE3_LEAN(Lui);
		NW_EE3_LEAN(Slt); NW_EE3_LEAN(Sltu); NW_EE3_LEAN(Slti); NW_EE3_LEAN(Sltiu);
#undef NW_EE3_LEAN
		return -1;
	}

	static __noinline __attribute__((cold)) void LeanTakenRest(const Record*, Context* c)
	{
		NW_EE3_FINISH_BRANCH(c->lean_target);
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_CHAIN_TAKEN(c);
	}

	static __noinline __attribute__((cold)) void LeanTakenDelayCall(const Record* r, Context* c)
	{
		const Record* delay = r + 1;
		c->in_delay = true;
		delay->handler(delay, c);
		c->in_delay = false;
		NW_EE3_FINISH_BRANCH(c->lean_target);
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_CHAIN_TAKEN(c);
	}

	static __noinline __attribute__((cold)) void LeanTakenDelayEnded(const Record* r, Context* c)
	{
		Publish(r + 1, c);
		NW_EE3_FINISH_BRANCH(c->lean_target);
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_CHAIN_TAKEN(c);
	}

	static __noinline __attribute__((cold)) void LeanNotTakenDelayCall(const Record* r, Context* c)
	{
		const Record* delay = r + 1;
		c->in_delay = true;
		delay->handler(delay, c);
		c->in_delay = false;
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}

	static __noinline __attribute__((cold)) void LeanNotTakenDelayEnded(const Record* r, Context* c)
	{
		Publish(r + 1, c);
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}

	static __noinline __attribute__((cold)) void LeanTakenEvent(const Record*, Context* c)
	{
		BranchEventTest(c);
		NW_EE3_CHAIN_TAKEN(c);
	}

	static __noinline __attribute__((cold)) void LeanNotTakenEvent(const Record*, Context* c)
	{
		BranchEventTest(c);
	}

	template <BranchOp op, bool likely, bool link, LeanKind kind>
	static __noinline __attribute__((cold)) void BranchLeanFull(const Record* r, Context* c)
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
		if constexpr (op == BranchOp::Jal)
			cpuRegs.GPR.r[31].UD[0] = r->pc + 8;
		if constexpr (op == BranchOp::Jalr && link)
			Gpr(r->gd).UD[0] = r->pc + 8;
		const Record* delay = r + 1;
		if (taken)
		{
			branch2 = cpuRegs.branch = 1;
			Publish(delay, c);
			cpuRegs.code = kind != LeanKind::Nop ? delay->raw : 0;
			if constexpr (kind == LeanKind::Alu)
				LeanAlu(delay);
			if constexpr (kind == LeanKind::Mem)
			{
				const int m = LeanMem(delay, c);
				if (m != LEAN_DONE) [[unlikely]]
				{
					c->lean_target = target;
					if (m == LEAN_SLOW)
						[[clang::musttail]] return LeanTakenDelayCall(r, c);
					[[clang::musttail]] return LeanTakenDelayEnded(r, c);
				}
			}
			if (!EECycleRate::IsDefault() || EmuConfig.Speedhacks.EECycleSkip != 0) [[unlikely]]
			{
				c->lean_target = target;
				[[clang::musttail]] return LeanTakenRest(r, c);
			}
			if (intLastBranchTo == target && Cpu == &intCpu && EmuConfig.Speedhacks.WaitLoop)
			{
				const u32 cycles = cpuBlockCycles >> 3;
				cpuRegs.cycle += cycles < 1 ? 1 : cycles;
				cpuBlockCycles &= 7;
				bool can_skip = true;
				if (target != 0x81fc0)
				{
					if ((cpuRegs.pc - target) < (4 * 10))
					{
						for (u32 i = target; i < cpuRegs.pc; i += 4)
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
			intLastBranchTo = target;
			cpuRegs.pc = target;
			cpuRegs.branch = 0;
			const u32 cycles = cpuBlockCycles >> 3;
			cpuRegs.cycle += cycles < 1 ? 1 : cycles;
			cpuBlockCycles &= 7;
			if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) >= 0) [[unlikely]]
			{
				[[clang::musttail]] return LeanTakenEvent(r, c);
			}
			NW_EE3_CHAIN_TAKEN(c);
		}
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne ||
			(likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
		{
			if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) >= 0) [[unlikely]]
			{
				[[clang::musttail]] return LeanNotTakenEvent(r, c);
			}
		}
		if constexpr (!likely)
		{
			Publish(delay, c);
			if constexpr (kind == LeanKind::Alu)
				LeanAlu(delay);
			if constexpr (kind == LeanKind::Mem)
			{
				const int m = LeanMem(delay, c);
				if (m == LEAN_SLOW) [[unlikely]]
					[[clang::musttail]] return LeanNotTakenDelayCall(r, c);
				if (m == LEAN_ENDED) [[unlikely]]
					[[clang::musttail]] return LeanNotTakenDelayEnded(r, c);
			}
		}
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}

	template <bool likely>
	static __noinline __attribute__((cold)) void LeanPassEvent(const Record* r, Context* c)
	{
		Publish(r, c);
		if constexpr (likely)
			cpuRegs.pc += 4;
		BranchEventTest(c);
	}

	static __noinline __attribute__((cold)) void LeanTakenDelayRest(const Record* r, Context* c)
	{
		branch2 = cpuRegs.branch = 1;
		Publish(r + 1, c);
		cpuRegs.code = (r + 1)->raw;
		if (c->lean_ended)
			[[clang::musttail]] return LeanTakenDelayEnded(r, c);
		[[clang::musttail]] return LeanTakenDelayCall(r, c);
	}

	static __noinline __attribute__((cold)) void LeanPassDelayRest(const Record* r, Context* c)
	{
		Publish(r + 1, c);
		if (c->lean_ended)
			[[clang::musttail]] return LeanNotTakenDelayEnded(r, c);
		[[clang::musttail]] return LeanNotTakenDelayCall(r, c);
	}

	template <BranchOp op, bool likely, bool link, LeanKind kind, int exact = -1>
	static void BranchLean(const Record* r, Context* c)
	{
		if (c->Irregular()) [[unlikely]]
			[[clang::musttail]] return BranchLeanFull<op, likely, link, kind>(r, c);
		if constexpr (link && op != BranchOp::Jalr)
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
		const Record* delay = r + 1;
		if (taken)
		{
			u32 target = r->target;
			if constexpr (op == BranchOp::Jr || op == BranchOp::Jalr)
				target = static_cast<u32>(Gpr(r->gs).UD[0]);
			const bool again = intLastBranchTo == target;
			if (again && LeanRests(r, target, kind == LeanKind::Nop)) [[unlikely]]
				[[clang::musttail]] return BranchLeanFull<op, likely, link, kind>(r, c);
			if constexpr (op == BranchOp::Jal)
				cpuRegs.GPR.r[31].UD[0] = r->pc + 8;
			if constexpr (op == BranchOp::Jalr && link)
				Gpr(r->gd).UD[0] = r->pc + 8;
			if constexpr (kind == LeanKind::Alu)
				LeanAlu<exact>(delay);
			if constexpr (kind == LeanKind::Mem)
			{
				const int m = LeanMem<exact>(delay, c);
				if (m != LEAN_DONE) [[unlikely]]
				{
					c->lean_target = target;
					c->lean_ended = m == LEAN_ENDED;
					[[clang::musttail]] return LeanTakenDelayRest(r, c);
				}
			}
			const bool due = LeanSettle(delay, c, target, again);
			LeanPosition(target, kind != LeanKind::Nop ? delay->raw : 0);
			if (due) [[unlikely]]
				[[clang::musttail]] return LeanTakenEvent(r, c);
			NW_EE3_ENTER(0, target);
			[[clang::musttail]] return ChainNext<0>(nullptr, c);
		}
		const u32 before = cpuBlockCycles - c->charged * c->mult;
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne ||
			(likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
		{
			const u32 pending = before + r->cycles * c->mult;
			if (static_cast<s64>(cpuRegs.cycle + (pending >> 3) - cpuRegs.nextEventCycle) >= 0) [[unlikely]]
				[[clang::musttail]] return LeanPassEvent<likely>(r, c);
		}
		if constexpr (!likely)
		{
			if constexpr (kind == LeanKind::Alu)
				LeanAlu<exact>(delay);
			if constexpr (kind == LeanKind::Mem)
			{
				const int m = LeanMem<exact>(delay, c);
				if (m != LEAN_DONE) [[unlikely]]
				{
					c->lean_ended = m == LEAN_ENDED;
					[[clang::musttail]] return LeanPassDelayRest(r, c);
				}
			}
			cpuBlockCycles = before + delay->cycles * c->mult;
			std::memcpy(&cpuRegs.pc, &delay->next_pc, sizeof(u64));
		}
		else
		{
			cpuBlockCycles = before + r->cycles * c->mult;
			LeanPosition(r->pc + 8, r->code);
		}
		c->charged = likely ? r->cycles : delay->cycles;
		NW_EE3_ENTER(1, r->pc + 8);
		[[clang::musttail]] return ChainNext<1>(nullptr, c);
	}


	template <LeanKind alu>
	static Handler ResolveBranchLean(u32 code)
	{
		switch (code >> 26)
		{
			case 0: switch (code & 63) {
				case 8: return BranchLean<BranchOp::Jr, false, false, alu>;
				case 9: return ((code >> 11) & 31) ? BranchLean<BranchOp::Jalr, false, true, alu> : BranchLean<BranchOp::Jalr, false, false, alu>;
				default: return nullptr;
			}
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchLean<BranchOp::Lt, false, false, alu>;
				case 1: return BranchLean<BranchOp::Ge, false, false, alu>;
				case 2: return BranchLean<BranchOp::Lt, true, false, alu>;
				case 3: return BranchLean<BranchOp::Ge, true, false, alu>;
				case 16: return BranchLean<BranchOp::Lt, false, true, alu>;
				case 17: return BranchLean<BranchOp::Ge, false, true, alu>;
				case 18: return BranchLean<BranchOp::Lt, true, true, alu>;
				case 19: return BranchLean<BranchOp::Ge, true, true, alu>;
				default: return nullptr;
			}
			case 2: return BranchLean<BranchOp::J, false, false, alu>;
			case 3: return BranchLean<BranchOp::Jal, false, false, alu>;
			case 4: return BranchLean<BranchOp::Eq, false, false, alu>;
			case 5: return BranchLean<BranchOp::Ne, false, false, alu>;
			case 6: return BranchLean<BranchOp::Le, false, false, alu>;
			case 7: return BranchLean<BranchOp::Gt, false, false, alu>;
			case 0x14: return BranchLean<BranchOp::Eq, true, false, alu>;
			case 0x15: return BranchLean<BranchOp::Ne, true, false, alu>;
			case 0x16: return BranchLean<BranchOp::Le, true, false, alu>;
			case 0x17: return BranchLean<BranchOp::Gt, true, false, alu>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchLean<BranchOp::Cop1F, false, false, alu>;
					case 1: return BranchLean<BranchOp::Cop1T, false, false, alu>;
					case 2: return BranchLean<BranchOp::Cop1F, true, false, alu>;
					case 3: return BranchLean<BranchOp::Cop1T, true, false, alu>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}

	template <BranchOp op, bool likely, bool link, bool most>
	static Handler LeanExact(LeanKind kind, u8 delay)
	{
#define NW_EE3_EXACT(k, n) return BranchLean<op, likely, link, LeanKind::k, static_cast<int>(n)>
		if (kind == LeanKind::Alu)
		{
			switch (static_cast<Op>(delay))
			{
				case Op::Addiu: NW_EE3_EXACT(Alu, Op::Addiu);
				case Op::Daddu: NW_EE3_EXACT(Alu, Op::Daddu);
				case Op::Addu: NW_EE3_EXACT(Alu, Op::Addu);
				case Op::Lui: if constexpr (most) NW_EE3_EXACT(Alu, Op::Lui); break;
				case Op::Sll: if constexpr (most) NW_EE3_EXACT(Alu, Op::Sll); break;
				default: break;
			}
		}
		else
		{
			switch (delay)
			{
				case 0x23: NW_EE3_EXACT(Mem, 0x23);
				case 0x2b: NW_EE3_EXACT(Mem, 0x2b);
				case 0x37: if constexpr (most) NW_EE3_EXACT(Mem, 0x37); break;
				case 0x1e: if constexpr (most) NW_EE3_EXACT(Mem, 0x1e); break;
				case 0x3e: if constexpr (most) NW_EE3_EXACT(Mem, 0x3e); break;
				case 0x39: if constexpr (most) NW_EE3_EXACT(Mem, 0x39); break;
				default: break;
			}
		}
#undef NW_EE3_EXACT
		return nullptr;
	}

	static Handler ResolveLeanExact(u32 code, LeanKind kind, u8 delay)
	{
		switch (code >> 26)
		{
			case 0:
				if ((code & 63) == 8) return LeanExact<BranchOp::Jr, false, false, true>(kind, delay);
				if ((code & 63) == 9 && ((code >> 11) & 31)) return LeanExact<BranchOp::Jalr, false, true, false>(kind, delay);
				return nullptr;
			case 1: switch ((code >> 16) & 31) {
				case 0: return LeanExact<BranchOp::Lt, false, false, false>(kind, delay);
				case 1: return LeanExact<BranchOp::Ge, false, false, false>(kind, delay);
				default: return nullptr;
			}
			case 2: return LeanExact<BranchOp::J, false, false, false>(kind, delay);
			case 3: return LeanExact<BranchOp::Jal, false, false, true>(kind, delay);
			case 4: return LeanExact<BranchOp::Eq, false, false, true>(kind, delay);
			case 5: return LeanExact<BranchOp::Ne, false, false, true>(kind, delay);
			case 6: return LeanExact<BranchOp::Le, false, false, false>(kind, delay);
			case 7: return LeanExact<BranchOp::Gt, false, false, false>(kind, delay);
			case 0x14: return LeanExact<BranchOp::Eq, true, false, false>(kind, delay);
			case 0x15: return LeanExact<BranchOp::Ne, true, false, false>(kind, delay);
			default: return nullptr;
		}
	}

	static void BindLeanRecords(Record& br, Record& delay, u32 code, u32 next)
	{
		Handler h = nullptr;
		if (next == 0)
			h = ResolveBranchLean<LeanKind::Nop>(code);
		else if (const int alu = LeanDelayOp(delay.handler); alu >= 0)
		{
			h = ResolveBranchLean<LeanKind::Alu>(code);
			if (h)
				delay.delay_op = static_cast<u8>(alu);
			if (Handler exact = h ? ResolveLeanExact(code, LeanKind::Alu, delay.delay_op) : nullptr)
				h = exact;
		}
		else if (const int mem = LeanDelayMemory(delay.handler, next); mem >= 0)
		{
			h = ResolveBranchLean<LeanKind::Mem>(code);
			if (h)
				delay.delay_op = static_cast<u8>(mem);
			if (Handler exact = h ? ResolveLeanExact(code, LeanKind::Mem, delay.delay_op) : nullptr)
				h = exact;
		}
		if (h)
			br.handler = h;
	}

	static void BindBranchLean(Block& b, u32 count)
	{
		if (count < 2)
			return;
		const u32 i = count - 2;
		if (b.records[i].handler == ResolveBranch(b.code[i], b.code[i + 1] == 0))
			BindLeanRecords(b.records[i], b.records[i + 1], b.code[i], b.code[i + 1]);
	}

	static void LoopDemote(const Record* r)
	{
		Record& br = const_cast<Record&>(*r);
		br.handler = ResolveBranch(r->raw, (r + 1)->raw == 0);
		BindLeanRecords(br, const_cast<Record&>(r[1]), r->raw, r[1].raw);
	}

#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
#define NW_EE3_LEAN_CHAIN_MID(k, c) do { switch (k) { \
		case 0: [[clang::musttail]] return ChainNext<2>(nullptr, c); \
		case 1: [[clang::musttail]] return ChainNext<3>(nullptr, c); \
		default: [[clang::musttail]] return ChainNext<4>(nullptr, c); } } while (0)

	static __noinline __attribute__((cold)) void LeanMidTakenRest(const Record* r, Context* c)
	{
		const u32 k = r->sa;
		NW_EE3_FINISH_BRANCH(c->lean_target);
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_LEAN_CHAIN_MID(k, c);
	}

	static __noinline __attribute__((cold)) void LeanMidTakenDelayCall(const Record* r, Context* c)
	{
		const u32 k = r->sa;
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		const Record* copy = c->block->records + c->block->mid_base + 2 * k;
#else
		const Record* copy = c->block->records + (CAPACITY + 1) + 2 * k;
#endif
		c->in_delay = true;
		copy->handler(copy, c);
		c->in_delay = false;
		NW_EE3_FINISH_BRANCH(c->lean_target);
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_LEAN_CHAIN_MID(k, c);
	}

	static __noinline __attribute__((cold)) void LeanMidTakenDelayEnded(const Record* r, Context* c)
	{
		const u32 k = r->sa;
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		const Record* copy = c->block->records + c->block->mid_base + 2 * k;
#else
		const Record* copy = c->block->records + (CAPACITY + 1) + 2 * k;
#endif
		Publish(copy, c);
		NW_EE3_FINISH_BRANCH(c->lean_target);
		UpdateBranchCycles();
		BranchEventTest(c);
		NW_EE3_LEAN_CHAIN_MID(k, c);
	}

	static __noinline __attribute__((cold)) void LeanMidTakenEvent(const Record* r, Context* c)
	{
		const u32 k = r->sa;
		BranchEventTest(c);
		NW_EE3_LEAN_CHAIN_MID(k, c);
	}

	template <LeanKind kind>
	static __noinline __attribute__((cold)) void BranchMidTakenFull(const Record* r, Context* c)
	{
		const u32 target = r->target;
		const u32 k = r->sa;
		branch2 = cpuRegs.branch = 1;
		const Record* delay = r + 1;
		Publish(delay, c);
		cpuRegs.code = kind != LeanKind::Nop ? delay->raw : 0;
		if constexpr (kind == LeanKind::Alu)
			LeanAlu(delay);
		if constexpr (kind == LeanKind::Mem)
		{
			const int m = LeanMem(delay, c);
			if (m != LEAN_DONE) [[unlikely]]
			{
				c->lean_target = target;
				if (m == LEAN_SLOW)
					[[clang::musttail]] return LeanMidTakenDelayCall(r, c);
				[[clang::musttail]] return LeanMidTakenDelayEnded(r, c);
			}
		}
		if (!EECycleRate::IsDefault() || EmuConfig.Speedhacks.EECycleSkip != 0) [[unlikely]]
		{
			c->lean_target = target;
			[[clang::musttail]] return LeanMidTakenRest(r, c);
		}
		if (intLastBranchTo == target && Cpu == &intCpu && EmuConfig.Speedhacks.WaitLoop)
		{
			const u32 cycles = cpuBlockCycles >> 3;
			cpuRegs.cycle += cycles < 1 ? 1 : cycles;
			cpuBlockCycles &= 7;
			bool can_skip = true;
			if (target != 0x81fc0)
			{
				if ((cpuRegs.pc - target) < (4 * 10))
				{
					for (u32 i = target; i < cpuRegs.pc; i += 4)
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
		intLastBranchTo = target;
		cpuRegs.pc = target;
		cpuRegs.branch = 0;
		const u32 cycles = cpuBlockCycles >> 3;
		cpuRegs.cycle += cycles < 1 ? 1 : cycles;
		cpuBlockCycles &= 7;
		if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) >= 0) [[unlikely]]
		{
			[[clang::musttail]] return LeanMidTakenEvent(r, c);
		}
		NW_EE3_LEAN_CHAIN_MID(k, c);
	}

	static __noinline __attribute__((cold)) void LeanMidTakenDelayRest(const Record* r, Context* c)
	{
		branch2 = cpuRegs.branch = 1;
		Publish(r + 1, c);
		cpuRegs.code = (r + 1)->raw;
		if (c->lean_ended)
			[[clang::musttail]] return LeanMidTakenDelayEnded(r, c);
		[[clang::musttail]] return LeanMidTakenDelayCall(r, c);
	}

	static __noinline void LeanMidChain(const Record* r, Context* c)
	{
		NW_EE3_LEAN_CHAIN_MID(r->sa, c);
	}

	template <LeanKind kind>
	static void BranchMidTakenLean(const Record* r, Context* c)
	{
		const u32 target = r->target;
		const bool again = intLastBranchTo == target;
		if (c->Irregular() || (again && LeanRests(r, target, kind == LeanKind::Nop))) [[unlikely]]
			[[clang::musttail]] return BranchMidTakenFull<kind>(r, c);
		const Record* delay = r + 1;
		if constexpr (kind == LeanKind::Alu)
			LeanAlu(delay);
		if constexpr (kind == LeanKind::Mem)
		{
			const int m = LeanMem(delay, c);
			if (m != LEAN_DONE) [[unlikely]]
			{
				c->lean_target = target;
				c->lean_ended = m == LEAN_ENDED;
				[[clang::musttail]] return LeanMidTakenDelayRest(r, c);
			}
		}
		const bool due = LeanSettle(delay, c, target, again);
		LeanPosition(target, kind != LeanKind::Nop ? delay->raw : 0);
		if (due) [[unlikely]]
			[[clang::musttail]] return LeanMidTakenEvent(r, c);
		NW_EE3_ENTER(2 + r->sa, target);
		[[clang::musttail]] return LeanMidChain(r, c);
	}


	template <BranchOp op, bool likely, bool link, LeanKind kind>
	static void BranchMidLean(const Record* r, Context* c)
	{
		constexpr bool DelayNop = kind == LeanKind::Nop;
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
		if (taken)
		{
			[[clang::musttail]] return BranchMidTakenLean<kind>(r, c);
		}
		if constexpr (op == BranchOp::Eq || op == BranchOp::Ne ||
			(likely && op != BranchOp::Cop1F && op != BranchOp::Cop1T))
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

	template <LeanKind alu>
	static Handler ResolveBranchMidLean(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchMidLean<BranchOp::Lt, false, false, alu>;
				case 1: return BranchMidLean<BranchOp::Ge, false, false, alu>;
				case 2: return BranchMidLean<BranchOp::Lt, true, false, alu>;
				case 3: return BranchMidLean<BranchOp::Ge, true, false, alu>;
				case 16: return BranchMidLean<BranchOp::Lt, false, true, alu>;
				case 17: return BranchMidLean<BranchOp::Ge, false, true, alu>;
				case 18: return BranchMidLean<BranchOp::Lt, true, true, alu>;
				case 19: return BranchMidLean<BranchOp::Ge, true, true, alu>;
				default: return nullptr;
			}
			case 4: return BranchMidLean<BranchOp::Eq, false, false, alu>;
			case 5: return BranchMidLean<BranchOp::Ne, false, false, alu>;
			case 6: return BranchMidLean<BranchOp::Le, false, false, alu>;
			case 7: return BranchMidLean<BranchOp::Gt, false, false, alu>;
			case 0x14: return BranchMidLean<BranchOp::Eq, true, false, alu>;
			case 0x15: return BranchMidLean<BranchOp::Ne, true, false, alu>;
			case 0x16: return BranchMidLean<BranchOp::Le, true, false, alu>;
			case 0x17: return BranchMidLean<BranchOp::Gt, true, false, alu>;
			case 0x11:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return BranchMidLean<BranchOp::Cop1F, false, false, alu>;
					case 1: return BranchMidLean<BranchOp::Cop1T, false, false, alu>;
					case 2: return BranchMidLean<BranchOp::Cop1F, true, false, alu>;
					case 3: return BranchMidLean<BranchOp::Cop1T, true, false, alu>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}

	static void BindBranchMidLean(Block& b, u32 count)
	{
		for (u32 i = 0; i + 2 < count; ++i)
		{
			Record& br = b.records[i];
			const u32 code = b.code[i];
			const bool nop = b.code[i + 1] == 0;
			if (!ResolveBranchMid(code, nop) || br.handler != ResolveBranchMid(code, nop))
				continue;
			if (nop)
			{
				if (Handler h = ResolveBranchMidLean<LeanKind::Nop>(code))
					br.handler = h;
				continue;
			}
			Record& delay = b.records[i + 1];
			if (const int alu = LeanDelayOp(delay.handler); alu >= 0)
			{
				if (Handler h = ResolveBranchMidLean<LeanKind::Alu>(code))
				{
					delay.delay_op = static_cast<u8>(alu);
					br.handler = h;
				}
			}
			else if (const int mem = LeanDelayMemory(delay.handler, b.code[i + 1]); mem >= 0)
			{
				if (Handler h = ResolveBranchMidLean<LeanKind::Mem>(code))
				{
					delay.delay_op = static_cast<u8>(mem);
					br.handler = h;
				}
			}
		}
	}
#undef NW_EE3_LEAN_CHAIN_MID
#endif
