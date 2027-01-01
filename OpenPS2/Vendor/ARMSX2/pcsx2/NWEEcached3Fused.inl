// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_MEMPAIR) && NW_NOJIT_EE_CACHED3_MEMPAIR) || !(defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN) || \
	!(defined(NW_NOJIT_EE_COP2_CHAIN) && NW_NOJIT_EE_COP2_CHAIN) || !(defined(NW_NOJIT_EE_CACHED3_COP1_LEAN) && NW_NOJIT_EE_CACHED3_COP1_LEAN)
#error "NW_NOJIT_EE_CACHED3_FUSED requires MEMPAIR, BRANCH_LEAN, COP2_CHAIN and COP1_LEAN"
#endif

	static bool s_fused_enabled = true;

	static void FusedReset()
	{
		s_fused_enabled = Host::GetBoolSettingValue("EmuCore/Speedhacks", "NWEEFused", true);
	}

	namespace Fused
	{
		enum : int { DONE, SLOW, ENDED };

		struct Skip
		{
			static constexpr Handler single = Nop;
			static __fi int Step(const Record*, Context*) { return DONE; }
		};

		template <Op kind>
		struct Alu
		{
			static constexpr Handler single = Pure<kind>;
			static __fi int Step(const Record* d, Context*)
			{
				const u64 rs = Gpr(d->gs).UD[0];
				const u64 rt = Gpr(d->gt).UD[0];
				u64 result;
				switch (kind)
				{
					case Op::Sll: result = s64(s32(u32(rt) << d->sa)); break;
					case Op::Srl: result = s64(s32(u32(rt) >> d->sa)); break;
					case Op::Sra: result = s64(s32(rt) >> d->sa); break;
					case Op::Sllv: result = s64(s32(u32(rt) << (rs & 31))); break;
					case Op::Srlv: result = s64(s32(u32(rt) >> (rs & 31))); break;
					case Op::Srav: result = s64(s32(rt) >> (rs & 31)); break;
					case Op::Dsll: result = rt << d->sa; break;
					case Op::Dsrl: result = rt >> d->sa; break;
					case Op::Dsra: result = s64(rt) >> d->sa; break;
					case Op::Dsll32: result = rt << (d->sa + 32); break;
					case Op::Dsrl32: result = rt >> (d->sa + 32); break;
					case Op::Dsra32: result = s64(rt) >> (d->sa + 32); break;
					case Op::Dsllv: result = rt << (rs & 63); break;
					case Op::Dsrlv: result = rt >> (rs & 63); break;
					case Op::Dsrav: result = s64(rt) >> (rs & 63); break;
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
					case Op::Sltiu: result = rs < u64(s64(s16(d->imm))); break;
					case Op::Movz:
						if (rt) return DONE;
						result = rs; break;
					case Op::Movn:
						if (!rt) return DONE;
						result = rs; break;
					case Op::Mfhi: result = cpuRegs.HI.UD[0]; break;
					case Op::Mflo: result = cpuRegs.LO.UD[0]; break;
					default: __builtin_unreachable();
				}
				Gpr(d->gd).UD[0] = result;
				return DONE;
			}
		};

		template <u32 major>
		struct Mem
		{
			using L = MemLeaf::Leaf<major>;
			static constexpr Handler single = MemLeaf::Single<major, false>();
			static __fi int Step(const Record* d, Context* c)
			{
				using namespace vtlb_private;
				if constexpr (L::kind == MemLeaf::Kind::Vu)
					if (VU0.VI[REG_VPU_STAT].UL & 1)
						return SLOW;
				const u32 addr = L::Address(static_cast<u32>(Gpr(d->gs).UD[0]), d);
				if (!L::Direct(addr))
					return SLOW;
				const auto vmv = NW_EE3_VMAP[addr >> VTLB_PAGE_BITS];
				if (vmv.isHandler(addr))
					return SLOW;
				L::Access(d, reinterpret_cast<void*>(vmv.assumePtr(addr)));
				if constexpr (L::store)
				{
					const auto generation = c->block->generation;
					if (generation && c->block->gen != generation->load(std::memory_order_acquire))
						return ENDED;
				}
				return DONE;
			}
		};

		struct ToFpr
		{
			static constexpr Handler single = FpuMove<FpuMoveOp::To>;
			static __fi int Step(const Record* d, Context*)
			{
				fpuRegs.fpr[d->dst].SetWord(static_cast<u32>(Gpr(d->gt).UD[0]));
				return DONE;
			}
		};

		template <Cop1Cond cond>
		struct Compare
		{
			static constexpr Handler single = Cop1Compare<cond>;
			static __fi int Step(const Record* d, Context*)
			{
				const s32 a = Cop1Order(fpuRegs.fpr[d->dst].Word()), b = Cop1Order(fpuRegs.fpr[d->rt].Word());
				const bool set = cond == Cop1Cond::Eq ? a == b : cond == Cop1Cond::Le ? a <= b : a < b;
				const u32 fcr = fpuRegs.fprc[31];
				fpuRegs.fprc[31] = set ? (fcr | 0x00800000u) : (fcr & ~0x00800000u);
				return DONE;
			}
		};

		template <class A, class B>
		static void Two(const Record* r, Context* c)
		{
			const int a = A::Step(r, c);
			if (a != DONE) [[unlikely]]
			{
				if (a == SLOW)
					[[clang::musttail]] return A::single(r, c);
				[[clang::musttail]] return End(r, c);
			}
			const Record* s = r + 1;
			const int b = B::Step(s, c);
			if (b != DONE) [[unlikely]]
			{
				if (b == SLOW)
					[[clang::musttail]] return B::single(s, c);
				[[clang::musttail]] return End(s, c);
			}
			r = s;
			NW_EE3_NEXT();
		}

		template <class A, class B, class C>
		static void Three(const Record* r, Context* c)
		{
			const int a = A::Step(r, c);
			if (a != DONE) [[unlikely]]
			{
				if (a == SLOW)
					[[clang::musttail]] return A::single(r, c);
				[[clang::musttail]] return End(r, c);
			}
			const Record* s = r + 1;
			const int b = B::Step(s, c);
			if (b != DONE) [[unlikely]]
			{
				if (b == SLOW)
					[[clang::musttail]] return B::single(s, c);
				[[clang::musttail]] return End(s, c);
			}
			const Record* t = r + 2;
			const int k = C::Step(t, c);
			if (k != DONE) [[unlikely]]
			{
				if (k == SLOW)
					[[clang::musttail]] return C::single(t, c);
				[[clang::musttail]] return End(t, c);
			}
			r = t;
			NW_EE3_NEXT();
		}

		struct Entry2 { Handler a, b, fused; };
		struct Entry3 { Handler a, b, c, fused; };

#define NW_EE3_TWO(A, B) {A::single, B::single, Two<A, B>}
#define NW_EE3_THREE(A, B, C) {A::single, B::single, C::single, Three<A, B, C>}
		using Nop1 = Skip; using Lui = Alu<Op::Lui>; using Addiu = Alu<Op::Addiu>; using Daddu = Alu<Op::Daddu>; using Addu = Alu<Op::Addu>;
		using Ori = Alu<Op::Ori>; using Andi = Alu<Op::Andi>; using Sll = Alu<Op::Sll>; using Srl = Alu<Op::Srl>; using And = Alu<Op::And>;
		using Slt = Alu<Op::Slt>; using Sltu = Alu<Op::Sltu>; using Slti = Alu<Op::Slti>; using Dsll32 = Alu<Op::Dsll32>; using Dsrl32 = Alu<Op::Dsrl32>;
		using Lw = Mem<0x23>; using Sw = Mem<0x2b>; using Ld = Mem<0x37>; using Sq = Mem<0x1f>; using Lhu = Mem<0x25>; using Lb = Mem<0x20>;
		using Lwc1 = Mem<0x31>; using Swc1 = Mem<0x39>; using Lqc2 = Mem<0x36>; using Sqc2 = Mem<0x3e>;
		using Mtc1 = ToFpr; using CLt = Compare<Cop1Cond::Lt>; using CLe = Compare<Cop1Cond::Le>;

		static const Entry3 s_three[] = {
			NW_EE3_THREE(Lw, Daddu, Lw), NW_EE3_THREE(Dsrl32, Dsrl32, Andi), NW_EE3_THREE(Dsrl32, Andi, Dsll32),
			NW_EE3_THREE(Sll, Srl, And), NW_EE3_THREE(Srl, And, And), NW_EE3_THREE(Nop1, Nop1, Nop1),
			NW_EE3_THREE(Ld, Sll, Srl), NW_EE3_THREE(Sll, Addu, Lw), NW_EE3_THREE(Sll, Addiu, Addu),
			NW_EE3_THREE(Addu, Sll, Addu), NW_EE3_THREE(Addu, Lw, Lw), NW_EE3_THREE(Addiu, Nop1, Nop1),
			NW_EE3_THREE(Lw, Lhu, Lw), NW_EE3_THREE(Lw, Addu, Lw), NW_EE3_THREE(Sll, Addu, Sll),
			NW_EE3_THREE(Sll, Addu, Addu),
		};
		static const Entry2 s_two[] = {
			NW_EE3_TWO(Sll, Addu), NW_EE3_TWO(Lw, Daddu), NW_EE3_TWO(Addiu, Addiu), NW_EE3_TWO(Addu, Lw), NW_EE3_TWO(Lw, Addiu),
			NW_EE3_TWO(Nop1, Nop1), NW_EE3_TWO(Daddu, Lw), NW_EE3_TWO(Lw, Lw), NW_EE3_TWO(CLt, Nop1), NW_EE3_TWO(Addu, Addu),
			NW_EE3_TWO(Addiu, Lw), NW_EE3_TWO(Lui, Mtc1), NW_EE3_TWO(Lw, Addu), NW_EE3_TWO(Addiu, Addu), NW_EE3_TWO(Addiu, Sw),
			NW_EE3_TWO(And, And), NW_EE3_TWO(Lw, Sll), NW_EE3_TWO(Dsrl32, Dsrl32), NW_EE3_TWO(Srl, And), NW_EE3_TWO(Dsrl32, Andi),
			NW_EE3_TWO(Sll, Srl), NW_EE3_TWO(Andi, Dsll32), NW_EE3_TWO(Lui, Ori), NW_EE3_TWO(Addu, Addiu), NW_EE3_TWO(Lw, Andi),
			NW_EE3_TWO(Lui, Lw), NW_EE3_TWO(Lui, Addiu), NW_EE3_TWO(Lwc1, Lwc1), NW_EE3_TWO(Lhu, Lw), NW_EE3_TWO(Addu, Sll),
			NW_EE3_TWO(Addiu, Sll), NW_EE3_TWO(Sll, Addiu), NW_EE3_TWO(Ld, Sll), NW_EE3_TWO(Lw, Lhu), NW_EE3_TWO(Addiu, Nop1),
			NW_EE3_TWO(Addu, Lqc2), NW_EE3_TWO(Sw, Lw), NW_EE3_TWO(CLe, Nop1), NW_EE3_TWO(Lw, Lui), NW_EE3_TWO(Sll, Sll),
			NW_EE3_TWO(Daddu, Daddu), NW_EE3_TWO(Daddu, Addiu), NW_EE3_TWO(Addiu, Andi), NW_EE3_TWO(Sw, Addiu), NW_EE3_TWO(Addiu, Lui),
			NW_EE3_TWO(Lhu, Addiu), NW_EE3_TWO(Addiu, Daddu), NW_EE3_TWO(Addiu, Slt), NW_EE3_TWO(Lui, Lui), NW_EE3_TWO(Sll, Lw),
			NW_EE3_TWO(Lqc2, Lqc2), NW_EE3_TWO(Daddu, Sq), NW_EE3_TWO(Swc1, Lwc1), NW_EE3_TWO(Mtc1, Mtc1), NW_EE3_TWO(Sq, Daddu),
			NW_EE3_TWO(Addiu, Lqc2), NW_EE3_TWO(Lui, Addu), NW_EE3_TWO(Sqc2, Addiu), NW_EE3_TWO(Addiu, Slti), NW_EE3_TWO(Swc1, Lb),
			NW_EE3_TWO(Addu, Sltu), NW_EE3_TWO(Lhu, Sll), NW_EE3_TWO(Addu, Lhu), NW_EE3_TWO(Addiu, Lhu),
		};
#undef NW_EE3_TWO
#undef NW_EE3_THREE

		static Handler Single(Handler h)
		{
#define NW_EE3_SAME(op) if (h == Pure<Op::op, true>) return Pure<Op::op>
			NW_EE3_SAME(Addiu); NW_EE3_SAME(Daddiu);
#undef NW_EE3_SAME
			for (u32 major : {0x23u, 0x37u, 0x1eu, 0x2bu, 0x3fu, 0x1fu, 0x20u, 0x24u, 0x21u, 0x25u, 0x28u, 0x29u, 0x31u, 0x39u, 0x36u, 0x3eu})
				if (h == SingleMemory<true>(major))
					return SingleMemory<false>(major);
			return h;
		}

		static bool PairHead(const Block& b, u32 i)
		{
			const Handler h = b.records[i].handler;
			const u32 m1 = b.code[i] >> 26, m2 = b.code[i + 1] >> 26;
			return h == ResolveMemoryPair<false>(m1, m2) || h == ResolveMemoryPair<true>(m1, m2);
		}

		static bool Barrier(const Block& b, u32 i)
		{
			return i > 0 && (IsBranchRecord(b.code[i - 1]) || PairAfterBranch(b.code[i - 1]));
		}
	}

	static void BindFused(Block& b, u32 count)
	{
		if (!s_fused_enabled)
			return;
		u32 i = 0;
		while (i + 1 < count)
		{
			Record& r = b.records[i];
			if (r.handler == Cop2Chain && r.chain > 1)
			{
				i += r.chain;
				continue;
			}
			if (Fused::PairHead(b, i))
			{
				i += 2;
				continue;
			}
			if (Fused::Barrier(b, i))
			{
				++i;
				continue;
			}
			const Handler a = Fused::Single(r.handler), h1 = Fused::Single(b.records[i + 1].handler);
			if (i + 2 < count && !Fused::Barrier(b, i + 2))
			{
				const Handler h2 = Fused::Single(b.records[i + 2].handler);
				Handler hit = nullptr;
				for (const Fused::Entry3& e : Fused::s_three)
					if (e.a == a && e.b == h1 && e.c == h2)
					{
						hit = e.fused;
						break;
					}
				if (hit)
				{
					r.handler = hit;
					i += 3;
					continue;
				}
			}
			Handler hit = nullptr;
			for (const Fused::Entry2& e : Fused::s_two)
				if (e.a == a && e.b == h1)
				{
					hit = e.fused;
					break;
				}
			if (hit)
			{
				r.handler = hit;
				i += 2;
				continue;
			}
			++i;
		}
	}
