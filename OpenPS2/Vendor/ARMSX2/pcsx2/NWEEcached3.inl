// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#if !defined(__clang__) || !__has_attribute(musttail)
#error "NW_NOJIT_EE_CACHED3 requires clang::musttail"
#endif

#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
#if !(defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN) || !(defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS)
#error "NW_NOJIT_EE_CACHED3_BATCH3 requires GENERIC_LEAN and BRANCH_RECORDS"
#endif
#endif

#if !(defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN) || !(defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH) || !(defined(NW_NOJIT_EE_CACHED3_VERIFY_SUCC) && NW_NOJIT_EE_CACHED3_VERIFY_SUCC)
#error "NW_NOJIT_EE_CACHED3_LEAN_EXIT requires BRANCH_LEAN, LINK_EPOCH and VERIFY_SUCC"
#endif

namespace NoJITImprovements::Cached2::Cached3
{
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
#if !(defined(NW_NOJIT_EE_CACHED3_COP1) && NW_NOJIT_EE_CACHED3_COP1) || !(defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES)
#error "NW_NOJIT_EE_CACHED3_COP1_DIRECT requires COP1 and EE_FPU_CORES"
#endif
	static __fi bool Cop1Environment()
	{
		u64 fpcr;
		asm volatile("mrs %0, fpcr" : "=r"(fpcr));
		return !(fpcr & 0x9f00u);
	}
#endif
	static __fi GPR_reg& Gpr(u8 twice)
	{
		return *reinterpret_cast<GPR_reg*>(reinterpret_cast<u64*>(&cpuRegs.GPR.r[0]) + twice);
	}
	struct Context
	{
		const Block* block;
		u32 mult, charged;
#if defined(NW_NOJIT_EE_CACHED3_CTX_VMAP) && NW_NOJIT_EE_CACHED3_CTX_VMAP
		const vtlb_private::VTLBVirtual* vmap;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN
		u32 lean_target;
		bool lean_ended = false;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
		bool cop1_environment;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
		alignas(2) bool refresh_chain = false;
		bool special = false;
		__fi bool Irregular() const
		{
			u16 both;
			std::memcpy(&both, &refresh_chain, sizeof(both));
			return both != 0;
		}
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		u64 stamp = 0;
#endif
#endif
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		bool in_delay = false;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
		u8 cop2_environment;
#else
		bool cop2_environment;
#endif
#endif
	};

#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
	static __fi u8 Cop2Environment();
#else
	static __fi bool Cop2Environment();
#endif
#endif

	static __fi bool SpecialTiming()
	{
		return !EECycleRate::IsDefault() || EmuConfig.Speedhacks.EECycleSkip != 0 || !EmuConfig.Speedhacks.WaitLoop || Cpu != &intCpu;
	}
#define NW_EE3_ENTER(exit, target_pc) do { \
		const Successor& edge = c->block->exits[exit]; \
		u64 key; \
		static_assert(offsetof(Successor, epoch) == offsetof(Successor, pc) + sizeof(u32)); \
		std::memcpy(&key, &edge.pc, sizeof(key)); \
		if (key == (static_cast<u64>(s_link_epoch.load(std::memory_order_relaxed)) << 32 | (target_pc))) [[likely]] \
		{ \
			const Block* const next = edge.block; \
			const Record* const first = next->records; \
			c->block = next; \
			c->charged = 0; \
			[[clang::musttail]] return first->handler(first, c); \
		} } while (0)

#if defined(NW_NOJIT_EE_CACHED3_CTX_VMAP) && NW_NOJIT_EE_CACHED3_CTX_VMAP
#define NW_EE3_VMAP c->vmap
#else
#define NW_EE3_VMAP vtlb_private::vtlbdata.vmap
#endif
#if defined(NW_NOJIT_EE_CACHED3_SP_BASE) && NW_NOJIT_EE_CACHED3_SP_BASE
#define NW_EE3_SP_PARAM , bool sp = false
#define NW_EE3_BASE(r, sp) (sp ? cpuRegs.GPR.n.sp.UL[0] : static_cast<u32>(Gpr((r)->gs).UD[0]))
#else
#define NW_EE3_SP_PARAM
#define NW_EE3_BASE(r, sp) static_cast<u32>(Gpr((r)->gs).UD[0])
#endif

#if defined(NW_NOJIT_EE_CACHED3_CHAIN) && NW_NOJIT_EE_CACHED3_CHAIN
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
	static __fi void ChainEnter(const Record* r, Context* c)
	{
#if defined(NW_NOJIT_EE_ENTRY_STATS) && NW_NOJIT_EE_ENTRY_STATS
		NoteEntry(c->block);
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
		if (c->refresh_chain) [[unlikely]]
		{
			c->mult = 2 - ((cpuRegs.CP0.n.Config >> 18) & 1);
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
			c->cop1_environment = Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
			c->cop2_environment = Cop2Environment();
#endif
			c->special = SpecialTiming();
			c->refresh_chain = false;
		}
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		c->stamp = c->block->stamp;
#endif
		c->charged = 0;
#else
		c->mult = 2 - ((cpuRegs.CP0.n.Config >> 18) & 1);
		c->charged = 0;
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
		c->cop1_environment = Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
		c->cop2_environment = Cop2Environment();
#endif
#endif
		[[clang::musttail]] return r->handler(r, c);
	}

#if defined(NW_NOJIT_EE_CACHED3_JUMP_CACHE) && NW_NOJIT_EE_CACHED3_JUMP_CACHE
	struct JumpEntry
	{
		const Block* block;
		u32 pc;
		u32 epoch;
	};
	alignas(64) static JumpEntry s_jump_cache[4096];
#endif

#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
	static __fi u32 LinkEpoch(const Block* b, u32 epoch)
	{
		return b && b->verify ? ~epoch : epoch;
	}
#endif

	template <u32 exit>
	static __noinline __attribute__((cold)) void ChainNextSlow(const Record*, Context* c)
	{
		Successor& slot = c->block->exits[exit];
		const u32 pc = cpuRegs.pc;
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		const u32 epoch = s_link_epoch.load(std::memory_order_relaxed);
#endif
#if defined(NW_NOJIT_EE_CACHED3_JUMP_CACHE) && NW_NOJIT_EE_CACHED3_JUMP_CACHE
		JumpEntry& jump = s_jump_cache[(pc >> 2) & 4095u];
		const Block* nb;
		if (jump.epoch == epoch && jump.pc == pc && jump.block)
		{
			nb = jump.block;
			if (nb->successor_mru)
				*nb->successor_mru = nb->successor_way;
		}
		else
		{
			nb = Lookup(pc);
			if (nb && !nb->verify)
				jump = JumpEntry{nb, pc, epoch};
		}
#else
		const Block* nb = Lookup(pc);
#endif
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		RememberSuccessor(slot, nb, pc, LinkEpoch(nb, epoch));
#else
		RememberSuccessor(slot, nb, pc);
#endif
		if (!nb)
			return;
		c->block = nb;
		[[clang::musttail]] return ChainEnter(nb->records, c);
	}

#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SUCC) && NW_NOJIT_EE_CACHED3_VERIFY_SUCC
	template <u32 exit>
	static __noinline __attribute__((cold)) void ChainVerify(const Record*, Context* c)
	{
		Successor& slot = c->block->exits[exit];
		const u32 pc = cpuRegs.pc;
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		const u32 epoch = s_link_epoch.load(std::memory_order_relaxed);
#endif
		const Block* nb = slot.block;
		switch (VerifySuccessor(nb))
		{
			case VerifyResult::Hit:
				break;
			case VerifyResult::Retry:
				[[clang::musttail]] return ChainNextSlow<exit>(nullptr, c);
			case VerifyResult::Rebuilt:
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
				RememberSuccessor(slot, nb, pc, LinkEpoch(nb, epoch));
#else
				RememberSuccessor(slot, nb, pc);
#endif
				if (!nb)
					return;
				break;
		}
		c->block = nb;
		[[clang::musttail]] return ChainEnter(nb->records, c);
	}
#endif

	template <u32 exit>
	static __noinline void ChainNext(const Record*, Context* c)
	{
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		Successor& slot = c->block->exits[exit];
		const u32 pc = cpuRegs.pc;
		const u32 epoch = s_link_epoch.load(std::memory_order_relaxed);
		if (slot.epoch == ~epoch && slot.pc == pc && slot.block)
		{
			[[clang::musttail]] return ChainVerify<exit>(nullptr, c);
		}
		if (slot.epoch == epoch && slot.pc == pc && slot.block)
		{
			const Block* nb = slot.block;
#if !(defined(NW_NOJIT_EE_CACHED3_LINK_NOREF) && NW_NOJIT_EE_CACHED3_LINK_NOREF)
			if (nb != c->block && nb->successor_mru)
				*nb->successor_mru = nb->successor_way;
#endif
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SUCC) && NW_NOJIT_EE_CACHED3_VERIFY_SUCC
			if (nb->verify) [[unlikely]]
			{
				[[clang::musttail]] return ChainVerify<exit>(nullptr, c);
			}
#endif
			c->block = nb;
			[[clang::musttail]] return ChainEnter(nb->records, c);
		}
#else
		const Successor& slot = c->block->exits[exit];
		const u32 pc = cpuRegs.pc;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
		if constexpr (exit != 1)
#else
		if constexpr (exit == 0)
#endif
		{
			const Block* b = c->block;
			if (pc == b->pc && c->stamp == b->stamp && !b->verify &&
				b->vmv == NW_EE3_VMAP[pc >> vtlb_private::VTLB_PAGE_BITS].raw() &&
				(!b->generation || b->gen == b->generation->load(std::memory_order_relaxed)))
			{
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
				slot = Successor{b, b->stamp, pc, epoch};
#endif
				[[clang::musttail]] return ChainEnter(b->records, c);
			}
		}
#endif
		const Block* nb = TrySuccessor(slot, pc, NW_EE3_VMAP[pc >> vtlb_private::VTLB_PAGE_BITS].raw());
		if (!nb)
		{
			[[clang::musttail]] return ChainNextSlow<exit>(nullptr, c);
		}
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		slot.epoch = LinkEpoch(nb, epoch);
#endif
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SUCC) && NW_NOJIT_EE_CACHED3_VERIFY_SUCC
		if (nb->verify) [[unlikely]]
		{
			[[clang::musttail]] return ChainVerify<exit>(nullptr, c);
		}
#endif
		c->block = nb;
		[[clang::musttail]] return ChainEnter(nb->records, c);
	}
#else
	static void ChainNext(const Record*, Context* c)
	{
		const Block* nb = Lookup(cpuRegs.pc);
		if (!nb)
			return;
		c->block = nb;
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
		if (c->refresh_chain) [[unlikely]]
		{
			c->mult = 2 - ((cpuRegs.CP0.n.Config >> 18) & 1);
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
			c->cop1_environment = Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
			c->cop2_environment = Cop2Environment();
#endif
			c->special = SpecialTiming();
			c->refresh_chain = false;
		}
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		c->stamp = c->block->stamp;
#endif
		c->charged = 0;
#else
		c->mult = 2 - ((cpuRegs.CP0.n.Config >> 18) & 1);
		c->charged = 0;
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
		c->cop1_environment = Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
		c->cop2_environment = Cop2Environment();
#endif
#endif
		[[clang::musttail]] return nb->records[0].handler(nb->records, c);
	}
#endif
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
#define NW_EE3_CHAIN(c) do { [[clang::musttail]] return ChainNext<1>(nullptr, c); } while (0)
#define NW_EE3_CHAIN_TAKEN(c) do { [[clang::musttail]] return ChainNext<0>(nullptr, c); } while (0)
#else
#define NW_EE3_CHAIN(c) do { [[clang::musttail]] return ChainNext(r, c); } while (0)
#define NW_EE3_CHAIN_TAKEN(c) NW_EE3_CHAIN(c)
#endif
#else
#define NW_EE3_CHAIN(c) return
#define NW_EE3_CHAIN_TAKEN(c) return
#endif

#if (defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE) || (defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS)
#include "NWEEcached3Idle.inl"
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
#include "NWEEcached3LoopSkip.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN
	static __fi void Publish(const Record* r, Context* c)
	{
		cpuBlockCycles += (r->cycles - c->charged) * c->mult;
		c->charged = r->cycles;
		if (r->code_index == CAPACITY)
			cpuRegs.pc = r->next_pc;
		else
			std::memcpy(&cpuRegs.pc, &r->next_pc, sizeof(u64));
	}
#else
	static __noinline __attribute__((cold)) void Publish(const Record* r, Context* c)
	{
		cpuBlockCycles += (r->cycles - c->charged) * c->mult;
		c->charged = r->cycles;
		cpuRegs.pc = r->pc + 4;
		if (r->code_index != CAPACITY)
			cpuRegs.code = c->block->code[r->code_index];
	}
#endif

	static __fi void LeanPosition(u32 pc, u32 code)
	{
		const u64 both = static_cast<u64>(code) << 32 | pc;
		std::memcpy(&cpuRegs.pc, &both, sizeof(both));
	}

	static __fi bool LeanRests(const Record* r, u32 target, bool nop)
	{
		return target == r->pc + 8 || target == 0x81fc0 || (nop && target == r->pc + 4);
	}

	static __fi bool LeanSettle(const Record* delay, Context* c, u32 target, bool again)
	{
		const u32 charge = cpuBlockCycles + (delay->cycles - c->charged) * c->mult;
		const u32 cycles = charge >> 3;
		const u64 cycle = cpuRegs.cycle + (cycles < 1 ? 1 : cycles) + again;
		cpuBlockCycles = charge & 7;
		cpuRegs.cycle = cycle;
		intLastBranchTo = target;
		return static_cast<s64>(cycle - cpuRegs.nextEventCycle) >= 0;
	}

#define NW_EE3_NEXT() do { ++r; [[clang::musttail]] return r->handler(r, c); } while (0)

#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
	namespace GenericStats
	{
		struct Slot { const OPCODE* op; u64 count; u64 prev; };
		static constexpr u32 SLOTS = 1024;
		static Slot s_slots[SLOTS];
		static u64 s_total, s_memslow, s_overflow, s_prev_total, s_prev_memslow, s_prev_overflow;
		static __fi void Hit(const OPCODE* op)
		{
			++s_total;
			u32 h = static_cast<u32>((reinterpret_cast<uptr>(op) >> 3) * 0x9E3779B1u) >> 22;
			for (u32 probe = 0; probe < 16; ++probe, h = (h + 1) & (SLOTS - 1))
			{
				Slot& sl = s_slots[h];
				if (sl.op == op) { ++sl.count; return; }
				if (!sl.op) { sl.op = op; sl.count = 1; return; }
			}
			++s_overflow;
		}
	}
#endif

	static void Nop(const Record* r, Context* c)
	{
		NW_EE3_NEXT();
	}

#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
	static void StatusMove(const Record* r, Context* c)
	{
		Gpr(r->gt).SD[0] = static_cast<s32>(cpuRegs.CP0.r[12] & 0xf0c79c1fu);
		NW_EE3_NEXT();
	}
#endif

	static void End(const Record* r, Context* c)
	{
		Publish(r, c);
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		if (c->in_delay)
			return;
#endif
		if (!c->Irregular()) [[likely]]
			NW_EE3_ENTER(1, r->next_pc);
		NW_EE3_CHAIN(c);
	}

	static void Generic(const Record* r, Context* c)
	{
		Publish(r, c);
		const OPCODE& op = *c->block->ops[r->index];
#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
		GenericStats::Hit(&op);
#endif
		op.interpret();
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
		c->refresh_chain = true;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
		c->cop1_environment = Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
		c->cop2_environment = Cop2Environment();
#endif
		if ((op.flags & IS_BRANCH) || cpuRegs.pc != r->pc + 4)
			return;
		if ((op.flags & IS_STORE) && PageChanged(*c->block)) [[unlikely]]
			return;
		NW_EE3_NEXT();
	}

#if defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN
	template <u32 flags>
	static void GenericLean(const Record* r, Context* c)
	{
#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
		GenericStats::Hit(c->block->ops[r->index]);
#endif
		cpuBlockCycles += (r->cycles - c->charged) * c->mult;
		c->charged = r->cycles;
		static_assert(offsetof(cpuRegisters, code) == offsetof(cpuRegisters, pc) + sizeof(u32));
		std::memcpy(&cpuRegs.pc, &r->next_pc, sizeof(u64));
		r->interpret();
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
		c->refresh_chain = true;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
		c->cop1_environment = Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
		c->cop2_environment = Cop2Environment();
#endif
		if constexpr (flags & IS_BRANCH)
			return;
		if (cpuRegs.pc != r->next_pc)
			return;
		if constexpr (flags & IS_STORE)
			if (PageChanged(*c->block)) [[unlikely]]
				return;
		NW_EE3_NEXT();
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN
	template <bool store>
#if defined(NW_NOJIT_EE_CACHED3_MEMSLOW_OUTLINE) && NW_NOJIT_EE_CACHED3_MEMSLOW_OUTLINE
	__noinline
#endif
	static void MemorySlow(const Record* r, Context* c)
	{
#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
		++GenericStats::s_memslow;
#endif
#if (defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE) || (defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS)
		s_nw_ee_slow = true;
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
		LoopBreak();
#endif
		[[clang::musttail]] return GenericLean<store ? IS_STORE : 0>(r, c);
#define NW_EE3_MEMORY_SLOW MemorySlow<store>
	}
#else
#define NW_EE3_MEMORY_SLOW Generic
#endif

#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
#include "NWEEcached3Branches.inl"
#endif

#if (defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE) || (defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS)
#include "NWEEcached3IdleBuild.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
#include "NWEEcached3Cop2.inl"
#endif

	enum class Op
	{
		Sll, Srl, Sra, Sllv, Srlv, Srav, Dsll, Dsrl, Dsra, Dsll32, Dsrl32, Dsra32,
		Dsllv, Dsrlv, Dsrav, Addiu, Daddiu, Addu, Daddu, Subu, Dsubu,
		And, Or, Xor, Nor, Andi, Ori, Xori, Lui, Slt, Sltu, Slti, Sltiu, Movz, Movn,
		Mfhi, Mflo, Mthi, Mtlo, Mfhi1, Mflo1, Mthi1, Mtlo1
	};

	template <Op kind, bool zero_rs = false>
	static void Pure(const Record* r, Context* c)
	{
		const u64 rs = zero_rs ? 0 : Gpr(r->gs).UD[0];
		const u64 rt = Gpr(r->gt).UD[0];
		u64 result = 0;
		switch (kind)
		{
			case Op::Sll: result = s64(s32(u32(rt) << r->sa)); break;
			case Op::Srl: result = s64(s32(u32(rt) >> r->sa)); break;
			case Op::Sra: result = s64(s32(rt) >> r->sa); break;
			case Op::Sllv: result = s64(s32(u32(rt) << (rs & 31))); break;
			case Op::Srlv: result = s64(s32(u32(rt) >> (rs & 31))); break;
			case Op::Srav: result = s64(s32(rt) >> (rs & 31)); break;
			case Op::Dsll: result = rt << r->sa; break;
			case Op::Dsrl: result = rt >> r->sa; break;
			case Op::Dsra: result = s64(rt) >> r->sa; break;
			case Op::Dsll32: result = rt << (r->sa + 32); break;
			case Op::Dsrl32: result = rt >> (r->sa + 32); break;
			case Op::Dsra32: result = s64(rt) >> (r->sa + 32); break;
			case Op::Dsllv: result = rt << (rs & 63); break;
			case Op::Dsrlv: result = rt >> (rs & 63); break;
			case Op::Dsrav: result = s64(rt) >> (rs & 63); break;
			case Op::Addiu: result = s64(s32(u32(rs) + u32(s32(s16(r->imm))))); break;
			case Op::Daddiu: result = rs + u64(s64(s16(r->imm))); break;
			case Op::Addu: result = s64(s32(u32(rs) + u32(rt))); break;
			case Op::Daddu: result = rs + rt; break;
			case Op::Subu: result = s64(s32(u32(rs) - u32(rt))); break;
			case Op::Dsubu: result = rs - rt; break;
			case Op::And: result = rs & rt; break;
			case Op::Or: result = rs | rt; break;
			case Op::Xor: result = rs ^ rt; break;
			case Op::Nor: result = ~(rs | rt); break;
			case Op::Andi: result = rs & r->imm; break;
			case Op::Ori: result = rs | r->imm; break;
			case Op::Xori: result = rs ^ r->imm; break;
			case Op::Lui: result = s64(s32(u32(r->imm) << 16)); break;
			case Op::Slt: result = s64(rs) < s64(rt); break;
			case Op::Sltu: result = rs < rt; break;
			case Op::Slti: result = s64(rs) < s64(s16(r->imm)); break;
			case Op::Sltiu: result = rs < u64(s64(s16(r->imm))); break;
			case Op::Movz:
				if (rt) { NW_EE3_NEXT(); }
				result = rs; break;
			case Op::Movn:
				if (!rt) { NW_EE3_NEXT(); }
				result = rs; break;
			case Op::Mfhi: result = cpuRegs.HI.UD[0]; break;
			case Op::Mflo: result = cpuRegs.LO.UD[0]; break;
			case Op::Mfhi1: result = cpuRegs.HI.UD[1]; break;
			case Op::Mflo1: result = cpuRegs.LO.UD[1]; break;
			case Op::Mthi: cpuRegs.HI.UD[0] = rs; NW_EE3_NEXT();
			case Op::Mtlo: cpuRegs.LO.UD[0] = rs; NW_EE3_NEXT();
			case Op::Mthi1: cpuRegs.HI.UD[1] = rs; NW_EE3_NEXT();
			case Op::Mtlo1: cpuRegs.LO.UD[1] = rs; NW_EE3_NEXT();
		}
		Gpr(r->gd).UD[0] = result;
		NW_EE3_NEXT();
	}

	template <u32 major, bool discard = false NW_EE3_SP_PARAM>
	static void Memory(const Record* r, Context* c)
	{
		using namespace vtlb_private;
		constexpr bool store = major == 0x2b || major == 0x3f || major == 0x1f
#if (defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || (defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2)
			|| major == 0x28 || major == 0x29
#endif
			;
		constexpr u32 width = (major == 0x1e || major == 0x1f) ? 16 :
			(major == 0x37 || major == 0x3f) ? 8 :
#if (defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || (defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2)
			(major == 0x20 || major == 0x24 || major == 0x28) ? 1 :
			(major == 0x21 || major == 0x25 || major == 0x29) ? 2 :
#endif
			4;
		u32 addr = NW_EE3_BASE(r, sp) + s32(s16(r->imm));
		if constexpr (width == 16)
			addr &= ~15u;
		else if (addr & (width - 1)) [[unlikely]]
		{
			[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r, c);
		}
		if constexpr (major == 0x23
#if (defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || (defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2)
			|| major == 0x20 || major == 0x24 || major == 0x21 || major == 0x25
#endif
			)
			if ((addr & 0xffffe000u) == 0x10000000u) [[unlikely]]
			{
				[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r, c);
			}
		const auto vmv = NW_EE3_VMAP[addr >> VTLB_PAGE_BITS];
		if (vmv.isHandler(addr)) [[unlikely]]
		{
			[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r, c);
		}
		void* ptr = reinterpret_cast<void*>(vmv.assumePtr(addr));
		if constexpr (store)
		{
		{
			if constexpr (width == 16)
				std::memcpy(ptr, &cpuRegs.GPR.r[r->rt], width);
			else
			{
				const u64 value = Gpr(r->gt).UD[0];
				std::memcpy(ptr, &value, width);
			}
		}
			const auto generation = c->block->generation;
			if (generation && c->block->gen != generation->load(std::memory_order_acquire)) [[unlikely]]
			{
				[[clang::musttail]] return End(r, c);
			}
		}
		else if constexpr (!discard)
		{
#if (defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || (defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2)
			if constexpr (width <= 4)
			{
				using Value = std::conditional_t<width == 1, u8, std::conditional_t<width == 2, u16, u32>>;
				Value value;
				std::memcpy(&value, ptr, width);
				if constexpr (major == 0x24 || major == 0x25 || major == 0x27)
					Gpr(r->gt).UD[0] = value;
				else
					Gpr(r->gt).SD[0] = static_cast<std::make_signed_t<Value>>(value);
			}
#else
			if constexpr (width == 4)
			{
				s32 value;
				std::memcpy(&value, ptr, 4);
				Gpr(r->gt).SD[0] = value;
			}
#endif
			else
			{
				if constexpr (width == 8)
				{
					u64 whole;
					std::memcpy(&whole, ptr, 8);
					Gpr(r->gt).UD[0] = whole;
				}
				else
					std::memcpy(&cpuRegs.GPR.r[r->rt], ptr, width);
			}
		}
		NW_EE3_NEXT();
	}

#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
#include "NWEEcached3Integer.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_MMI_MORE) && NW_NOJIT_EE_CACHED3_MMI_MORE
#include "NWEEcached3Mmi.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2
#include "NWEEcached3Mem2.inl"
#endif

#if (defined(NW_NOJIT_EE_CACHED3_MEMPAIR) && NW_NOJIT_EE_CACHED3_MEMPAIR) || (defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN)
#include "NWEEcached3MemLeaf.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_MEMPAIR) && NW_NOJIT_EE_CACHED3_MEMPAIR
#include "NWEEcached3MemPair.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN
#include "NWEEcached3BranchLean.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SPAN) && NW_NOJIT_EE_CACHED3_VERIFY_SPAN
#include "NWEEcached3VerifySpan.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS) && NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS
#include "NWEEcached3LoopCalls.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_COP1) && NW_NOJIT_EE_CACHED3_COP1
#include "NWEEcached3Cop1.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
#include "NWEEcached3Batch2.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_SP_BASE) && NW_NOJIT_EE_CACHED3_SP_BASE
	static Handler StackBased(Handler h)
	{
#define NW_EE3_SP(...) if (h == __VA_ARGS__>) return __VA_ARGS__, true>
#define NW_EE3_SP_GPR(m) NW_EE3_SP(Memory<m, false); NW_EE3_SP(Memory<m, true)
		NW_EE3_SP_GPR(0x23); NW_EE3_SP_GPR(0x37); NW_EE3_SP_GPR(0x1e); NW_EE3_SP_GPR(0x20); NW_EE3_SP_GPR(0x24);
		NW_EE3_SP_GPR(0x21); NW_EE3_SP_GPR(0x25); NW_EE3_SP_GPR(0x27);
		NW_EE3_SP(Memory<0x2b, false); NW_EE3_SP(Memory<0x3f, false); NW_EE3_SP(Memory<0x1f, false);
		NW_EE3_SP(Memory<0x28, false); NW_EE3_SP(Memory<0x29, false);
		NW_EE3_SP(FpuMemory<false); NW_EE3_SP(FpuMemory<true);
		NW_EE3_SP(VuMemory<false, false); NW_EE3_SP(VuMemory<false, true); NW_EE3_SP(VuMemory<true, false);
#undef NW_EE3_SP_GPR
#undef NW_EE3_SP
		return h;
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_CLOSED_LOOPS) && NW_NOJIT_EE_CACHED3_CLOSED_LOOPS
#include "NWEEcached3ClosedLoop.inl"
#endif

#if defined(NW_NOJIT_EE_CACHED3_FUSED) && NW_NOJIT_EE_CACHED3_FUSED
#include "NWEEcached3Fused.inl"
#endif

	static Handler Resolve(Record& r, u32 code)
	{
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
		r.cop2_op=static_cast<u8>(Cop2Op::None);
#endif
#if defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2
		if (Handler mem=ResolveMem2(r,code)) return mem;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP1) && NW_NOJIT_EE_CACHED3_COP1
		if (Handler cop1=ResolveCop1(r,code)) return cop1;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
		if (Handler cop2=ResolveCop2(r,code)) return cop2;
#endif
#if defined(NW_NOJIT_EE_CACHED3_MMI_MORE) && NW_NOJIT_EE_CACHED3_MMI_MORE
		if (Handler mmi = ResolveMmi(r, code))
			return mmi;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
		if (Handler extra = ResolveInteger(r, code))
			return extra;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
		if (Handler batch2 = ResolveBatch2(r, code))
			return batch2;
#endif
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
		if (StatusRead(code))
			return r.rt ? StatusMove : Nop;
#endif
#define NW_EE3_PURE(n) return r.dst ? Pure<Op::n> : Nop
		if ((code >> 26) == 0 || (code >> 26) == 0x1c)
		{
			r.dst = (code >> 11) & 31;
			if ((code >> 26) == 0x1c)
			{
				switch (code & 63)
				{
					case 0x10: NW_EE3_PURE(Mfhi1);
					case 0x11: return Pure<Op::Mthi1>;
					case 0x12: NW_EE3_PURE(Mflo1);
					case 0x13: return Pure<Op::Mtlo1>;
					default: return Generic;
				}
			}
			switch (code & 63)
			{
				case 0x00: NW_EE3_PURE(Sll);
				case 0x02: NW_EE3_PURE(Srl);
				case 0x03: NW_EE3_PURE(Sra);
				case 0x04: NW_EE3_PURE(Sllv);
				case 0x06: NW_EE3_PURE(Srlv);
				case 0x07: NW_EE3_PURE(Srav);
				case 0x0a: NW_EE3_PURE(Movz);
				case 0x0b: NW_EE3_PURE(Movn);
				case 0x10: NW_EE3_PURE(Mfhi);
				case 0x11: return Pure<Op::Mthi>;
				case 0x12: NW_EE3_PURE(Mflo);
				case 0x13: return Pure<Op::Mtlo>;
				case 0x14: NW_EE3_PURE(Dsllv);
				case 0x16: NW_EE3_PURE(Dsrlv);
				case 0x17: NW_EE3_PURE(Dsrav);
				case 0x21: NW_EE3_PURE(Addu);
				case 0x23: NW_EE3_PURE(Subu);
				case 0x24: NW_EE3_PURE(And);
				case 0x25: NW_EE3_PURE(Or);
				case 0x26: NW_EE3_PURE(Xor);
				case 0x27: NW_EE3_PURE(Nor);
				case 0x2a: NW_EE3_PURE(Slt);
				case 0x2b: NW_EE3_PURE(Sltu);
				case 0x2d: NW_EE3_PURE(Daddu);
				case 0x2f: NW_EE3_PURE(Dsubu);
				case 0x38: NW_EE3_PURE(Dsll);
				case 0x3a: NW_EE3_PURE(Dsrl);
				case 0x3b: NW_EE3_PURE(Dsra);
				case 0x3c: NW_EE3_PURE(Dsll32);
				case 0x3e: NW_EE3_PURE(Dsrl32);
				case 0x3f: NW_EE3_PURE(Dsra32);
				default: return Generic;
			}
		}
		switch (code >> 26)
		{
			case 0x09: return !r.dst ? Nop : r.rs ? Pure<Op::Addiu> : Pure<Op::Addiu, true>;
			case 0x19: return !r.dst ? Nop : r.rs ? Pure<Op::Daddiu> : Pure<Op::Daddiu, true>;
			case 0x0a: NW_EE3_PURE(Slti);
			case 0x0b: NW_EE3_PURE(Sltiu);
			case 0x0c: NW_EE3_PURE(Andi);
			case 0x0d: NW_EE3_PURE(Ori);
			case 0x0e: NW_EE3_PURE(Xori);
			case 0x0f: NW_EE3_PURE(Lui);
			case 0x23: return r.rt ? Memory<0x23> : Memory<0x23, true>;
			case 0x37: return r.rt ? Memory<0x37> : Memory<0x37, true>;
			case 0x1e: return r.rt ? Memory<0x1e> : Memory<0x1e, true>;
			case 0x2b: return Memory<0x2b>;
			case 0x3f: return Memory<0x3f>;
			case 0x1f: return Memory<0x1f>;
			default: return Generic;
		}
#undef NW_EE3_PURE
	}

	void Prepare(Block& b, u32 pc, u32 count)
	{
		u32 cycles = 0;
		u8 code_index = CAPACITY;
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
		u32 mid = 0, mid_branch[FALLTHRU_MID] = {}, nullified = CAPACITY, kept_cycles = 0;
		u8 kept_code_index = CAPACITY;
#endif
		for (u32 i = 0; i < count; ++i)
		{
			const u32 code = b.code[i];
			cycles += b.ops[i]->cycles;
			if (code)
				code_index = static_cast<u8>(i);
			Record& r = b.records[i];
			r = {nullptr, cycles, pc + i * 4, static_cast<u16>(code),
				static_cast<u8>((code >> 21) & 31), static_cast<u8>((code >> 16) & 31),
				static_cast<u8>((code >> 16) & 31), static_cast<u8>((code >> 6) & 31),
				static_cast<u8>(i), code_index};
			r.handler = Resolve(r, code);
			if ((code >> 26) != 0x12)
			{
				r.gs = static_cast<u8>(r.rs * 2);
				r.gt = static_cast<u8>(r.rt * 2);
				r.gd = static_cast<u8>(r.dst * 2);
			}
#if defined(NW_NOJIT_EE_CACHED3_SP_BASE) && NW_NOJIT_EE_CACHED3_SP_BASE
			if (r.rs == 29)
				r.handler = StackBased(r.handler);
#endif
#if (defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN) || (defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS)
			r.next_pc = r.pc + 4;
			r.code = code_index == CAPACITY ? 0 : b.code[code_index];
			r.interpret = b.ops[i]->interpret;
#endif
#if defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN
			if (r.handler == Generic)
				r.handler = (b.ops[i]->flags & IS_BRANCH) ? GenericLean<IS_BRANCH> :
					(b.ops[i]->flags & IS_STORE) ? GenericLean<IS_STORE> : GenericLean<0>;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
			r.raw = code;
			r.target = r.pc + 4 + s32(s16(code)) * 4;
			if ((code >> 26) == 2 || (code >> 26) == 3)
				r.target = ((r.pc + 4) & 0xf0000000u) | ((code & 0x03ffffffu) << 2);
			if (i + 2 == count && IsBranchRecord(code)
#if defined(NW_NOJIT_EE_CACHED3_BATCH2) && NW_NOJIT_EE_CACHED3_BATCH2
				&& ((code >> 26) != 0x10 || Bc0DelayRecordable(b.code[i + 1]))
#endif
				)
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
				r.handler = ResolveBranch(code, b.code[i + 1] == 0);
#else
				r.handler = ResolveBranch(code);
#endif
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			else if (i + 2 < count && mid < FALLTHRU_MID && IsFallthroughBranch(code, b.code[i + 1]))
			{
				r.handler = ResolveBranchMid(code, b.code[i + 1] == 0);
				r.sa = static_cast<u8>(mid);
				mid_branch[mid++] = i;
				if (IsLikelyBranch(code))
				{
					nullified = i + 1;
					kept_cycles = cycles;
					kept_code_index = code_index;
				}
			}
#endif
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
			r.single=r.handler;
#endif
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			if (i == nullified)
			{
				cycles = kept_cycles;
				code_index = kept_code_index;
			}
#endif
		}
#if defined(NW_NOJIT_EE_COP2_CHAIN) && NW_NOJIT_EE_COP2_CHAIN
		for (u32 i=0;i<count;) {
			u32 n=0;
			while (i+n<count && n<8 && (b.code[i+n]>>26)==0x12 && b.records[i+n].cop2_op!=static_cast<u8>(Cop2Op::None)) {
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
				b.records[i+n].cop2_step=static_cast<u8>((b.records[i+n].cop2_op*5+b.records[i+n].source)*2+b.records[i+n].acc);
#endif
				++n;
			}
			if (n>=2) { b.records[i].chain=n; b.records[i].handler=Cop2Chain; }
			i+=n?n:1;
		}
#endif
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SPAN) && NW_NOJIT_EE_CACHED3_VERIFY_SPAN
		if (b.verify)
			BindVerifyStores(b, count);
#endif
#if defined(NW_NOJIT_EE_CACHED3_MEMPAIR) && NW_NOJIT_EE_CACHED3_MEMPAIR
		BindMemoryPairs(b, count);
#endif
		b.records[count] = b.records[count - 1];
		b.records[count].handler = End;
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
		if (count >= 2 && IsBranchRecord(b.code[count - 2]))
			b.records[count].handler = DelayReturn;
#endif
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		const u32 mid_base = count + 1;
		b.mid_base = static_cast<u8>(mid_base);
		b.record_count = static_cast<u8>(mid_base + 2 * mid);
#else
		const u32 mid_base = CAPACITY + 1;
#endif
		for (u32 k = 0; k < mid; ++k)
		{
			Record& copy = b.records[mid_base + 2 * k];
			copy = b.records[mid_branch[k] + 1];
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
			copy.handler = copy.single;
#endif
			b.records[mid_base + 1 + 2 * k] = copy;
			b.records[mid_base + 1 + 2 * k].handler = DelayReturn;
		}
#endif
#if defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
		BindIdle(b, pc, count);
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
		BindLoopSkip(b, count);
#endif
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN
		BindBranchLean(b, count);
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
		BindBranchMidLean(b, count);
#endif
#endif
#if defined(NW_NOJIT_EE_CACHED3_CLOSED_LOOPS) && NW_NOJIT_EE_CACHED3_CLOSED_LOOPS
		BindClosedLoop(b, count);
#endif
#if defined(NW_NOJIT_EE_CACHED3_FUSED) && NW_NOJIT_EE_CACHED3_FUSED
		BindFused(b, count);
#endif
	}
#undef NW_EE3_NEXT
#undef NW_EE3_ENTER
#undef NW_EE3_MEMORY_SLOW
#undef NW_EE3_VMAP
#undef NW_EE3_BASE
#undef NW_EE3_SP_PARAM
}

#if defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS
namespace
{
	struct NWIdleSlot { u32 pc; u32 stores; u64 time; u8 cls; u8 len; u32 carried; u64 slow_time; };
	u64 s_nw_idle_all = 0, s_nw_idle_free = 0, s_nw_idle_store = 0, s_nw_idle_runs = 0, s_nw_idle_cycle0 = 0;
	u64 s_nw_idle_class[NWEEIdle::Count + 1] = {};
	NWIdleSlot s_nw_idle_slots[512];

	__noinline void NWIdleRecord(const NoJITImprovements::Cached2::Block* b, u32 start, u64 t0)
	{
		const u64 dt = (static_cast<u64>(cpuRegs.cycle) * 8 + cpuBlockCycles) - t0;
		const bool slow = NoJITImprovements::Cached2::Cached3::s_nw_ee_slow;
#if !(defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE)
		NoJITImprovements::Cached2::Cached3::s_nw_ee_slow = false;
#endif
		s_nw_idle_all += dt;
		if (cpuRegs.pc != start)
			return;
		++s_nw_idle_runs;
		(b->stores ? s_nw_idle_store : s_nw_idle_free) += dt;
		NWIdleSlot& sl = s_nw_idle_slots[(start >> 2) & 511];
		if (sl.pc != start)
		{
			if (sl.time > dt * 64)
			{
				sl.time -= dt;
				return;
			}
			const NWEEIdle::Shape shape = NoJITImprovements::Cached2::Cached3::Classify(*b, start, b->count);
			sl = {start, b->stores, 0, shape.cls, shape.len, shape.carried, 0};
		}
		sl.time += dt;
		const bool slow_ok = sl.cls == NWEEIdle::Ok && slow;
		if (slow_ok)
			sl.slow_time += dt;
		s_nw_idle_class[slow_ok ? NWEEIdle::Count : sl.cls] += dt;
	}
}

void NoJITImprovements::Cached2::ReadIdleStatsEx(u64 class_time[7], u32 pcs[8], u8 cls[8], u8 len[8], u32 carried[8], u64 slow_time[8])
{
	u64 best[8] = {};
	for (int k = 0; k < 8; ++k) { pcs[k] = 0; cls[k] = 0; len[k] = 0; carried[k] = 0; slow_time[k] = 0; }
	for (const NWIdleSlot& sl : s_nw_idle_slots)
		for (int k = 0; k < 8; ++k)
			if (sl.time > best[k])
			{
				for (int j = 7; j > k; --j)
				{
					best[j] = best[j - 1]; pcs[j] = pcs[j - 1]; cls[j] = cls[j - 1]; len[j] = len[j - 1];
					carried[j] = carried[j - 1]; slow_time[j] = slow_time[j - 1];
				}
				best[k] = sl.time; pcs[k] = sl.pc; cls[k] = sl.cls; len[k] = sl.len; carried[k] = sl.carried;
				slow_time[k] = sl.slow_time;
				break;
			}
	for (int i = 0; i <= NWEEIdle::Count; ++i)
	{
		class_time[i] = s_nw_idle_class[i];
		s_nw_idle_class[i] = 0;
	}
}

void NoJITImprovements::Cached2::ReadIdleStats(u64 out[5], u32 pcs[8], u64 pc_time[8], u32 pc_stores[8])
{
	out[0] = s_nw_idle_all; out[1] = s_nw_idle_free; out[2] = s_nw_idle_store; out[3] = s_nw_idle_runs;
	out[4] = cpuRegs.cycle - s_nw_idle_cycle0;
	for (int k = 0; k < 8; ++k) { pcs[k] = 0; pc_time[k] = 0; pc_stores[k] = 0; }
	for (const NWIdleSlot& sl : s_nw_idle_slots)
	{
		for (int k = 0; k < 8; ++k)
		{
			if (sl.time > pc_time[k])
			{
				for (int j = 7; j > k; --j) { pcs[j] = pcs[j - 1]; pc_time[j] = pc_time[j - 1]; pc_stores[j] = pc_stores[j - 1]; }
				pcs[k] = sl.pc; pc_time[k] = sl.time; pc_stores[k] = sl.stores;
				break;
			}
		}
	}
	s_nw_idle_all = s_nw_idle_free = s_nw_idle_store = s_nw_idle_runs = 0;
	s_nw_idle_cycle0 = cpuRegs.cycle;
	for (NWIdleSlot& sl : s_nw_idle_slots) sl = {};
}
#endif

#if defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
void NoJITImprovements::Cached2::ReadIdleSkipStats(u64 out[6])
{
	const auto& s = NoJITImprovements::Cached2::Cached3::s_nw_idle_skip;
	out[0] = s.backedges; out[1] = s.slow; out[2] = s.ineligible; out[3] = s.skips; out[4] = s.iterations; out[5] = s.cycles8;
}
#endif

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
void NoJITImprovements::Cached2::ReadLoopSkipStats(u64 out[7])
{
	const auto& s = NoJITImprovements::Cached2::Cached3::s_lp_stats;
	out[0] = s.closes; out[1] = s.verified; out[2] = s.skips; out[3] = s.passes; out[4] = s.cycles;
	out[5] = s.ind_skips; out[6] = s.ind_passes;
}
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
void NoJITImprovements::Cached2::ReadLoopVerifyStats(u64 out[5])
{
	const auto& s = NoJITImprovements::Cached2::Cached3::s_lv_stats;
	out[0] = s.armed; out[1] = s.ok; out[2] = s.bad_cycle; out[3] = s.bad_gpr; out[4] = s.broken;
}
#endif
#endif

#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
void NoJITImprovements::Cached2::Cached3::ReadGenericStats(const char* names[20], u64 counts[20], u64 totals[3])
{
	namespace G = NoJITImprovements::Cached2::Cached3::GenericStats;
	for (int i = 0; i < 20; ++i) { names[i] = nullptr; counts[i] = 0; }
	for (G::Slot& sl : G::s_slots)
	{
		if (!sl.op)
			continue;
		const u64 now = sl.count, d = now - sl.prev;
		sl.prev = now;
		for (int i = 0; i < 20; ++i)
		{
			if (d > counts[i])
			{
				for (int j = 19; j > i; --j) { names[j] = names[j - 1]; counts[j] = counts[j - 1]; }
				names[i] = sl.op->Name; counts[i] = d;
				break;
			}
		}
	}
	totals[0] = G::s_total - G::s_prev_total; G::s_prev_total = G::s_total;
	totals[1] = G::s_memslow - G::s_prev_memslow; G::s_prev_memslow = G::s_memslow;
	totals[2] = G::s_overflow - G::s_prev_overflow; G::s_prev_overflow = G::s_overflow;
}
#endif

static __noinline bool runCached3(u32 start)
{
#if defined(PCSX2_DEVBUILD) || defined(PCSX2_RECOMPILER_TESTS)
	return false;
#else
	using namespace NoJITImprovements::Cached2;
	const Block* b = Lookup(start);
	if (!b)
		return false;
	Cached3::Context c{b, 2 - ((cpuRegs.CP0.n.Config >> 18) & 1), 0};
#if defined(NW_NOJIT_EE_CACHED3_CTX_VMAP) && NW_NOJIT_EE_CACHED3_CTX_VMAP
	c.vmap = vtlb_private::vtlbdata.vmap;
#endif
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
	c.cop1_environment = Cached3::Cop1Environment();
#endif
#if defined(NW_NOJIT_EE_CACHED3_BATCH3) && NW_NOJIT_EE_CACHED3_BATCH3
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
	c.stamp = b->stamp;
#endif
#endif
	c.special = Cached3::SpecialTiming();
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
	c.cop2_environment=Cached3::Cop2Environment();
#endif
#if defined(NW_NOJIT_EE_ENTRY_STATS) && NW_NOJIT_EE_ENTRY_STATS
	NoteEntry(b);
#endif
#if defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS
	const u64 nw_t0 = static_cast<u64>(cpuRegs.cycle) * 8 + cpuBlockCycles;
	b->records[0].handler(b->records, &c);
	NWIdleRecord(b, start, nw_t0);
#else
	b->records[0].handler(b->records, &c);
#endif
	return true;
#endif
}
