// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || !(defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2)
#error "NW_NOJIT_EE_CACHED3_MEMPAIR requires BRANCH_RECORDS and MEM2"
#endif

	template <u32 first, u32 second, bool sp>
	static void MemoryPair(const Record* r, Context* c)
	{
		using namespace vtlb_private;
		using A = MemLeaf::Leaf<first>;
		using B = MemLeaf::Leaf<second>;
		const Record* s = r + 1;
		if constexpr (A::kind == MemLeaf::Kind::Vu || B::kind == MemLeaf::Kind::Vu)
			if (VU0.VI[REG_VPU_STAT].UL & 1) [[unlikely]]
			{
				[[clang::musttail]] return MemLeaf::Single<first, sp>()(r, c);
			}
		const u32 base = NW_EE3_BASE(r, sp);
		const u32 a1 = A::Address(base, r), a2 = B::Address(base, s);
		if (!A::Direct(a1) || !B::Direct(a2)) [[unlikely]]
		{
			[[clang::musttail]] return MemLeaf::Single<first, sp>()(r, c);
		}
		const auto v1 = NW_EE3_VMAP[a1 >> VTLB_PAGE_BITS];
		const auto v2 = NW_EE3_VMAP[a2 >> VTLB_PAGE_BITS];
		if (v1.isHandler(a1) || v2.isHandler(a2)) [[unlikely]]
		{
			[[clang::musttail]] return MemLeaf::Single<first, sp>()(r, c);
		}
		A::Access(r, reinterpret_cast<void*>(v1.assumePtr(a1)));
		if constexpr (A::store)
		{
			const auto generation = c->block->generation;
			if (generation && c->block->gen != generation->load(std::memory_order_acquire)) [[unlikely]]
			{
				[[clang::musttail]] return End(r, c);
			}
		}
		B::Access(s, reinterpret_cast<void*>(v2.assumePtr(a2)));
		if constexpr (B::store)
		{
			const auto generation = c->block->generation;
			if (generation && c->block->gen != generation->load(std::memory_order_acquire)) [[unlikely]]
			{
				[[clang::musttail]] return End(s, c);
			}
		}
		r = s;
		NW_EE3_NEXT();
	}

	template <bool sp>
	static Handler ResolveMemoryPair(u32 first, u32 second)
	{
#define NW_EE3_PAIR(a, b) case (a << 6) | b: return MemoryPair<a, b, sp>
		switch ((first << 6) | second)
		{
			NW_EE3_PAIR(0x23, 0x23); NW_EE3_PAIR(0x37, 0x37); NW_EE3_PAIR(0x2b, 0x2b); NW_EE3_PAIR(0x3f, 0x3f);
			NW_EE3_PAIR(0x1e, 0x1e); NW_EE3_PAIR(0x1f, 0x1f); NW_EE3_PAIR(0x31, 0x31); NW_EE3_PAIR(0x39, 0x39);
			NW_EE3_PAIR(0x36, 0x36); NW_EE3_PAIR(0x3e, 0x3e); NW_EE3_PAIR(0x21, 0x21); NW_EE3_PAIR(0x25, 0x25);
			NW_EE3_PAIR(0x2b, 0x23); NW_EE3_PAIR(0x1e, 0x37); NW_EE3_PAIR(0x21, 0x23); NW_EE3_PAIR(0x37, 0x31);
			NW_EE3_PAIR(0x3f, 0x39); NW_EE3_PAIR(0x3e, 0x36); NW_EE3_PAIR(0x25, 0x29); NW_EE3_PAIR(0x1f, 0x3f);
			NW_EE3_PAIR(0x21, 0x28); NW_EE3_PAIR(0x39, 0x2b); NW_EE3_PAIR(0x2b, 0x39); NW_EE3_PAIR(0x21, 0x25);
			NW_EE3_PAIR(0x23, 0x2b); NW_EE3_PAIR(0x25, 0x23); NW_EE3_PAIR(0x37, 0x1e);
			default: return nullptr;
		}
#undef NW_EE3_PAIR
	}

	static bool PairAfterBranch(u32 code)
	{
		const u32 major = code >> 26;
		if (major >= 1 && major <= 7)
			return true;
		if (major >= 0x14 && major <= 0x17)
			return true;
		if (major == 0 && ((code & 63) == 8 || (code & 63) == 9))
			return true;
		return (major == 0x10 || major == 0x11 || major == 0x12) && ((code >> 21) & 31) == 8;
	}

	static void BindMemoryPairs(Block& b, u32 count)
	{
		for (u32 i = 0; i + 1 < count; ++i)
		{
			if (i > 0 && PairAfterBranch(b.code[i - 1]))
				continue;
			const u32 c1 = b.code[i], c2 = b.code[i + 1];
			Record& r1 = b.records[i];
			const Record& r2 = b.records[i + 1];
			if (r1.rs != r2.rs)
				continue;
			const u32 m1 = c1 >> 26, m2 = c2 >> 26;
			const bool sp = r1.rs == 29 && r1.handler != SingleMemory<false>(m1);
			const Handler h = sp ? ResolveMemoryPair<true>(m1, m2) : ResolveMemoryPair<false>(m1, m2);
			if (!h || r1.handler != (sp ? SingleMemory<true>(m1) : SingleMemory<false>(m1)) ||
				r2.handler != (sp ? SingleMemory<true>(m2) : SingleMemory<false>(m2)))
				continue;
			const bool gpr_load = m1 == 0x23 || m1 == 0x37 || m1 == 0x1e || m1 == 0x21 || m1 == 0x25;
			if (gpr_load && r1.rt == r1.rs)
				continue;
			r1.handler = h;
			++i;
		}
	}
