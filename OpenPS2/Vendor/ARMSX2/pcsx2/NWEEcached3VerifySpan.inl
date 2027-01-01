// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_MEMPAIR) && NW_NOJIT_EE_CACHED3_MEMPAIR) || \
	!(defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN)
#error "NW_NOJIT_EE_CACHED3_VERIFY_SPAN requires MEMPAIR and GENERIC_LEAN"
#endif

	bool VerifySpanStore(u32 code)
	{
		switch (code >> 26)
		{
			case 0x28: case 0x29: case 0x2b: case 0x3f: case 0x1f: case 0x39: case 0x3e:
				return true;
			default:
				return false;
		}
	}

	static __noinline __attribute__((cold)) void VerifyStoreSlow(const Record* r, Context* c)
	{
#if (defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE) || (defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS)
		s_nw_ee_slow = true;
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
		LoopBreak();
#endif
		cpuBlockCycles += (r->cycles - c->charged) * c->mult;
		c->charged = r->cycles;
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
		if (cpuRegs.pc != r->next_pc)
			return;
		if (PageChanged(*c->block)) [[unlikely]]
			return;
		[[clang::musttail]] return End(r, c);
	}

	template <u32 major>
	static void VerifyStore(const Record* r, Context* c)
	{
		using namespace vtlb_private;
		using L = MemLeaf::Leaf<major>;
		if constexpr (L::kind == MemLeaf::Kind::Vu)
			if (VU0.VI[REG_VPU_STAT].UL & 1) [[unlikely]]
			{
				[[clang::musttail]] return VerifyStoreSlow(r, c);
			}
		const u32 addr = L::Address(static_cast<u32>(Gpr(r->gs).UD[0]), r);
		if (!L::Direct(addr)) [[unlikely]]
		{
			[[clang::musttail]] return VerifyStoreSlow(r, c);
		}
		const auto vmv = NW_EE3_VMAP[addr >> VTLB_PAGE_BITS];
		if (vmv.isHandler(addr)) [[unlikely]]
		{
			[[clang::musttail]] return VerifyStoreSlow(r, c);
		}
		const uptr ptr = vmv.assumePtr(addr);
		L::Access(r, reinterpret_cast<void*>(ptr));
		const Block* b = c->block;
		const auto generation = b->generation;
		if (generation && b->gen != generation->load(std::memory_order_acquire)) [[unlikely]]
		{
			[[clang::musttail]] return End(r, c);
		}
		if (ptr + L::width - reinterpret_cast<uptr>(b->host) - 1 < uptr(b->count) * 4u + L::width - 1) [[unlikely]]
		{
			[[clang::musttail]] return End(r, c);
		}
		NW_EE3_NEXT();
	}

	static void BindVerifyStores(Block& b, u32 count)
	{
		for (u32 i = 0; i + 1 < count; ++i)
		{
			Record& r = b.records[i];
			switch (b.code[i] >> 26)
			{
				case 0x28: r.handler = VerifyStore<0x28>; break;
				case 0x29: r.handler = VerifyStore<0x29>; break;
				case 0x2b: r.handler = VerifyStore<0x2b>; break;
				case 0x3f: r.handler = VerifyStore<0x3f>; break;
				case 0x1f: r.handler = VerifyStore<0x1f>; break;
				case 0x39: r.handler = VerifyStore<0x39>; break;
				case 0x3e: r.handler = VerifyStore<0x3e>; break;
				default: continue;
			}
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
			r.single = r.handler;
#endif
		}
	}
