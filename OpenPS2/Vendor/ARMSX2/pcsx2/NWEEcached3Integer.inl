// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
	template <bool divide, bool unsign, u32 bank, bool write_rd>
	static void MulDiv(const Record* r, Context* c)
	{
		const u32 a = static_cast<u32>(Gpr(r->gs).UD[0]);
		const u32 b = static_cast<u32>(Gpr(r->gt).UD[0]);
		u32 lo, hi;
		if constexpr (!divide)
		{
			const u64 product = unsign ? u64(a) * b : u64(s64(s32(a)) * s32(b));
			lo = u32(product); hi = u32(product >> 32);
		}
		else if (!b)
		{
			lo = !unsign && s32(a) < 0 ? 1 : 0xffffffffu;
			hi = a;
		}
		else if constexpr (unsign)
		{
			lo = a / b; hi = a % b;
		}
		else if (a == 0x80000000u && b == 0xffffffffu)
		{
			lo = a; hi = 0;
		}
		else
		{
			lo = s32(a) / s32(b); hi = s32(a) % s32(b);
		}
		cpuRegs.LO.SD[bank] = s32(lo);
		cpuRegs.HI.SD[bank] = s32(hi);
		if constexpr (write_rd) Gpr(r->gd).SD[0] = s32(lo);
		NW_EE3_NEXT();
	}

	enum class PackedOp { Add, Sub, And, Or, Xor, Nor, CopyLo, CopyHi, ExtLo, ExtHi, CopyHalf, Hi, Lo };
	template <PackedOp op>
	static void Packed(const Record* r, Context* c)
	{
		const GPR_reg a = cpuRegs.GPR.r[r->rs], b = cpuRegs.GPR.r[r->rt];
		GPR_reg value;
		if constexpr (op == PackedOp::Add || op == PackedOp::Sub)
			for (u32 i = 0; i < 4; ++i)
				value.UL[i] = op == PackedOp::Add ? a.UL[i] + b.UL[i] : a.UL[i] - b.UL[i];
		if constexpr (op == PackedOp::And || op == PackedOp::Or || op == PackedOp::Xor || op == PackedOp::Nor)
			for (u32 i = 0; i < 2; ++i)
			{
				if constexpr (op == PackedOp::And) value.UD[i] = a.UD[i] & b.UD[i];
				if constexpr (op == PackedOp::Or) value.UD[i] = a.UD[i] | b.UD[i];
				if constexpr (op == PackedOp::Xor) value.UD[i] = a.UD[i] ^ b.UD[i];
				if constexpr (op == PackedOp::Nor) value.UD[i] = ~(a.UD[i] | b.UD[i]);
			}
		if constexpr (op == PackedOp::CopyLo) { value.UD[0] = b.UD[0]; value.UD[1] = a.UD[0]; }
		if constexpr (op == PackedOp::CopyHi) { value.UD[0] = a.UD[1]; value.UD[1] = b.UD[1]; }
		if constexpr (op == PackedOp::ExtLo || op == PackedOp::ExtHi)
		{
			constexpr u32 lane = op == PackedOp::ExtHi ? 2 : 0;
			value.UL[0] = b.UL[lane]; value.UL[1] = a.UL[lane];
			value.UL[2] = b.UL[lane + 1]; value.UL[3] = a.UL[lane + 1];
		}
		if constexpr (op == PackedOp::CopyHalf)
			for (u32 i = 0; i < 8; ++i) value.US[i] = b.US[i & 4];
		if constexpr (op == PackedOp::Hi) value = cpuRegs.HI;
		if constexpr (op == PackedOp::Lo) value = cpuRegs.LO;
		cpuRegs.GPR.r[r->dst] = value;
		NW_EE3_NEXT();
	}

	enum class FpuMoveOp { From, To, Move, Negate, Abs };
	template <FpuMoveOp op>
	static void FpuMove(const Record* r, Context* c)
	{
		if constexpr (op == FpuMoveOp::From)
			Gpr(r->gt).SD[0] = s32(fpuRegs.fpr[r->dst].Word());
		else if constexpr (op == FpuMoveOp::To)
			fpuRegs.fpr[r->dst].SetWord(static_cast<u32>(Gpr(r->gt).UD[0]));
		else
		{
			u32 bits = fpuRegs.fpr[r->dst].Word();
			if constexpr (op == FpuMoveOp::Negate) bits ^= 0x80000000u;
			if constexpr (op == FpuMoveOp::Abs) bits &= 0x7fffffffu;
			fpuRegs.fpr[r->sa].SetWord(bits);
			if constexpr (op != FpuMoveOp::Move) fpuRegs.fprc[31] &= ~0xc000u;
		}
		NW_EE3_NEXT();
	}

	template <bool store NW_EE3_SP_PARAM>
	static void FpuMemory(const Record* r, Context* c)
	{
		using namespace vtlb_private;
		const u32 addr = NW_EE3_BASE(r, sp) + s32(s16(r->imm));
		if (addr & 3) [[unlikely]]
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

	static Handler ResolveInteger(Record& r, u32 code)
	{
		const u32 major = code >> 26, funct = code & 63;
		if (major == 0 || major == 0x1c)
		{
			r.dst = (code >> 11) & 31;
#define NW_EE3_MULDIV(d, u, bank) return r.dst && !(d) ? MulDiv<d, u, bank, true> : MulDiv<d, u, bank, false>
			if (major == 0) switch (funct) {
				case 0x18: NW_EE3_MULDIV(false, false, 0);
				case 0x19: NW_EE3_MULDIV(false, true, 0);
				case 0x1a: NW_EE3_MULDIV(true, false, 0);
				case 0x1b: NW_EE3_MULDIV(true, true, 0);
			}
			if (major == 0x1c) switch (funct) {
				case 0x18: NW_EE3_MULDIV(false, false, 1);
				case 0x19: NW_EE3_MULDIV(false, true, 1);
				case 0x1a: NW_EE3_MULDIV(true, false, 1);
				case 0x1b: NW_EE3_MULDIV(true, true, 1);
			}
#undef NW_EE3_MULDIV
#define NW_EE3_PACKED(n) return r.dst ? Packed<PackedOp::n> : Nop
			if (major == 0x1c) switch (funct) {
				case 8: switch (r.sa) {
					case 0: NW_EE3_PACKED(Add);
					case 1: NW_EE3_PACKED(Sub);
					case 18: NW_EE3_PACKED(ExtLo);
				} break;
				case 0x28: if (r.sa == 18) { NW_EE3_PACKED(ExtHi); } break;
				case 9: switch (r.sa) {
					case 8: NW_EE3_PACKED(Hi);
					case 9: NW_EE3_PACKED(Lo);
					case 14: NW_EE3_PACKED(CopyLo);
					case 18: NW_EE3_PACKED(And);
					case 19: NW_EE3_PACKED(Xor);
				} break;
				case 0x29: switch (r.sa) {
					case 14: NW_EE3_PACKED(CopyHi);
					case 18: NW_EE3_PACKED(Or);
					case 19: NW_EE3_PACKED(Nor);
					case 27: NW_EE3_PACKED(CopyHalf);
				} break;
			}
#undef NW_EE3_PACKED
		}
		switch (major) {
			case 0x11:
				r.dst = (code >> 11) & 31;
				if (r.rs == 0) return r.rt ? FpuMove<FpuMoveOp::From> : Nop;
				if (r.rs == 4) return FpuMove<FpuMoveOp::To>;
				if (r.rs == 16) switch (funct) {
					case 5: return FpuMove<FpuMoveOp::Abs>;
					case 6: return FpuMove<FpuMoveOp::Move>;
					case 7: return FpuMove<FpuMoveOp::Negate>;
				}
				return nullptr;
			case 0x31: return FpuMemory<false>;
			case 0x39: return FpuMemory<true>;
			case 0x20: return r.rt ? Memory<0x20> : Memory<0x20, true>;
			case 0x24: return r.rt ? Memory<0x24> : Memory<0x24, true>;
			case 0x21: return r.rt ? Memory<0x21> : Memory<0x21, true>;
			case 0x25: return r.rt ? Memory<0x25> : Memory<0x25, true>;
			case 0x27: return r.rt ? Memory<0x27> : Memory<0x27, true>;
			case 0x28: return Memory<0x28>;
			case 0x29: return Memory<0x29>;
			default: return nullptr;
		}
	}
