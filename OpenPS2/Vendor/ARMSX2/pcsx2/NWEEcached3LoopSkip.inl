// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
#if !defined(NW_NOJIT_EE_REC_EVENTS) || !NW_NOJIT_EE_REC_EVENTS
#error NW_NOJIT_EE_CACHED3_LOOPSKIP requires NW_NOJIT_EE_REC_EVENTS (event tests fire iff cycle >= nextEventCycle)
#endif
#if defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
#error NW_NOJIT_EE_CACHED3_LOOPSKIP and NW_NOJIT_EE_CACHED3_IDLE both own the idle branch variants
#endif
	struct LoopSkipState
	{
		alignas(16) GPRregs snap;
		u64 snap_t = 0;
		u64 snap_ev = 0;
		u32 expect = 0;
		u32 head = 0;
		u32 since = 0;
		bool valid = false;
		u32 fails = 0;
		u32 cool_head = 0, cool_left = 0;
		u32 restart_head = 0, restarts = 0;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
		u32 hops = 0;
#endif
	};
	static LoopSkipState s_lp;
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
	static bool LoopSkipQuietWord(u32 w)
	{
		return ((w >> 26) == 0 && (w & 63) == 0x0f) || StatusRead(w);
	}
#endif
	static Handler ResolveBranch(u32 code, bool delay_nop);
	struct LoopSkipStats { u64 closes, verified, skips, passes, cycles, ind_skips, ind_passes; };
	static LoopSkipStats s_lp_stats{};

	static constexpr u64 LOOPSKIP_MAX_D8 = 8 * 4096;
	static constexpr u32 LOOPSKIP_RESTARTS = 64;
	static bool s_lp_enabled = true;
#if defined(NW_NOJIT_EE_CACHED3_CLOSED_LOOPS) && NW_NOJIT_EE_CACHED3_CLOSED_LOOPS
	static bool s_closed_enabled = true;
#define NW_EE3_EVENTS_INLINE() (g_intEventTestShared == &_cpuEventTest_Shared<IopThreadMode::Off>)
#endif
	static constexpr u32 LOOPSKIP_FAILS = 32;
	static constexpr u32 LOOPSKIP_COOL = 4096;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL
	struct LoopHead { u32 head = 0; u16 left = 0; u8 fails = 0; };
	static LoopHead s_lp_heads[64];
	static __fi LoopHead& LoopHeadOf(u32 head) { return s_lp_heads[(head >> 2) & 63]; }
	static __fi bool LoopHeadCooling(u32 head)
	{
		LoopHead& h = LoopHeadOf(head);
		if (h.head != head || !h.left)
			return false;
		--h.left;
		return true;
	}
	static bool LoopHeadFailed(u32 head)
	{
		LoopHead& h = LoopHeadOf(head);
		if (h.head != head)
			h = LoopHead{head, 0, 0};
		if (++h.fails < LOOPSKIP_FAILS)
			return false;
		h.fails = 0;
		h.left = LOOPSKIP_COOL;
		return true;
	}
	static __fi void LoopHeadVerified(u32 head)
	{
		LoopHead& h = LoopHeadOf(head);
		if (h.head == head)
			h.fails = 0;
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	static u64 s_lp_breaks = 0;
	static bool MmiPure(u32 code);
	static __fi void LoopBreak() { s_lp.expect = 0; }
	static void LoopBreakCold() { s_lp.expect = 0; }
	static __fi void LoopTransferTo(u32 next, const Context* c)
	{
		if ((s_lp.expect & ~1u) == c->block->pc)
		{
			if (!(s_lp.expect & 1u))
				++s_lp_breaks;
			s_lp.expect = next | 1u;
			++s_lp.hops;
		}
		else
		{
			s_lp.expect = 0;
			++s_lp_breaks;
		}
	}
	static __fi void LoopForward(const Record* r, const Context* c)
	{
		s_lp.expect = c->block->pc == s_lp.expect ? r->target : 0;
	}
	static u32 s_lp_frac = 0;
	static u64 s_lp_sens = 0;
	static __fi void LoopChargeNote()
	{
		if (cpuBlockCycles - s_lp_frac - 1 < 7u)
			++s_lp_sens;
	}
	static __fi void LoopChargeSet() { s_lp_frac = cpuBlockCycles; }
#define NW_EE3_LOOP_CHARGE_NOTE() LoopChargeNote()
#define NW_EE3_LOOP_CHARGE_SET() LoopChargeSet()
	static __fi void LoopContinue(const Record* r, const Context* c) { LoopTransferTo(r->pc + 8, c); }
#else
#define NW_EE3_LOOP_CHARGE_NOTE() do {} while (0)
#define NW_EE3_LOOP_CHARGE_SET() do {} while (0)
	static __fi void LoopBreak() { s_lp.expect = 0; }
	static void LoopBreakCold() { s_lp.expect = 0; }
	static __fi void LoopForward(const Record* r, const Context* c)
	{
		s_lp.expect = c->block->pc == s_lp.expect ? r->target : 0;
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
	struct LoopVerify { alignas(16) GPRregs gpr; u64 t = 0; u64 left = 0; u64 ev = 0; u32 head = 0; bool armed = false; };
	static LoopVerify s_lv;
	struct LoopVerifyStats { u64 armed, ok, bad_cycle, bad_gpr, broken; };
	static LoopVerifyStats s_lv_stats{};
	static __noinline void LoopVerifyBroken()
	{
		++s_lv_stats.broken;
		s_lv.armed = false;
		Console.Error("@@NW_EE_LOOPSKIP_VERIFY@@ broken head=%08x pc=%08x cycle=%llu left=%llu", s_lv.head, cpuRegs.pc,
			static_cast<unsigned long long>(cpuRegs.cycle), static_cast<unsigned long long>(s_lv.left));
	}
	static bool LoopApply(u64 t_after, int x, u64 x_after, u64 passes)
	{
		if (!s_lv.armed)
		{
			std::memcpy(&s_lv.gpr, &cpuRegs.GPR, sizeof(GPRregs));
			if (x > 0)
				s_lv.gpr.r[x].UD[0] = x_after;
			s_lv.t = t_after;
			s_lv.left = passes;
			s_lv.head = s_lp.head;
			s_lv.ev = cpuRegs.lastEventCycle;
			s_lv.armed = true;
			++s_lv_stats.armed;
		}
		return false;
	}
	static void LoopVerifyClose(u64 t)
	{
		if (!s_lv.armed)
			return;
		if (cpuRegs.lastEventCycle != s_lv.ev)
		{
			LoopVerifyBroken();
			return;
		}
		if (--s_lv.left)
			return;
		s_lv.armed = false;
		if (t != s_lv.t)
		{
			++s_lv_stats.bad_cycle;
			Console.Error("@@NW_EE_LOOPSKIP_VERIFY@@ bad_cycle pc=%08x t=%llu predicted=%llu", cpuRegs.pc,
				static_cast<unsigned long long>(t), static_cast<unsigned long long>(s_lv.t));
		}
		else if (std::memcmp(&cpuRegs.GPR, &s_lv.gpr, sizeof(GPRregs)) != 0)
		{
			++s_lv_stats.bad_gpr;
			Console.Error("@@NW_EE_LOOPSKIP_VERIFY@@ bad_gpr pc=%08x", cpuRegs.pc);
		}
		else
			++s_lv_stats.ok;
	}
#else
	static __fi bool LoopApply(u64, int, u64, u64) { return true; }
#endif

	struct LoopInduction { const Block* block = nullptr; u64 stamp = 0; u32 bi = 0; s8 reg = -1; s8 step = 0; bool delay = false; };
	static LoopInduction s_lp_ind;

	static LoopInduction AnalyzeInduction(const Block& b, u32 bi)
	{
		LoopInduction out;
		out.block = &b;
		out.stamp = b.stamp;
		out.bi = bi;
		const u32 bcode = b.code[bi], bmajor = bcode >> 26;
		if (bmajor != 0x05 && bmajor != 0x15)
			return out;
		const u32 brs = (bcode >> 21) & 31, brt = (bcode >> 16) & 31;
		if ((brs == 0) == (brt == 0))
			return out;
		const u32 x = brs ? brs : brt;
		s32 step = 0, writer = -1;
		for (u32 i = 0; i <= bi + 1; ++i)
		{
			const u32 code = b.code[i];
			u32 reads = 0, writes = 0, target;
			if (NWEEIdle::DecodeBranch(code, b.records[i].pc, reads, target))
			{
				if (i != bi && (reads >> x) & 1u)
					return out;
				continue;
			}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
			if (MmiPure(code))
				return out;
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
			if (NWEEIdle::Decode(code, reads, writes) == NWEEIdle::OpStore)
				return out;
#endif
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
			if (StatusRead(code))
				return out;
#endif
			NWEEIdle::Decode(code, reads, writes);
			if ((writes >> x) & 1u)
			{
				const s32 imm = s16(code & 0xffff);
				if (writer >= 0 || (code >> 26) != 0x09 || ((code >> 21) & 31) != x || ((code >> 16) & 31) != x ||
					(imm != 1 && imm != -1))
					return out;
				writer = static_cast<s32>(i);
				step = imm;
				continue;
			}
			if ((reads >> x) & 1u)
				return out;
		}
		if (writer < 0 || writer == static_cast<s32>(bi))
			return out;
		out.reg = static_cast<s8>(x);
		out.step = static_cast<s8>(step);
		out.delay = writer == static_cast<s32>(bi + 1);
		return out;
	}


#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_SPIN) && NW_NOJIT_EE_CACHED3_LOOPSKIP_SPIN && \
	!(defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY)
	struct LoopSpinState
	{
		const Block* block = nullptr;
		u64 stamp = 0;
		u32 bi = 0;
		u32 mult = 0;
		bool wait_loop = false;
		u64 d = 0;
		u64 t = 0;
		u64 ev = 0;
		bool armed = false;
	};
	static LoopSpinState s_spin;

	static bool LoopSpinShape(const Block& b, u32 count, u32 bi)
	{
		u32 reads, target;
		if (bi + 1 >= count || !NWEEIdle::DecodeBranch(b.code[bi], b.records[bi].pc, reads, target) ||
			target != b.records[0].pc || target == 0x81fc0u)
			return false;
		for (u32 i = 0; i <= bi + 1; ++i)
			if (i != bi && b.code[i] != 0)
				return false;
		return true;
	}

	static __noinline bool LoopSpin(const Record* r, Context* c)
	{
		const Block* b = c->block;
		if (b->pc != r->target || cpuRegs.branch || cpuRegs.pc != r->target || (r + 1)->cycles * c->mult < 8 ||
			!EECycleRate::IsDefault() || EmuConfig.Speedhacks.EECycleSkip != 0 ||
			g_intEventTestShared != &_cpuEventTest_Shared<IopThreadMode::Off>)
			return false;
		const bool wait_loop = EmuConfig.Speedhacks.WaitLoop;
		if (s_spin.block != b || s_spin.stamp != b->stamp || s_spin.bi != r->index || s_spin.mult != c->mult ||
			s_spin.wait_loop != wait_loop)
		{
			s_spin = {};
			s_spin.block = b;
			s_spin.stamp = b->stamp;
			s_spin.bi = r->index;
			s_spin.mult = c->mult;
			s_spin.wait_loop = wait_loop;
		}
		u64 t = cpuRegs.cycle * 8 + cpuBlockCycles;
		if (!s_spin.d && s_spin.armed && cpuRegs.lastEventCycle == s_spin.ev && t > s_spin.t)
			s_spin.d = t - s_spin.t;
		const u64 limit = cpuRegs.nextEventCycle * 8;
		if (s_spin.d && limit > t)
		{
			if (const u64 m = (limit - 1 - t) / s_spin.d)
			{
				const u64 from = cpuRegs.cycle;
				t += m * s_spin.d;
				cpuRegs.cycle = t >> 3;
				cpuBlockCycles = static_cast<u32>(t & 7);
				++s_lp_stats.skips;
				s_lp_stats.passes += m;
				s_lp_stats.cycles += cpuRegs.cycle - from;
			}
		}
		s_spin.armed = true;
		s_spin.t = t;
		s_spin.ev = cpuRegs.lastEventCycle;
		s_lp.expect = s_lp.head = r->target;
		s_lp.valid = false;
		s_lp.restarts = 0;
		return true;
	}
#define NW_EE3_LOOP_SPIN 1
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	struct LoopOuterState
	{
		alignas(16) GPRregs snap;
		u64 snap_t = 0, snap_ev = 0, breaks = 0, sens = 0, inner = 0;
		u32 head = 0, since = 0, fails = 0, cool_head = 0, cool_left = 0;
		bool valid = false;
		bool has_snap = false;
	};
	static LoopOuterState s_lo;
	struct LoopOuterStats { u64 closes, verified, skips, passes, cycles; };
	static LoopOuterStats s_lo_stats{};

	static void LoopOuter(u32 target, bool live)
	{
		if (!live)
		{
			s_lo.valid = false;
			return;
		}
		u64 t = cpuRegs.cycle * 8 + cpuBlockCycles;
		const u64 inner = s_lp_stats.skips + s_lp_stats.ind_skips;
		const bool current = s_lo.valid && s_lo.breaks == s_lp_breaks && cpuRegs.lastEventCycle == s_lo.snap_ev && t > s_lo.snap_t &&
			s_lo.inner == inner;
		if (current && target == s_lo.head)
		{
			if (target == s_lp.head)
			{
				s_lo.valid = false;
				return;
			}
			++s_lo_stats.closes;
			if (s_lo.cool_left && s_lo.cool_head == target)
			{
				--s_lo.cool_left;
				return;
			}
			if (!s_lo.has_snap)
			{
				std::memcpy(&s_lo.snap, &cpuRegs.GPR, sizeof(GPRregs));
				s_lo.snap_t = t;
				s_lo.sens = s_lp_sens;
				s_lo.inner = inner;
				s_lo.since = 0;
				s_lo.has_snap = true;
				return;
			}
			if (EECycleRate::IsDefault() && EmuConfig.Speedhacks.EECycleSkip == 0 &&
				g_intEventTestShared == &_cpuEventTest_Shared<IopThreadMode::Off>)
			{
				const u32 k = ++s_lo.since;
				const u64 d = t - s_lo.snap_t;
				const bool exact_t = s_lo.sens == s_lp_sens;
				if ((d & 7) != 0 && !exact_t)
				{
					if (k < 8)
						return;
				}
				else if (d <= LOOPSKIP_MAX_D8 * k && std::memcmp(&cpuRegs.GPR, &s_lo.snap, sizeof(GPRregs)) == 0)
				{
					++s_lo_stats.verified;
					s_lo.fails = 0;
					const u64 limit = cpuRegs.nextEventCycle * 8;
					const u64 m = limit > t ? (limit - 1 - t) / d : 0;
					if (m && LoopApply(t + m * d, -1, 0, m * k))
					{
						t += m * d;
						cpuRegs.cycle = t >> 3;
						cpuBlockCycles = static_cast<u32>(t & 7);
						s_lp_frac = cpuBlockCycles;
						++s_lo_stats.skips;
						s_lo_stats.passes += m * k;
						s_lo_stats.cycles += (m * d) >> 3;
					}
					s_lo.snap_t = t;
					s_lo.sens = s_lp_sens;
					s_lo.since = 0;
					return;
				}
				if (++s_lo.fails >= LOOPSKIP_FAILS)
				{
					s_lo.fails = 0;
					s_lo.cool_head = target;
					s_lo.cool_left = LOOPSKIP_COOL;
					s_lo.valid = false;
					return;
				}
			}
		}
		else if (current && target > s_lo.head)
			return;
		s_lo.has_snap = current && target <= s_lo.head;
		if (s_lo.has_snap)
			std::memcpy(&s_lo.snap, &cpuRegs.GPR, sizeof(GPRregs));
		s_lo.snap_t = t;
		s_lo.snap_ev = cpuRegs.lastEventCycle;
		s_lo.breaks = s_lp_breaks;
		s_lo.sens = s_lp_sens;
		s_lo.inner = inner;
		s_lo.head = target;
		s_lo.since = 0;
		s_lo.valid = true;
	}
#endif

	static __noinline void LoopBackedge(const Record* r, Context* c)
	{
		const u32 target = r->target;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
		const u32 hops = s_lp.hops;
		s_lp.hops = 0;
#endif
		if (c->block->pc != s_lp.expect || target != s_lp.head || cpuRegs.branch || cpuRegs.pc != target)
		{
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
			if (s_lv.armed)
				LoopVerifyBroken();
#endif
#if !(defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL)
			if (target != s_lp.head)
				s_lp.fails = 0;
#endif
			if (target == s_lp.restart_head)
			{
				if (++s_lp.restarts >= LOOPSKIP_RESTARTS)
				{
					s_lp.restarts = 0;
					const_cast<Record*>(r)->handler = ResolveBranch(r->raw, (r + 1)->raw == 0);
				}
			}
			else
			{
				s_lp.restart_head = target;
				s_lp.restarts = 1;
			}
			s_lp.expect = s_lp.head = target;
			s_lp.valid = false;
			return;
		}
		s_lp.restarts = 0;
		s_lp.expect = target;
		++s_lp_stats.closes;
		u64 t = cpuRegs.cycle * 8 + cpuBlockCycles;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
		LoopVerifyClose(t);
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL
		if (LoopHeadCooling(target)) [[unlikely]]
			return;
#else
		if (s_lp.cool_left && s_lp.cool_head == target) [[unlikely]]
		{
			--s_lp.cool_left;
			return;
		}
#endif
		if (s_lp.valid && t > s_lp.snap_t && cpuRegs.lastEventCycle == s_lp.snap_ev &&
			EECycleRate::IsDefault() && EmuConfig.Speedhacks.EECycleSkip == 0 &&
			g_intEventTestShared == &_cpuEventTest_Shared<IopThreadMode::Off>)
		{
			const u32 k = ++s_lp.since;
			const u64 d = t - s_lp.snap_t;
			if ((d & 7) != 0)
			{
				if (k < 8)
					return;
			}
			else if (d <= LOOPSKIP_MAX_D8 * k)
			{
				const u64 dc = d >> 3;
				const s64 gap = static_cast<s64>(cpuRegs.nextEventCycle - cpuRegs.cycle);
				const u64 m_event = gap > 0 ? static_cast<u64>(gap - 1) / dc : 0;
				if (std::memcmp(&cpuRegs.GPR, &s_lp.snap, sizeof(GPRregs)) == 0)
				{
					++s_lp_stats.verified;
					s_lp.fails = 0;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL
					LoopHeadVerified(target);
#endif
					if (m_event && LoopApply(t + m_event * d, -1, 0, m_event * k))
					{
						cpuRegs.cycle += m_event * dc;
						t += m_event * d;
						++s_lp_stats.skips;
						s_lp_stats.passes += m_event * k;
						s_lp_stats.cycles += m_event * dc;
					}
					s_lp.snap_t = t;
					s_lp.since = 0;
					return;
				}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
				if (c->block->pc == target && hops == 0)
#else
				if (c->block->pc == target)
#endif
				{
					const u32 bi = r->index;
					if (s_lp_ind.block != c->block || s_lp_ind.stamp != c->block->stamp || s_lp_ind.bi != bi)
						s_lp_ind = AnalyzeInduction(*c->block, bi);
					const int x = s_lp_ind.reg;
					if (x > 0)
					{
						GPR_reg& cur = cpuRegs.GPR.r[x];
						const GPR_reg old = s_lp.snap.r[x];
						const u32 step = static_cast<u32>(static_cast<s32>(s_lp_ind.step));
						const s64 expected = static_cast<s32>(old.UL[0] + k * step);
						s_lp.snap.r[x] = cur;
						const bool others = std::memcmp(&cpuRegs.GPR, &s_lp.snap, sizeof(GPRregs)) == 0;
						s_lp.snap.r[x] = old;
						if (others && cur.UD[1] == old.UD[1] && cur.SD[0] == expected)
						{
							++s_lp_stats.verified;
							s_lp.fails = 0;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL
							LoopHeadVerified(target);
#endif
							const u32 x0 = cur.UL[0];
							const u32 to_zero = step == 1 ? 0u - x0 : x0;
							const u64 p_exit = s_lp_ind.delay ? u64(to_zero) : (to_zero ? u64(to_zero) - 1 : 0);
							const u64 m_exit = p_exit / k;
							const u64 m = m_event < m_exit ? m_event : m_exit;
							const u64 x_after = static_cast<u64>(static_cast<s64>(static_cast<s32>(x0 + static_cast<u32>(m * k) * step)));
							if (m && LoopApply(t + m * d, x, x_after, m * k))
							{
								cur.UD[0] = x_after;
								cpuRegs.cycle += m * dc;
								t += m * d;
								++s_lp_stats.ind_skips;
								s_lp_stats.ind_passes += m * k;
								s_lp_stats.cycles += m * dc;
							}
							std::memcpy(&s_lp.snap, &cpuRegs.GPR, sizeof(GPRregs));
							s_lp.snap_t = t;
							s_lp.since = 0;
							return;
						}
					}
				}
			}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL
			if (LoopHeadFailed(target))
#else
			if (++s_lp.fails >= LOOPSKIP_FAILS)
#endif
			{
				s_lp.fails = 0;
				s_lp.cool_head = target;
				s_lp.cool_left = LOOPSKIP_COOL;
				s_lp.valid = false;
				return;
			}
		}
		s_lp.valid = true;
		s_lp.snap_t = t;
		s_lp.snap_ev = cpuRegs.lastEventCycle;
		s_lp.since = 0;
		std::memcpy(&s_lp.snap, &cpuRegs.GPR, sizeof(GPRregs));
	}

	static void LoopReset()
	{
		s_lp_enabled = Host::GetBoolSettingValue("EmuCore/Speedhacks", "NWEELoopSkip", true);
#if defined(NW_NOJIT_EE_CACHED3_CLOSED_LOOPS) && NW_NOJIT_EE_CACHED3_CLOSED_LOOPS
		s_closed_enabled = s_lp_enabled && Host::GetBoolSettingValue("EmuCore/Speedhacks", "NWEEClosedLoops", true);
#endif
		s_lp.expect = 0;
		s_lp.restarts = 0;
		s_lp.valid = false;
		s_lp.cool_left = 0;
		s_lp.fails = 0;
		s_lp_ind = {};
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL) && NW_NOJIT_EE_CACHED3_LOOPSKIP_COOL
		for (LoopHead& h : s_lp_heads)
			h = {};
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
		s_lp.hops = 0;
		s_lo.valid = false;
		s_lo.cool_left = 0;
		s_lo.fails = 0;
		++s_lp_breaks;
#endif
#if defined(NW_EE3_LOOP_SPIN)
		s_spin = {};
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
		s_lv.armed = false;
#endif
	}

	static __fi void LoopTaken(const Record* r, Context* c)
	{
		if (r->target > r->pc)
			LoopForward(r, c);
		else
			LoopBackedge(r, c);
	}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
	static void LoopNestPassed(u32 head, bool skipped);
#endif
	static __noinline void LoopBackedgeNest(const Record* r, Context* c)
	{
		const u32 target = r->target;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
		const u64 skips = s_lp_stats.skips + s_lp_stats.ind_skips + s_lo_stats.skips;
#endif
		const bool live = (s_lp.expect & ~1u) == c->block->pc && !cpuRegs.branch && cpuRegs.pc == target;
		if (!live || !(s_lp.expect & 1u))
		{
			++s_lp_breaks;
			s_lo.valid = false;
		}
		else if (target != s_lp.head)
			LoopOuter(target, true);
		s_lp.expect &= ~1u;
		LoopBackedge(r, c);
		if (s_lp.expect)
			s_lp.expect |= 1u;
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
		LoopNestPassed(target, s_lp_stats.skips + s_lp_stats.ind_skips + s_lo_stats.skips != skips);
#endif
	}
	static __fi void LoopTakenNest(const Record* r, Context* c)
	{
		if (r->target > r->pc)
			LoopTransferTo(r->target, c);
		else
			LoopBackedgeNest(r, c);
	}
#endif
#endif
