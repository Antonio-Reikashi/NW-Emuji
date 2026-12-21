// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) || \
	!(defined(NW_NOJIT_EE_CACHED3_MEMPAIR) && NW_NOJIT_EE_CACHED3_MEMPAIR)
#error "NW_NOJIT_EE_CACHED3_LOOPSKIP_CALLS requires LOOPSKIP_NEST and MEMPAIR"
#endif

	template <u32 major, bool sp>
	static void SilentStore(const Record* r, Context* c)
	{
		using namespace vtlb_private;
		using L = MemLeaf::Leaf<major>;
		static_assert(L::kind == MemLeaf::Kind::Gpr && L::store);
		const u32 addr = L::Address(NW_EE3_BASE(r, sp), r);
		if (!L::Direct(addr)) [[unlikely]]
		{
			[[clang::musttail]] return MemorySlow<true>(r, c);
		}
		const auto vmv = NW_EE3_VMAP[addr >> VTLB_PAGE_BITS];
		if (vmv.isHandler(addr)) [[unlikely]]
		{
			[[clang::musttail]] return MemorySlow<true>(r, c);
		}
		void* ptr = reinterpret_cast<void*>(vmv.assumePtr(addr));
		if (std::memcmp(ptr, &cpuRegs.GPR.r[r->rt], L::width) != 0)
			LoopBreak();
		L::Access(r, ptr);
		const auto generation = c->block->generation;
		if (generation && c->block->gen != generation->load(std::memory_order_acquire)) [[unlikely]]
		{
			[[clang::musttail]] return End(r, c);
		}
		NW_EE3_NEXT();
	}

#define NW_EE3_SILENT(m) SilentStore<m, false>, SilentStore<m, true>
	static constexpr Handler s_silent_stores[] = {
		NW_EE3_SILENT(0x2b), NW_EE3_SILENT(0x3f), NW_EE3_SILENT(0x1f), NW_EE3_SILENT(0x28), NW_EE3_SILENT(0x29)};
#undef NW_EE3_SILENT

	static bool IsSilentStore(Handler h)
	{
		for (const Handler s : s_silent_stores)
			if (h == s)
				return true;
		return false;
	}

	static void BindSilentStores(Block& b, u32 count)
	{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		const u32 n = b.record_count;
#else
		const u32 n = count;
#endif
		for (u32 i = 0; i < n; ++i)
		{
			Record& r = b.records[i];
			const u32 major = b.code[r.index] >> 26;
			int k;
			switch (major)
			{
				case 0x2b: k = 0; break;
				case 0x3f: k = 2; break;
				case 0x1f: k = 4; break;
				case 0x28: k = 6; break;
				case 0x29: k = 8; break;
				default: continue;
			}
			if (i > 0 && i < count)
			{
				const Record& p = b.records[i - 1];
				const u32 pm = b.code[i - 1] >> 26;
				if (SingleMemory<false>(pm) && p.handler != SingleMemory<false>(pm) && p.handler != SingleMemory<true>(pm) &&
					!IsSilentStore(p.handler))
					continue;
			}
			if (r.handler == SingleMemory<false>(major))
				r.handler = s_silent_stores[k];
			else if (r.handler == SingleMemory<true>(major))
				r.handler = s_silent_stores[k + 1];
			else
				continue;
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
			r.single = r.handler;
#endif
		}
	}
