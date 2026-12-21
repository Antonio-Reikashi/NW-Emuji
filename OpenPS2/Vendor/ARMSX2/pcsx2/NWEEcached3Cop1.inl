// SPDX-License-Identifier: GPL-3.0-or-later
	template<void (*fn)(u32,u32,u32)>
	static void Cop1(const Record* r,Context* c)
	{
		Publish(r,c);
		fn(r->dst,r->rt,r->sa);
		NW_EE3_NEXT();
	}

#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
	enum class Cop1Op : u8 { Add, Sub, Mul, Madd, Msub };

	template<void (*fn)(u32,u32,u32)>
	static __noinline __attribute__((cold)) void Cop1Refuse(const Record* r, Context* c)
	{
		Publish(r,c);
		fn(r->dst,r->rt,r->sa);
		NW_EE3_NEXT();
	}

#if defined(NW_NOJIT_EE_CACHED3_COP1_LEAN) && NW_NOJIT_EE_CACHED3_COP1_LEAN
	template<void (*fn)(u32,u32,u32)>
	static void Cop1Lean(const Record* r, Context* c)
	{
		if (!c->cop1_environment) [[unlikely]]
		{
			[[clang::musttail]] return Cop1Refuse<fn>(r,c);
		}
		fn(r->dst,r->rt,r->sa);
		NW_EE3_NEXT();
	}

	static __fi s32 Cop1Order(u32 f)
	{
		const s32 magnitude = static_cast<s32>(f & 0x7fffffffu);
		return (f & 0x7f800000u) ? ((f >> 31) ? -magnitude : magnitude) : 0;
	}

	enum class Cop1Cond : u8 { F, Eq, Le, Lt };
	template<Cop1Cond cond>
	static void Cop1Compare(const Record* r, Context* c)
	{
		u32 fcr = fpuRegs.fprc[31];
		bool set = false;
		if constexpr (cond != Cop1Cond::F)
		{
			const s32 a = Cop1Order(fpuRegs.fpr[r->dst].Word()), b = Cop1Order(fpuRegs.fpr[r->rt].Word());
			set = cond == Cop1Cond::Eq ? a == b : cond == Cop1Cond::Le ? a <= b : a < b;
		}
		fpuRegs.fprc[31] = set ? (fcr | 0x00800000u) : (fcr & ~0x00800000u);
		NW_EE3_NEXT();
	}

	template<bool max>
	static void Cop1MinMax(const Record* r, Context* c)
	{
		const s32 a = static_cast<s32>(fpuRegs.fpr[r->dst].Word()), b = static_cast<s32>(fpuRegs.fpr[r->rt].Word());
		const bool negative = a < 0 && b < 0;
		const s32 v = (max != negative) ? std::max(a, b) : std::min(a, b);
		fpuRegs.fpr[r->sa].SetWord(static_cast<u32>(v));
		fpuRegs.fprc[31] &= ~0xc000u;
		NW_EE3_NEXT();
	}
#endif

	template<Cop1Op op, bool accumulator, void (*cold)(u32,u32,u32)>
	static void Cop1Direct(const Record* r, Context* c)
	{
		const u32 a = fpuRegs.fpr[r->dst].Word(), b = fpuRegs.fpr[r->rt].Word();
		if (!c->cop1_environment) [[unlikely]]
		{
			[[clang::musttail]] return Cop1Refuse<cold>(r,c);
		}
		u32 bits;
		bool admitted;
		if constexpr (op == Cop1Op::Add || op == Cop1Op::Sub)
			admitted = EeFpuModel::Cached3::AddSub(a,b,op == Cop1Op::Sub,bits);
		else if constexpr (op == Cop1Op::Mul)
			admitted = EeFpuModel::Cached3::Mul(a,b,bits);
		else
		{
			const u32 ae = (a >> 23) & 255u, be = (b >> 23) & 255u;
			const u32 acc = fpuRegs.ACC.Word(), ce = (acc >> 23) & 255u;
			admitted = ce - 25u <= 225u && ae + be >= 153u && ae + be <= 376u;
			u32 product;
			admitted = admitted && EeFpuModel::Cached3::Mul(a,b,product) &&
				EeFpuModel::Cached3::AddSub(acc,product,op == Cop1Op::Msub,bits);
		}
		if (!admitted) [[unlikely]]
		{
#if defined(NW_NOJIT_EE_CACHED3_COP1_LEAN) && NW_NOJIT_EE_CACHED3_COP1_LEAN
			[[clang::musttail]] return Cop1Lean<cold>(r,c);
#else
			[[clang::musttail]] return Cop1Refuse<cold>(r,c);
#endif
		}
		if constexpr (accumulator) fpuRegs.ACC.SetWord(bits);
		else fpuRegs.fpr[r->sa].SetWord(bits);
		fpuRegs.fprc[31] &= ~0xc000u;
		NW_EE3_NEXT();
	}
#endif
	static Handler ResolveCop1(Record& r,u32 code)
	{
		if ((code>>26)!=0x11) return nullptr;
		r.dst=(code>>11)&31;
		const u32 fmt=(code>>21)&31;
#if defined(NW_NOJIT_EE_CACHED3_COP1_LEAN) && NW_NOJIT_EE_CACHED3_COP1_LEAN
		if (fmt==20 && (code&63)==32) return Cop1Lean<NWEECached3Cop1::CVT_S>;
		if (fmt==16) switch(code&63) {
			case 3: return Cop1Lean<NWEECached3Cop1::DIV_S>;
			case 4: return Cop1Lean<NWEECached3Cop1::SQRT_S>;
			case 22: return Cop1Lean<NWEECached3Cop1::RSQRT_S>;
			case 5: return FpuMove<FpuMoveOp::Abs>;
			case 6: return FpuMove<FpuMoveOp::Move>;
			case 7: return FpuMove<FpuMoveOp::Negate>;
			case 48: return Cop1Compare<Cop1Cond::F>;
			case 50: return Cop1Compare<Cop1Cond::Eq>;
			case 54: return Cop1Compare<Cop1Cond::Le>;
			case 52: return Cop1Compare<Cop1Cond::Lt>;
			case 36: return Cop1Lean<NWEECached3Cop1::CVT_W>;
			case 40: return Cop1MinMax<true>;
			case 41: return Cop1MinMax<false>;
			default: break;
		}
#endif
		if (fmt==20 && (code&63)==32) return Cop1<NWEECached3Cop1::CVT_S>;
		if (fmt!=16) return nullptr;
		switch(code&63) {
			case 0:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Add,false,NWEECached3Cop1::ADD_S>;
#else
				return Cop1<NWEECached3Cop1::ADD_S>;
#endif
			case 1:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Sub,false,NWEECached3Cop1::SUB_S>;
#else
				return Cop1<NWEECached3Cop1::SUB_S>;
#endif
			case 2:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Mul,false,NWEECached3Cop1::MUL_S>;
#else
				return Cop1<NWEECached3Cop1::MUL_S>;
#endif
			case 3: return Cop1<NWEECached3Cop1::DIV_S>;
			case 4: return Cop1<NWEECached3Cop1::SQRT_S>;
			case 22: return Cop1<NWEECached3Cop1::RSQRT_S>;
			case 28:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Madd,false,NWEECached3Cop1::MADD_S>;
#else
				return Cop1<NWEECached3Cop1::MADD_S>;
#endif
			case 29:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Msub,false,NWEECached3Cop1::MSUB_S>;
#else
				return Cop1<NWEECached3Cop1::MSUB_S>;
#endif
			case 30:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Madd,true,NWEECached3Cop1::MADDA_S>;
#else
				return Cop1<NWEECached3Cop1::MADDA_S>;
#endif
			case 31:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Msub,true,NWEECached3Cop1::MSUBA_S>;
#else
				return Cop1<NWEECached3Cop1::MSUBA_S>;
#endif
			case 24:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Add,true,NWEECached3Cop1::ADDA_S>;
#else
				return Cop1<NWEECached3Cop1::ADDA_S>;
#endif
			case 25:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Sub,true,NWEECached3Cop1::SUBA_S>;
#else
				return Cop1<NWEECached3Cop1::SUBA_S>;
#endif
			case 26:
#if defined(NW_NOJIT_EE_CACHED3_COP1_DIRECT) && NW_NOJIT_EE_CACHED3_COP1_DIRECT
				return Cop1Direct<Cop1Op::Mul,true,NWEECached3Cop1::MULA_S>;
#else
				return Cop1<NWEECached3Cop1::MULA_S>;
#endif
			case 5: return Cop1<NWEECached3Cop1::ABS_S>;
			case 7: return Cop1<NWEECached3Cop1::NEG_S>;
			case 6: return Cop1<NWEECached3Cop1::MOV_S>;
			case 48: return Cop1<NWEECached3Cop1::C_F>;
			case 50: return Cop1<NWEECached3Cop1::C_EQ>;
			case 54: return Cop1<NWEECached3Cop1::C_LE>;
			case 52: return Cop1<NWEECached3Cop1::C_LT>;
			case 36: return Cop1<NWEECached3Cop1::CVT_W>;
			case 40: return Cop1<NWEECached3Cop1::MAX_S>;
			case 41: return Cop1<NWEECached3Cop1::MIN_S>;
			default: return nullptr;
		}
	}
