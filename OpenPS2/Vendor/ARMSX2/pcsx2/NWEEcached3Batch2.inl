// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN)
#error "NW_NOJIT_EE_CACHED3_BATCH2 requires NW_NOJIT_EE_CACHED3_GENERIC_LEAN"
#endif

	static __noinline void GenericFallback(const Record* r, Context* c)
	{
		[[clang::musttail]] return GenericLean<0>(r, c);
	}

	enum class TrapOp { Addi, Daddi, Add, Dadd, Sub, Dsub };

	template <TrapOp kind, bool write>
	static void Trap(const Record* r, Context* c)
	{
		constexpr bool wide = kind == TrapOp::Daddi || kind == TrapOp::Dadd || kind == TrapOp::Dsub;
		const u64 a = cpuRegs.GPR.r[r->rs].UD[0];
		u64 b;
		if constexpr (kind == TrapOp::Addi || kind == TrapOp::Daddi)
			b = u64(s64(s16(r->imm)));
		else
			b = cpuRegs.GPR.r[r->rt].UD[0];
		if constexpr (kind == TrapOp::Sub || kind == TrapOp::Dsub)
			b = u64(0) - b;
		s64 result;
		bool overflow;
		if constexpr (wide)
			overflow = __builtin_add_overflow(s64(a), s64(b), &result);
		else
		{
			s32 sum;
			overflow = __builtin_add_overflow(s32(u32(a)), s32(u32(b)), &sum);
			result = sum;
		}
		if (overflow) [[unlikely]]
		{
			[[clang::musttail]] return GenericFallback(r, c);
		}
		if constexpr (write)
			cpuRegs.GPR.r[r->dst].SD[0] = result;
		NW_EE3_NEXT();
	}

	template <bool on_true>
	static void Bc2(const Record* r, Context* c)
	{
		const u32 cond = (VU0.VI[REG_VPU_STAT].US[0] >> 8) & 1;
		if (cond == (on_true ? 1u : 0u))
		{
			[[clang::musttail]] return GenericFallback(r, c);
		}
		NW_EE3_NEXT();
	}

	static bool Bc0DelayRecordable(u32 delay)
	{
		return !((delay >> 26) == 0x12 && ((delay >> 21) & 31) == 8);
	}

	static Handler ResolveBatch2(Record& r, u32 code)
	{
		const u32 major = code >> 26;
		if (major == 0)
		{
			r.dst = (code >> 11) & 31;
			switch (code & 63)
			{
				case 0x0f: return Nop;
				case 0x20: return r.dst ? Trap<TrapOp::Add, true> : Trap<TrapOp::Add, false>;
				case 0x22: return r.dst ? Trap<TrapOp::Sub, true> : Trap<TrapOp::Sub, false>;
				case 0x2c: return r.dst ? Trap<TrapOp::Dadd, true> : Trap<TrapOp::Dadd, false>;
				case 0x2e: return r.dst ? Trap<TrapOp::Dsub, true> : Trap<TrapOp::Dsub, false>;
				default: return nullptr;
			}
		}
		switch (major)
		{
			case 0x08: r.dst = r.rt; return r.dst ? Trap<TrapOp::Addi, true> : Trap<TrapOp::Addi, false>;
			case 0x18: r.dst = r.rt; return r.dst ? Trap<TrapOp::Daddi, true> : Trap<TrapOp::Daddi, false>;
			case 0x33: return Nop;
			case 0x12:
				if (((code >> 21) & 31) != 8) return nullptr;
				switch ((code >> 16) & 31) {
					case 0: return Bc2<false>;
					case 1: return Bc2<true>;
					default: return nullptr;
				}
			default: return nullptr;
		}
	}
