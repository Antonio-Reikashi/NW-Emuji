// SPDX-License-Identifier: GPL-3.0-or-later
#if !defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || !NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
	template <bool store>
	static void FpuMemory(const Record* r, Context* c)
	{
		using namespace vtlb_private;
		const u32 addr = static_cast<u32>(Gpr(r->gs).UD[0]) + s32(s16(r->imm));
		if (addr & 3) [[unlikely]]
		{
			[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r, c);
		}
		const auto vmv = vtlbdata.vmap[addr >> VTLB_PAGE_BITS];
		if (vmv.isHandler(addr)) [[unlikely]]
		{
			[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r, c);
		}
		void* ptr = reinterpret_cast<void*>(vmv.assumePtr(addr));
		if constexpr (store)
		{
			const u32 bits = fpuRegs.fpr[r->rt].Word();
			std::memcpy(ptr, &bits, 4);
			const auto generation = c->block->generation;
			if (generation && c->block->gen != generation->load(std::memory_order_acquire)) [[unlikely]]
			{
				[[clang::musttail]] return End(r, c);
			}
		}
		else
		{
			u32 bits;
			std::memcpy(&bits, ptr, 4);
			fpuRegs.fpr[r->rt].SetWord(bits);
		}
		NW_EE3_NEXT();
	}

#endif
	template<bool store, bool discard=false NW_EE3_SP_PARAM>
	static void VuMemory(const Record* r,Context* c)
	{
		using namespace vtlb_private;
		if (VU0.VI[REG_VPU_STAT].UL & 1) [[unlikely]]
		{
			[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r,c);
		}
		const u32 addr=NW_EE3_BASE(r,sp)+s32(s16(r->imm));
		const auto vmv=NW_EE3_VMAP[addr>>VTLB_PAGE_BITS];
		if (vmv.isHandler(addr)) [[unlikely]]
		{
			[[clang::musttail]] return NW_EE3_MEMORY_SLOW(r,c);
		}
		void* ptr=reinterpret_cast<void*>(vmv.assumePtr(addr));
		if constexpr (store) {
			std::memcpy(ptr,VU0.VF[r->rt].UL,16);
			const auto generation=c->block->generation;
			if (generation && c->block->gen!=generation->load(std::memory_order_acquire)) [[unlikely]]
			{
				[[clang::musttail]] return End(r,c);
			}
		} else if constexpr (!discard) std::memcpy(VU0.VF[r->rt].UL,ptr,16);
		NW_EE3_NEXT();
	}
	static Handler ResolveMem2(Record& r,u32 code)
	{
		switch(code>>26) {
			case 0x36: return r.rt?VuMemory<false>:VuMemory<false,true>;
			case 0x3e: return VuMemory<true>;
			case 0x31: return FpuMemory<false>;
			case 0x39: return FpuMemory<true>;
			case 32: return r.rt?Memory<32>:Memory<32,true>;
			case 36: return r.rt?Memory<36>:Memory<36,true>;
			case 33: return r.rt?Memory<33>:Memory<33,true>;
			case 37: return r.rt?Memory<37>:Memory<37,true>;
			case 39: return r.rt?Memory<39>:Memory<39,true>;
			case 40: return Memory<40>;
			case 41: return Memory<41>;
			default: return nullptr;
		}
	}
