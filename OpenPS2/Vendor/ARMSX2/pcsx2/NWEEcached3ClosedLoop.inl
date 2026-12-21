// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP) || !(defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ) || \
	!(defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2) || !(defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU)
#error "NW_NOJIT_EE_CACHED3_CLOSED_LOOPS requires LOOPSKIP, STATUS_READ, COP2 and FALLTHRU"
#endif

	struct LoopPlace { u8 reg; s32 off; };
	struct LoopAccess { LoopPlace at; u8 width; bool align16; };
	struct LoopTest
	{
		enum Kind : u8 { NotEqual, Less, NotLess } kind;
		bool is_unsigned;
		bool plus_one;
		LoopPlace value;
		bool constant;
		LoopPlace limit;
	};
	struct Loop
	{
		u8 steps = 0, tests = 0, loads = 0, stores = 0;
		struct { u8 reg; s32 by; } step[6];
		LoopTest test[4];
		LoopAccess load[8], store[6];
	};
	struct LoopOp { u32 pc, code; bool branch, take; };

	static bool LoopAnalyze(const LoopOp* ops, u32 count, Loop& out)
	{
		using namespace NWEEIdle;
		out = {};
		u32 written = 0, steps = ~1u, writers[32] = {};
		s32 total[32] = {};
		for (u32 i = 0; i < count; ++i)
		{
			const u32 code = ops[i].code, major = code >> 26, rs = (code >> 21) & 31, rt = (code >> 16) & 31;
			u32 reads, writes;
			if (ops[i].branch)
			{
				writes = major == 3 ? 1u << 31 : 0;
				if (major == 1 && rt >= 16) return false;
				if (major == 0 && (code & 63) == 9) return false;
			}
			else
			{
				if (StatusRead(code))
					writes = rt ? 1u << rt : 0;
				else
				{
					const OpKind k = Decode(code, reads, writes);
					if (k == OpOther)
					{
						if (code >> 26 == 0x33 || ((code >> 26) == 0 && (code & 63) == 0x0f))
							continue;
						return false;
					}
				}
				if ((major == 0x09 || major == 0x19) && rs == rt && rt)
				{
					written |= writes;
					total[rt] += s16(code & 0xffff);
					++writers[rt];
					continue;
				}
			}
			written |= writes;
			steps &= ~writes;
			for (u32 r = 1; r < 32; ++r)
				writers[r] += (writes >> r) & 1u;
		}
		steps &= written;

		enum Class : u8 { Fixed, Step, Compare, Rest, Stale };
		struct Value { Class cls; LoopPlace p; LoopTest test; bool set; };
		Value v[32];
		for (u32 r = 0; r < 32; ++r)
			v[r] = {((steps >> r) & 1u) ? Step : ((written >> r) & 1u) ? Stale : Fixed, {static_cast<u8>(r), 0}, {}, false};
		const auto moving = [&](const Value& a) { return a.cls == Step && total[a.p.reg] != 0; };
		const auto place = [&](u32 r, LoopPlace& p) {
			if (v[r].cls == Step) { p = v[r].p; return !moving(v[r]); }
			p = {static_cast<u8>(r), 0};
			return v[r].cls == Fixed && writers[r] <= 1;
		};
		struct Stored { u8 base; s32 imm; LoopPlace at; u32 major; Value value; };
		Stored stored[6];
		u32 stored_n = 0;
		bool good = true;
		for (u32 i = 0; i < count; ++i)
		{
			const u32 code = ops[i].code, major = code >> 26, rs = (code >> 21) & 31, rt = (code >> 16) & 31, rd = (code >> 11) & 31, funct = code & 63;
			const s32 imm = s16(code & 0xffff);
			if (ops[i].branch)
			{
				if (major == 3) v[31] = {Fixed, {31, 0}, {}, false};
				if (major == 2 || major == 3) continue;
				if (major == 0)
				{
					if (v[rs].cls == Stale) return false;
					good &= v[rs].cls == Fixed || (v[rs].cls == Step && !moving(v[rs]));
					continue;
				}
				if (major == 0x11) { good = false; continue; }
				const bool eq = (major & 0xe) == 4;
				if (v[rs].cls == Stale || (eq && v[rt].cls == Stale)) return false;
				const auto still = [&](u32 r) { return v[r].cls == Fixed || (v[r].cls == Step && !moving(v[r])); };
				if (still(rs) && (!eq || still(rt))) continue;
				if (out.tests == 4) { good = false; continue; }
				LoopTest t{};
				t.constant = true;
				if (eq)
				{
					const bool equal = (major & 1) == 0;
					const u32 a = still(rs) ? rt : rs, b = still(rs) ? rs : rt;
					if (!still(b)) { good = false; continue; }
					if (v[a].cls == Compare)
					{
						if (b) { good = false; continue; }
						const bool want = equal != ops[i].take;
						t = v[a].test;
						t.kind = want == v[a].set ? LoopTest::Less : LoopTest::NotLess;
						out.test[out.tests++] = t;
						continue;
					}
					if (v[a].cls != Step || equal == ops[i].take) { good = false; continue; }
					t.kind = LoopTest::NotEqual;
					t.value = v[a].p;
					t.constant = false;
					if (!place(b, t.limit)) { good = false; continue; }
					if (!b) { t.constant = true; t.limit.off = 0; }
					out.test[out.tests++] = t;
					continue;
				}
				if (v[rs].cls != Step) { good = false; continue; }
				t.value = v[rs].p;
				const bool lez = major == 6 || major == 7 || major == 0x16 || major == 0x17;
				const bool less = lez ? (major & 1) == 0 : (rt & 1) == 0;
				t.limit.off = lez ? 1 : 0;
				t.kind = less == ops[i].take ? LoopTest::Less : LoopTest::NotLess;
				out.test[out.tests++] = t;
				continue;
			}
			if (code >> 26 == 0x33 || (major == 0 && funct == 0x0f))
				continue;
			if (StatusRead(code))
			{
				if (rt) v[rt] = {Fixed, {static_cast<u8>(rt), 0}, {}, false};
				continue;
			}
			u32 reads, writes;
			const OpKind k = Decode(code, reads, writes);
			if (k == OpNop)
				continue;
			if (k == OpStore)
				reads = (rs ? 1u << rs : 0) | (major < 0x30 || major == 0x3f || major == 0x1f ? (rt ? 1u << rt : 0) : 0);
			for (u32 r = 1; r < 32; ++r)
				if (((reads >> r) & 1u) && v[r].cls == Stale)
					return false;
			if (k == OpLoad || k == OpStore)
			{
				u32 width;
				switch (major)
				{
					case 0x20: case 0x24: case 0x28: width = 1; break;
					case 0x21: case 0x25: case 0x29: width = 2; break;
					case 0x23: case 0x27: case 0x2b: width = 4; break;
					case 0x37: case 0x3f: width = 8; break;
					case 0x1e: case 0x1f: width = 16; break;
					default: width = 0; break;
				}
				LoopPlace p;
				if (!width || !place(rs, p))
				{
					good = false;
					if (writes) v[rt] = {Rest, {}, {}, false};
					continue;
				}
				p.off += imm;
				if (k == OpStore)
				{
					if (out.stores == 6) { good = false; continue; }
					out.store[out.stores++] = {p, static_cast<u8>(width), width == 16};
					stored[stored_n++] = {p.reg, p.off, p, major, v[rt]};
					continue;
				}
				const Stored* from = nullptr;
				for (u32 j = 0; j < stored_n; ++j)
					if (stored[j].at.reg == p.reg && stored[j].at.off == p.off)
						from = &stored[j];
				if (from && ((major == 0x37 && from->major == 0x3f) || (major == 0x1e && from->major == 0x1f)))
				{
					if (rt) v[rt] = from->value.cls == Fixed ? Value{Fixed, {static_cast<u8>(rt), 0}, {}, false} : Value{Rest, {}, {}, false};
					if (stored_n > 1 || out.loads == 8) good = false;
					continue;
				}
				if (out.loads == 8) { good = false; continue; }
				out.load[out.loads++] = {p, static_cast<u8>(width), width == 16};
				if (rt) v[rt] = {Fixed, {static_cast<u8>(rt), 0}, {}, false};
				continue;
			}
			const u32 dst = (major == 0) ? rd : rt;
			if ((major == 0x09 || major == 0x19) && v[rs].cls == Step)
			{
				v[dst] = {Step, {v[rs].p.reg, v[rs].p.off + imm}, {}, false};
				continue;
			}
			if (major == 0 && (funct == 0x2d || funct == 0x21 || funct == 0x25) && ((v[rs].cls == Step && !rt) || (v[rt].cls == Step && !rs)))
			{
				const Value copy = v[rt ? rt : rs];
				v[dst] = copy;
				continue;
			}
			bool fixed = true;
			for (u32 r = 1; r < 32; ++r)
				if ((reads >> r) & 1u)
					fixed &= v[r].cls == Fixed || (v[r].cls == Step && !moving(v[r]));
			if (fixed)
			{
				v[dst] = {Fixed, {static_cast<u8>(dst), 0}, {}, false};
				continue;
			}
			Value result{Rest, {}, {}, false};
			LoopTest t{};
			bool usable = false;
			if ((major == 0x0a || major == 0x0b) && v[rs].cls == Step)
			{
				t.value = v[rs].p;
				t.constant = true;
				t.limit.off = imm;
				t.is_unsigned = major == 0x0b;
				usable = true;
				result.set = true;
			}
			if (major == 0 && (funct == 0x2a || funct == 0x2b))
			{
				t.is_unsigned = funct == 0x2b;
				if (v[rs].cls == Step && moving(v[rs]) && place(rt, t.limit))
				{
					t.value = v[rs].p;
					usable = true;
					result.set = true;
				}
				else if (v[rt].cls == Step && moving(v[rt]) && place(rs, t.limit))
				{
					t.value = v[rt].p;
					t.plus_one = true;
					usable = true;
					result.set = false;
				}
			}
			if (usable)
			{
				result.cls = Compare;
				result.test = t;
			}
			v[dst] = result;
		}
		for (u32 r = 1; r < 32 && good; ++r)
			if (((steps >> r) & 1u) && total[r])
			{
				if (out.steps == 6) good = false;
				else out.step[out.steps++] = {static_cast<u8>(r), total[r]};
			}
		return good;
	}

	static __noinline u64 LoopPasses(const Loop& l, s64 slack, s64 charge, const vtlb_private::VTLBVirtual* V)
	{
		if (slack <= 2 * charge)
			return 0;
		u64 m = static_cast<u64>(slack - charge - 1) / static_cast<u64>(charge);
		using vtlb_private::VTLB_PAGE_BITS;
		const auto at = [](const LoopPlace& p) { return cpuRegs.GPR.r[p.reg].SD[0] + p.off; };
		for (u32 i = 0; i < l.steps; ++i)
		{
			const s64 x = cpuRegs.GPR.r[l.step[i].reg].SD[0];
			if (x < -0x7ff00000ll || x > 0x7ff00000ll)
				return 0;
			const s64 room = 0x7ff00000ll - (x < 0 ? -x : x);
			const s64 by = l.step[i].by < 0 ? -s64(l.step[i].by) : l.step[i].by;
			if (room < by * 2)
				return 0;
			m = std::min<u64>(m, room / by - 1);
		}
		for (u32 i = 0; i < l.tests; ++i)
		{
			const LoopTest& t = l.test[i];
			const s64 value = at(t.value);
			const s64 limit = (t.constant ? t.limit.off : at(t.limit)) + (t.plus_one ? 1 : 0);
			s64 by = 0;
			for (u32 k = 0; k < l.steps; ++k)
				if (l.step[k].reg == t.value.reg)
					by = l.step[k].by;
			if (limit != static_cast<s32>(limit) || !by)
				return 0;
			u64 stay;
			if (t.kind == LoopTest::NotEqual)
			{
				const s64 d = limit - value;
				if (d % by != 0 || d / by < 0)
					continue;
				stay = d / by;
			}
			else
			{
				if (t.is_unsigned && (value < 0 || limit < (t.plus_one ? 1 : 0)))
					return 0;
				if (t.is_unsigned && by < 0)
					m = std::min<u64>(m, value / -by);
				const bool less = t.kind == LoopTest::Less;
				if ((value < limit) != less)
					return 0;
				if (less == (by < 0))
					continue;
				stay = less ? (limit - value + by - 1) / by : (value - limit) / -by + 1;
			}
			if (stay < 2)
				return 0;
			m = std::min<u64>(m, stay - 1);
		}
		if (!m)
			return 0;
		const auto range = [&](const LoopAccess& a, u32& addr) {
			addr = static_cast<u32>(at(a.at));
			if (a.align16)
				addr &= ~15u;
			if (addr & (a.width - 1))
				return false;
			return !V[addr >> VTLB_PAGE_BITS].isHandler(addr);
		};
		uptr store[6];
		for (u32 i = 0; i < l.stores; ++i)
		{
			u32 a;
			if (!range(l.store[i], a))
				return 0;
			store[i] = V[a >> VTLB_PAGE_BITS].assumePtr(a);
		}
		for (u32 i = 0; i < l.loads; ++i)
		{
			u32 a;
			if (!range(l.load[i], a))
				return 0;
			const uptr p = V[a >> VTLB_PAGE_BITS].assumePtr(a);
			for (u32 k = 0; k < l.stores; ++k)
				if (p < store[k] + l.store[k].width && store[k] < p + l.load[i].width)
					return 0;
		}
		for (u32 i = 0; i < l.steps; ++i)
			cpuRegs.GPR.r[l.step[i].reg].SD[0] += static_cast<s64>(m) * l.step[i].by;
		return m;
	}

	struct ClosedLoop
	{
		const Block* block = nullptr;
		u64 stamp = 0;
		Loop loop;
	};
	static ClosedLoop s_closed[1024];
	static __fi ClosedLoop& ClosedLoopOf(u32 pc) { return s_closed[((pc >> 2) * 0x9E3779B1u) >> 22]; }

	static __fi void ClosedTaken(const Record* r, Context* c)
	{
		const Block* const b = c->block;
		const ClosedLoop& l = ClosedLoopOf(b->pc);
		if (l.block != b || l.stamp != b->stamp || cpuRegs.pc != b->pc || cpuRegs.branch || !s_closed_enabled ||
			!EECycleRate::IsDefault() || EmuConfig.Speedhacks.EECycleSkip != 0 || !NW_EE3_EVENTS_INLINE())
			return;
		if (b->generation && b->gen != b->generation->load(std::memory_order_relaxed))
			return;
		const s64 charge = static_cast<s64>((r + 1)->cycles) * c->mult + (EmuConfig.Speedhacks.WaitLoop ? 8 : 0);
		const s64 slack = static_cast<s64>((cpuRegs.nextEventCycle - cpuRegs.cycle) << 3) - cpuBlockCycles;
		const u64 m = LoopPasses(l.loop, slack, charge, NW_EE3_VMAP);
		if (!m)
			return;
		const u64 from = cpuRegs.cycle;
		const u64 t = (cpuRegs.cycle << 3) + cpuBlockCycles + m * static_cast<u64>(charge);
		cpuRegs.cycle = t >> 3;
		cpuBlockCycles = static_cast<u32>(t & 7);
		++s_lp_stats.ind_skips;
		s_lp_stats.ind_passes += m;
		s_lp_stats.cycles += cpuRegs.cycle - from;
	}

	template <BranchOp op, bool likely>
	static void BranchClosed(const Record* r, Context* c)
	{
		bool taken = true;
		if constexpr (op == BranchOp::Eq) taken = cpuRegs.GPR.r[r->rs].SD[0] == cpuRegs.GPR.r[r->rt].SD[0];
		if constexpr (op == BranchOp::Ne) taken = cpuRegs.GPR.r[r->rs].SD[0] != cpuRegs.GPR.r[r->rt].SD[0];
		if constexpr (op == BranchOp::Le) taken = cpuRegs.GPR.r[r->rs].SD[0] <= 0;
		if constexpr (op == BranchOp::Gt) taken = cpuRegs.GPR.r[r->rs].SD[0] > 0;
		if constexpr (op == BranchOp::Lt) taken = cpuRegs.GPR.r[r->rs].SD[0] < 0;
		if constexpr (op == BranchOp::Ge) taken = cpuRegs.GPR.r[r->rs].SD[0] >= 0;
		LoopBreak();
		if (!taken)
			[[clang::musttail]] return Branch<op, likely>(r, c);
		const u32 target = r->target;
		branch2 = cpuRegs.branch = 1;
		const Record* delay = r + 1;
		Publish(delay, c);
		cpuRegs.code = delay->raw;
		if (delay->raw)
		{
			c->in_delay = true;
			delay->handler(delay, c);
			c->in_delay = false;
		}
		NW_EE3_FINISH_BRANCH(target);
		UpdateBranchCycles();
		if (static_cast<s64>(cpuRegs.cycle + (cpuBlockCycles >> 3) - cpuRegs.nextEventCycle) < 0)
			ClosedTaken(r, c);
		else
			BranchEventTest(c);
		NW_EE3_CHAIN_TAKEN(c);
	}

	static Handler ResolveClosedBranch(u32 code)
	{
		switch (code >> 26)
		{
			case 1: switch ((code >> 16) & 31) {
				case 0: return BranchClosed<BranchOp::Lt, false>;
				case 1: return BranchClosed<BranchOp::Ge, false>;
				case 2: return BranchClosed<BranchOp::Lt, true>;
				case 3: return BranchClosed<BranchOp::Ge, true>;
				default: return nullptr;
			}
			case 4: return BranchClosed<BranchOp::Eq, false>;
			case 5: return BranchClosed<BranchOp::Ne, false>;
			case 6: return BranchClosed<BranchOp::Le, false>;
			case 7: return BranchClosed<BranchOp::Gt, false>;
			case 0x14: return BranchClosed<BranchOp::Eq, true>;
			case 0x15: return BranchClosed<BranchOp::Ne, true>;
			case 0x16: return BranchClosed<BranchOp::Le, true>;
			case 0x17: return BranchClosed<BranchOp::Gt, true>;
			default: return nullptr;
		}
	}

	static void BindClosedLoop(Block& b, u32 count)
	{
		if (!s_closed_enabled || count < 2 || b.verify)
			return;
		const u32 bi = count - 2;
		const u32 pc = b.records[0].pc;
		u32 reads, target;
		if (!IsBranchRecord(b.code[bi]) || !NWEEIdle::DecodeBranch(b.code[bi], b.records[bi].pc, reads, target) || target != pc || pc == 0x81fc0u)
			return;
		const Handler h = ResolveClosedBranch(b.code[bi]);
		if (!h)
			return;
		LoopOp ops[CAPACITY];
		u32 n = 0;
		for (u32 i = 0; i < count; ++i)
		{
			const u32 code = b.code[i];
			const bool branch = IsBranchRecord(code);
			ops[n++] = {b.records[i].pc, code, branch, i == bi};
			if (branch && i != bi && IsLikelyBranch(code))
				++i;
		}
		Loop loop;
		if (!LoopAnalyze(ops, n, loop))
			return;
		ClosedLoopOf(pc) = {&b, b.stamp, loop};
		b.records[bi].handler = h;
	}
