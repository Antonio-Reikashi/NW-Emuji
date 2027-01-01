// SPDX-License-Identifier: GPL-3.0-or-later
	enum class Cop2Op : u8 { Add, Sub, Mul, Madd, Msub, None };
	enum class Cop2Source : u8 { Vector, Broadcast, I, Q, Cross };

#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
	static bool s_cop2_normal = false;

	static void Cop2NormalRefresh()
	{
		const auto& rec = EmuConfig.Cpu.Recompiler;
		s_cop2_normal = rec.vu0MacroNormal && !rec.vu0ExactMode &&
			!EmuConfig.Gamefixes.VUOverflowHack && !EmuConfig.Gamefixes.VuAddSubHack;
	}

	static __fi u8 Cop2Environment()
	{
		u64 fpcr;
		asm volatile("mrs %0, fpcr" : "=r"(fpcr));
		if (fpcr & 0x9f00u) return 0;
		return 1 + s_cop2_normal;
	}
#define NW_EE3_COP2_NORMAL(c) ((c)->cop2_environment == 2)

	static __fi bool Cop2NormalCompute(Cop2Op op, uint32x4_t a, uint32x4_t b, uint32x4_t acc,
		uint32x4_t active, uint32x4_t& bits, u32& sticky)
	{
		using namespace NWEEcop2Math;
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
		if (op == Cop2Op::Add || op == Cop2Op::Sub)
			return !vmaxvq_u32(NormalAddLanes(a,b,op == Cop2Op::Sub,active,bits));
		if (op == Cop2Op::Mul)
			return !vmaxvq_u32(NormalMulLanes(a,b,active,bits));
		{
			uint32x4_t product;
			const auto outside=vorrq_u32(NormalMulLanes(a,b,active,product),NormalAddLanes(acc,product,op == Cop2Op::Msub,active,bits));
			if (vmaxvq_u32(outside)) return false;
			sticky=CauseOnly(product,active);
			return true;
		}
#endif
		if (op == Cop2Op::Add || op == Cop2Op::Sub)
			return NormalAdd(a,b,op == Cop2Op::Sub,active,bits);
		uint32x4_t product;
		if (!NormalMul(a,b,active,product)) return false;
		if (op == Cop2Op::Mul) { bits=product; return true; }
		if (!NormalAdd(acc,product,op == Cop2Op::Msub,active,bits)) return false;
		sticky=CauseOnly(product,active);
		return true;
	}
#else
	static __fi bool Cop2Environment()
	{
		u64 fpcr;
		asm volatile("mrs %0, fpcr" : "=r"(fpcr));
		return !(fpcr & 0x9f00u);
	}
#define NW_EE3_COP2_NORMAL(c) false
#endif

	static __fi void Cop2Commit(u32 packed, u32 causes)
	{
		const u32 cause = NWEEcop2Math::Cause(packed);
		VU0.macflag = (VU0.macflag & 0xffff0000u) | packed;
		VU0.statusflag = (VU0.statusflag & 0xfc0u) | (causes << 6) | cause;
		VU0.VI[REG_MAC_FLAG].UL = VU0.macflag;
		VU0.VI[REG_STATUS_FLAG].UL = (VU0.VI[REG_STATUS_FLAG].UL & 0xff0u) | (VU0.statusflag & 0xfcfu);
	}

	template<Cop2Op op, Cop2Source source>
	static __fi bool Cop2Compute(const Record* r, uint32x4_t acc, uint32x4_t active,
		uint32x4_t& bits, u32& sticky, bool normal)
	{
		using namespace NWEEcop2Math;
		auto a = vld1q_u32(VU0.VF[r->fs].UL);
		uint32x4_t b;
		if constexpr (source == Cop2Source::I) b = All(VU0.VI[REG_I].UL);
		else if constexpr (source == Cop2Source::Q) b = All(VU0.VI[REG_Q].UL);
		else if constexpr (source == Cop2Source::Broadcast) b = All(VU0.VF[r->ft].UL[r->bc]);
		else b = vld1q_u32(VU0.VF[r->ft].UL);
		if constexpr (source == Cop2Source::Cross)
		{
			const u8 ai[16]={4,5,6,7,8,9,10,11,0,1,2,3,12,13,14,15};
			const u8 bi[16]={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
			a=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a),vld1q_u8(ai)));
			b=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(b),vld1q_u8(bi)));
		}
		sticky=0;
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
		if (normal && Cop2NormalCompute(op,a,b,acc,active,bits,sticky)) [[likely]]
			return true;
		sticky=0;
#endif
		if constexpr (op == Cop2Op::Add || op == Cop2Op::Sub)
			return Add(a,b,op == Cop2Op::Sub,active,bits);
		else
		{
			uint32x4_t product;
			if (!Mul(a,b,active,product)) return false;
			if constexpr (op == Cop2Op::Mul) { bits=product; return true; }
			else
			{
				sticky=CauseOnly(product,active);
				return Add(acc,product,op == Cop2Op::Msub,active,bits);
			}
		}
	}

	static __fi uint32x4_t Cop2Store(const Record* r, uint32x4_t acc,
		uint32x4_t active, uint32x4_t bits)
	{
		if (r->acc) return vbslq_u32(active,bits,acc);
		if (r->fd)
			vst1q_u32(VU0.VF[r->fd].UL,vbslq_u32(active,bits,vld1q_u32(VU0.VF[r->fd].UL)));
		return acc;
	}

	static __noinline __attribute__((cold)) void Cop2Slow(const Record* r,Context* c)
	{
		[[clang::musttail]] return Generic(r,c);
	}

#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
	struct Cop2ChainCounters { u64 lengths[9]{}, busy{}, environment{}, rejected[8]{}, completed{}, covered{}, arithmetic{}, solo_rejected{}; };
	static Cop2ChainCounters cop2_chain_stats;
	void ReadCop2ChainStats(u64 out[23])
	{
		for (u32 i=0;i<9;++i) out[i]=cop2_chain_stats.lengths[i];
		out[9]=cop2_chain_stats.busy;out[10]=cop2_chain_stats.environment;
		for (u32 i=0;i<8;++i) out[11+i]=cop2_chain_stats.rejected[i];
		out[19]=cop2_chain_stats.completed;out[20]=cop2_chain_stats.covered;
		out[21]=cop2_chain_stats.arithmetic;out[22]=cop2_chain_stats.solo_rejected;
		cop2_chain_stats={};
	}
#endif

	template<Cop2Op op, Cop2Source source, bool accumulator>
	__attribute__((no_stack_protector)) static void Cop2Arith(const Record* r, Context* c)
	{
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
		++cop2_chain_stats.arithmetic;
#endif
		if ((VU0.VI[REG_VPU_STAT].UL & 1) || !c->cop2_environment) [[unlikely]]
		{
			[[clang::musttail]] return Cop2Slow(r,c);
		}
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
		const auto active=NWEEcop2Math::ActiveOf(r->mask);
#else
		const auto active=NWEEcop2Math::Active(r->mask);
#endif
		const auto acc=vld1q_u32(VU0.ACC.UL);
		uint32x4_t bits;
		u32 sticky;
		if (!Cop2Compute<op,source>(r,acc,active,bits,sticky,NW_EE3_COP2_NORMAL(c))) [[unlikely]]
		{
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
			++cop2_chain_stats.solo_rejected;
#endif
			[[clang::musttail]] return Cop2Slow(r,c);
		}
		const u32 packed=NWEEcop2Math::Pack(bits,active);
		Cop2Commit(packed,NWEEcop2Math::Cause(packed)|sticky);
		if constexpr (accumulator)
			vst1q_u32(VU0.ACC.UL,vbslq_u32(active,bits,acc));
		else if (r->fd)
			vst1q_u32(VU0.VF[r->fd].UL,vbslq_u32(active,bits,vld1q_u32(VU0.VF[r->fd].UL)));
		VU0.code=r->cop2_raw;
		NW_EE3_NEXT();
	}

	template<void (*fn)()>
	__attribute__((no_stack_protector)) static void Cop2Legacy(const Record* r, Context* c)
	{
		if (VU0.VI[REG_VPU_STAT].UL & 1) [[unlikely]]
		{
			[[clang::musttail]] return Cop2Slow(r,c);
		}
		Publish(r,c);
		fn();
		NW_EE3_NEXT();
	}

#if defined(NW_NOJIT_EE_COP2_DIRECT_MOVES) && NW_NOJIT_EE_COP2_DIRECT_MOVES
	enum class Cop2Move : u8 { Qmfc2, Qmtc2, Move, Mr32, Nop };
	template<Cop2Move kind>
	__attribute__((no_stack_protector)) static void Cop2Moves(const Record* r, Context* c)
	{
		if (VU0.VI[REG_VPU_STAT].UL & 1) [[unlikely]]
		{
			[[clang::musttail]] return Cop2Slow(r,c);
		}
		if constexpr (kind == Cop2Move::Qmfc2)
		{
			if (r->ft)
				std::memcpy(cpuRegs.GPR.r[r->ft].UD, VU0.VF[r->fs].UD, 16);
		}
		else if constexpr (kind == Cop2Move::Qmtc2)
		{
			if (r->fs)
				std::memcpy(VU0.VF[r->fs].UD, cpuRegs.GPR.r[r->ft].UD, 16);
		}
		else
		{
			VU0.code=r->cop2_raw;
			if constexpr (kind == Cop2Move::Move || kind == Cop2Move::Mr32)
			{
				if (r->ft)
				{
					auto v=vld1q_u32(VU0.VF[r->fs].UL);
					if constexpr (kind == Cop2Move::Mr32)
						v=vextq_u32(v,v,1);
					const auto active=NWEEcop2Math::Active(r->mask);
					vst1q_u32(VU0.VF[r->ft].UL,vbslq_u32(active,v,vld1q_u32(VU0.VF[r->ft].UL)));
				}
			}
		}
		NW_EE3_NEXT();
	}
#endif

#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
	enum class Cop2Lane : u8 { Max, Mini, Abs, Ftoi, Itof, Clip };
	template<Cop2Lane kind, Cop2Source source, u32 offset>
	__attribute__((no_stack_protector)) static void Cop2Lanes(const Record* r, Context* c)
	{
		using namespace NWEEcop2Math;
		if ((VU0.VI[REG_VPU_STAT].UL & 1) || ((kind == Cop2Lane::Ftoi || kind == Cop2Lane::Itof) && !c->cop2_environment)) [[unlikely]]
		{
			[[clang::musttail]] return Cop2Slow(r,c);
		}
		VU0.code=r->cop2_raw;
		if constexpr (kind == Cop2Lane::Clip)
		{
			s32 value=static_cast<s32>(VU0.VF[r->ft].UL[3]);
			value=(value & 0x7f800000) ? (value & 0x7fffffff) : 0x007fffff;
			const u32* f=VU0.VF[r->fs].UL;
			u32 flag=VU0.clipflag<<6;
			if (static_cast<s32>(f[0]) > value) flag|=0x01;
			if (static_cast<s32>(f[0]^0x80000000u) > value) flag|=0x02;
			if (static_cast<s32>(f[1]) > value) flag|=0x04;
			if (static_cast<s32>(f[1]^0x80000000u) > value) flag|=0x08;
			if (static_cast<s32>(f[2]) > value) flag|=0x10;
			if (static_cast<s32>(f[2]^0x80000000u) > value) flag|=0x20;
			VU0.clipflag=flag & 0xFFFFFF;
			VU0.VI[REG_CLIP_FLAG].UL=VU0.clipflag;
		}
		else
		{
			constexpr bool binary = kind == Cop2Lane::Max || kind == Cop2Lane::Mini;
			const u32 dst = binary ? r->fd : r->ft;
			if (dst)
			{
				const auto a=vld1q_u32(VU0.VF[r->fs].UL);
				uint32x4_t v;
				if constexpr (binary)
				{
					uint32x4_t b;
					if constexpr (source == Cop2Source::I) b=All(VU0.VI[REG_I].UL);
					else if constexpr (source == Cop2Source::Broadcast) b=All(VU0.VF[r->ft].UL[r->bc]);
					else b=vld1q_u32(VU0.VF[r->ft].UL);
					const auto sa=vreinterpretq_s32_u32(a),sb=vreinterpretq_s32_u32(b);
					const auto both=vandq_u32(vcltzq_s32(sa),vcltzq_s32(sb));
					const auto hi=vreinterpretq_u32_s32(vmaxq_s32(sa,sb)),lo=vreinterpretq_u32_s32(vminq_s32(sa,sb));
					v=kind == Cop2Lane::Max ? vbslq_u32(both,lo,hi) : vbslq_u32(both,hi,lo);
				}
				else if constexpr (kind == Cop2Lane::Abs)
					v=vandq_u32(a,All(0x7fffffff));
				else if constexpr (kind == Cop2Lane::Ftoi)
				{
					auto f=vreinterpretq_f32_u32(a);
					if constexpr (offset != 0) f=vmulq_f32(f,vreinterpretq_f32_u32(All(0x3f800000u+(offset<<23))));
					const auto u=vreinterpretq_u32_f32(f);
					const auto big=vcgeq_u32(vandq_u32(u,All(0x7f800000)),All(0x4f000000));
					const auto saturated=vbslq_u32(vtstq_u32(u,All(0x80000000u)),All(0x80000000u),All(0x7fffffff));
					v=vbslq_u32(big,saturated,vreinterpretq_u32_s32(vcvtq_s32_f32(f)));
				}
				else
				{
					auto f=vcvtq_f32_s32(vreinterpretq_s32_u32(a));
					if constexpr (offset != 0) f=vmulq_f32(f,vreinterpretq_f32_u32(All(0x3f800000u-(offset<<23))));
					v=vreinterpretq_u32_f32(f);
				}
				vst1q_u32(VU0.VF[dst].UL,vbslq_u32(Active(r->mask),v,vld1q_u32(VU0.VF[dst].UL)));
			}
		}
		NW_EE3_NEXT();
	}
#define NW_EE3_LANES(kind,source,offset,bcv) (r.bc=(bcv), Cop2Lanes<Cop2Lane::kind,Cop2Source::source,offset>)
#endif

#if defined(NW_NOJIT_EE_COP2_CHAIN) && NW_NOJIT_EE_COP2_CHAIN
	static __fi bool Cop2ChainCompute(const Record* r, uint32x4_t acc, uint32x4_t active,
		uint32x4_t& bits,u32& sticky,bool normal)
	{
		using namespace NWEEcop2Math;
		auto a=vld1q_u32(VU0.VF[r->fs].UL);
		uint32x4_t b;
		switch (static_cast<Cop2Source>(r->source)) {
			case Cop2Source::I: b=All(VU0.VI[REG_I].UL); break;
			case Cop2Source::Q: b=All(VU0.VI[REG_Q].UL); break;
			case Cop2Source::Broadcast: b=All(VU0.VF[r->ft].UL[r->bc]); break;
			default: b=vld1q_u32(VU0.VF[r->ft].UL); break;
		}
		if (static_cast<Cop2Source>(r->source)==Cop2Source::Cross) {
			const u8 ai[16]={4,5,6,7,8,9,10,11,0,1,2,3,12,13,14,15};
			const u8 bi[16]={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
			a=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a),vld1q_u8(ai)));
			b=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(b),vld1q_u8(bi)));
		}
		const auto op=static_cast<Cop2Op>(r->cop2_op);
		sticky=0;
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
		if (normal && Cop2NormalCompute(op,a,b,acc,active,bits,sticky)) [[likely]]
			return true;
		sticky=0;
#endif
		if (op==Cop2Op::Add || op==Cop2Op::Sub)
			return Add(a,b,op==Cop2Op::Sub,active,bits);
		uint32x4_t product;
		if (!Mul(a,b,active,product)) return false;
		if (op==Cop2Op::Mul) { bits=product; return true; }
		sticky=CauseOnly(product,active);
		return Add(acc,product,op==Cop2Op::Msub,active,bits);
	}

#if defined(NW_NOJIT_EE_COP2_CHAIN_LEAN) && NW_NOJIT_EE_COP2_CHAIN_LEAN
	static __fi void Cop2Causes(uint32x4_t v, uint32x4_t active, uint32x4_t& zero, uint32x4_t& sign)
	{
		using namespace NWEEcop2Math;
		zero=vorrq_u32(zero,vandq_u32(vceqq_u32(vandq_u32(v,All(0x7fffffff)),All(0)),active));
		sign=vorrq_u32(sign,vandq_u32(v,active));
	}
	static __fi u32 Cop2CausesReduce(uint32x4_t zero, uint32x4_t sign)
	{
		return (vmaxvq_u32(zero)!=0) | ((vmaxvq_u32(sign)>>31)<<1);
	}
	static __fi bool Cop2ChainComputeLean(const Record* r, uint32x4_t acc, uint32x4_t active,
		uint32x4_t& bits, uint32x4_t& zero, uint32x4_t& sign, bool normal)
	{
		using namespace NWEEcop2Math;
		auto a=vld1q_u32(VU0.VF[r->fs].UL);
		uint32x4_t b;
		switch (static_cast<Cop2Source>(r->source)) {
			case Cop2Source::I: b=All(VU0.VI[REG_I].UL); break;
			case Cop2Source::Q: b=All(VU0.VI[REG_Q].UL); break;
			case Cop2Source::Broadcast: b=All(VU0.VF[r->ft].UL[r->bc]); break;
			default: b=vld1q_u32(VU0.VF[r->ft].UL); break;
		}
		if (static_cast<Cop2Source>(r->source)==Cop2Source::Cross) {
			const u8 ai[16]={4,5,6,7,8,9,10,11,0,1,2,3,12,13,14,15};
			const u8 bi[16]={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
			a=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a),vld1q_u8(ai)));
			b=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(b),vld1q_u8(bi)));
		}
		const auto op=static_cast<Cop2Op>(r->cop2_op);
#if defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
		if (normal) {
			if (op==Cop2Op::Add || op==Cop2Op::Sub) {
				if (NormalAdd(a,b,op==Cop2Op::Sub,active,bits)) return true;
			} else {
				uint32x4_t product;
				if (NormalMul(a,b,active,product)) {
					if (op==Cop2Op::Mul) { bits=product; return true; }
					if (NormalAdd(acc,product,op==Cop2Op::Msub,active,bits)) { Cop2Causes(product,active,zero,sign); return true; }
				}
			}
		}
#endif
		if (op==Cop2Op::Add || op==Cop2Op::Sub)
			return Add(a,b,op==Cop2Op::Sub,active,bits);
		uint32x4_t product;
		if (!Mul(a,b,active,product)) return false;
		if (op==Cop2Op::Mul) { bits=product; return true; }
		if (!Add(acc,product,op==Cop2Op::Msub,active,bits)) return false;
		Cop2Causes(product,active,zero,sign);
		return true;
	}
#if defined(NW_NOJIT_EE_COP2_CHAIN_STEPS) && NW_NOJIT_EE_COP2_CHAIN_STEPS
	template<Cop2Op op, Cop2Source source>
	static __fi bool Cop2ChainStep(const Record* r, uint32x4_t acc, uint32x4_t active,
		uint32x4_t& bits, uint32x4_t& zero, uint32x4_t& sign, bool normal)
	{
		using namespace NWEEcop2Math;
		auto a=vld1q_u32(VU0.VF[r->fs].UL);
		uint32x4_t b;
		if constexpr (source == Cop2Source::I) b=All(VU0.VI[REG_I].UL);
		else if constexpr (source == Cop2Source::Q) b=All(VU0.VI[REG_Q].UL);
		else if constexpr (source == Cop2Source::Broadcast) b=All(VU0.VF[r->ft].UL[r->bc]);
		else b=vld1q_u32(VU0.VF[r->ft].UL);
		if constexpr (source == Cop2Source::Cross) {
			const u8 ai[16]={4,5,6,7,8,9,10,11,0,1,2,3,12,13,14,15};
			const u8 bi[16]={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
			a=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a),vld1q_u8(ai)));
			b=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(b),vld1q_u8(bi)));
		}
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
		if (normal) {
			if constexpr (op==Cop2Op::Add || op==Cop2Op::Sub) {
				if (!vmaxvq_u32(NormalAddLanes(a,b,op==Cop2Op::Sub,active,bits))) return true;
			} else if constexpr (op==Cop2Op::Mul) {
				if (!vmaxvq_u32(NormalMulLanes(a,b,active,bits))) return true;
			} else {
				uint32x4_t product;
				const auto outside=vorrq_u32(NormalMulLanes(a,b,active,product),NormalAddLanes(acc,product,op==Cop2Op::Msub,active,bits));
				if (!vmaxvq_u32(outside)) { Cop2Causes(product,active,zero,sign); return true; }
			}
		}
#elif defined(NW_NOJIT_VU0_MACRO_NORMAL) && NW_NOJIT_VU0_MACRO_NORMAL
		if (normal) {
			if constexpr (op==Cop2Op::Add || op==Cop2Op::Sub) {
				if (NormalAdd(a,b,op==Cop2Op::Sub,active,bits)) return true;
			} else {
				uint32x4_t product;
				if (NormalMul(a,b,active,product)) {
					if constexpr (op==Cop2Op::Mul) { bits=product; return true; }
					else if (NormalAdd(acc,product,op==Cop2Op::Msub,active,bits)) { Cop2Causes(product,active,zero,sign); return true; }
				}
			}
		}
#endif
		if constexpr (op==Cop2Op::Add || op==Cop2Op::Sub)
			return Add(a,b,op==Cop2Op::Sub,active,bits);
		else
		{
			uint32x4_t product;
			if (!Mul(a,b,active,product)) return false;
			if constexpr (op==Cop2Op::Mul) { bits=product; return true; }
			else
			{
				if (!Add(acc,product,op==Cop2Op::Msub,active,bits)) return false;
				Cop2Causes(product,active,zero,sign);
				return true;
			}
		}
	}

	static __fi bool Cop2ChainDispatch(const Record* r, uint32x4_t acc, uint32x4_t active,
		uint32x4_t& bits, uint32x4_t& zero, uint32x4_t& sign, bool normal)
	{
#define NW_EE3_STEP(o,src) case static_cast<u32>(Cop2Op::o)*5+static_cast<u32>(Cop2Source::src): \
		return Cop2ChainStep<Cop2Op::o,Cop2Source::src>(r,acc,active,bits,zero,sign,normal);
#define NW_EE3_STEPS(o) NW_EE3_STEP(o,Vector) NW_EE3_STEP(o,Broadcast) NW_EE3_STEP(o,I) NW_EE3_STEP(o,Q) NW_EE3_STEP(o,Cross)
		switch (static_cast<u32>(r->cop2_op)*5+r->source) {
			NW_EE3_STEPS(Add) NW_EE3_STEPS(Sub) NW_EE3_STEPS(Mul) NW_EE3_STEPS(Madd) NW_EE3_STEPS(Msub)
		}
#undef NW_EE3_STEPS
#undef NW_EE3_STEP
		__builtin_unreachable();
	}
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
	template<Cop2Op op, Cop2Source source, bool to_acc>
	static __fi bool Cop2LeanStep(const Record* r, uint32x4_t& acc, uint32x4_t active,
		uint32x4_t& bits, uint32x4_t& zero, uint32x4_t& sign, bool normal)
	{
		if (!Cop2ChainStep<op,source>(r,acc,active,bits,zero,sign,normal)) return false;
		Cop2Causes(bits,active,zero,sign);
		if constexpr (to_acc)
			acc=vbslq_u32(active,bits,acc);
		else if (r->fd)
			vst1q_u32(VU0.VF[r->fd].UL,vbslq_u32(active,bits,vld1q_u32(VU0.VF[r->fd].UL)));
		return true;
	}

	static __fi bool Cop2LeanDispatch(const Record* r, uint32x4_t& acc, uint32x4_t active,
		uint32x4_t& bits, uint32x4_t& zero, uint32x4_t& sign, bool normal)
	{
#define NW_EE3_STEP(o,src,a) case (static_cast<u32>(Cop2Op::o)*5+static_cast<u32>(Cop2Source::src))*2+a: \
		return Cop2LeanStep<Cop2Op::o,Cop2Source::src,a>(r,acc,active,bits,zero,sign,normal);
#define NW_EE3_STEPS(o,a) NW_EE3_STEP(o,Vector,a) NW_EE3_STEP(o,Broadcast,a) NW_EE3_STEP(o,I,a) NW_EE3_STEP(o,Q,a) NW_EE3_STEP(o,Cross,a)
		switch (r->cop2_step) {
			NW_EE3_STEPS(Add,0) NW_EE3_STEPS(Sub,0) NW_EE3_STEPS(Mul,0) NW_EE3_STEPS(Madd,0) NW_EE3_STEPS(Msub,0)
			NW_EE3_STEPS(Add,1) NW_EE3_STEPS(Sub,1) NW_EE3_STEPS(Mul,1) NW_EE3_STEPS(Madd,1) NW_EE3_STEPS(Msub,1)
		}
#undef NW_EE3_STEPS
#undef NW_EE3_STEP
		__builtin_unreachable();
	}
#endif
#endif
#endif

#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
#define NW_EE3_COP2_ACTIVE(mask) NWEEcop2Math::ActiveOf(mask)
#else
#define NW_EE3_COP2_ACTIVE(mask) NWEEcop2Math::Active(mask)
#endif
	__attribute__((no_stack_protector)) static void Cop2Chain(const Record* r, Context* c)
	{
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
		++cop2_chain_stats.lengths[r->chain];
#endif
		if ((VU0.VI[REG_VPU_STAT].UL & 1) || !c->cop2_environment) [[unlikely]]
		{
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
			if (VU0.VI[REG_VPU_STAT].UL & 1) ++cop2_chain_stats.busy;
			else ++cop2_chain_stats.environment;
#endif
			[[clang::musttail]] return r->single(r,c);
		}
		auto acc=vld1q_u32(VU0.ACC.UL);
		const bool normal=NW_EE3_COP2_NORMAL(c);
#if defined(NW_NOJIT_EE_COP2_CHAIN_LEAN) && NW_NOJIT_EE_COP2_CHAIN_LEAN
		auto zero=NWEEcop2Math::All(0),sign=NWEEcop2Math::All(0);
#else
		u32 causes=0;
#endif
		auto last_bits=NWEEcop2Math::All(0);
		const Record* first=r;
		const Record* end=r+r->chain;
		for (;r!=end;++r)
		{
			const auto active=NW_EE3_COP2_ACTIVE(r->mask);
			uint32x4_t bits;
#if defined(NW_NOJIT_EE_COP2_CHAIN_LEAN) && NW_NOJIT_EE_COP2_CHAIN_LEAN
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
			if (!Cop2LeanDispatch(r,acc,active,bits,zero,sign,normal)) [[unlikely]]
#elif defined(NW_NOJIT_EE_COP2_CHAIN_STEPS) && NW_NOJIT_EE_COP2_CHAIN_STEPS
			if (!Cop2ChainDispatch(r,acc,active,bits,zero,sign,normal)) [[unlikely]]
#else
			if (!Cop2ChainComputeLean(r,acc,active,bits,zero,sign,normal)) [[unlikely]]
#endif
			{
				if (r!=first) {
					vst1q_u32(VU0.ACC.UL,acc);
					Cop2Commit(NWEEcop2Math::Pack(last_bits,NW_EE3_COP2_ACTIVE((r-1)->mask)),Cop2CausesReduce(zero,sign));
					VU0.code=(r-1)->cop2_raw;
				}
#else
			u32 sticky;
			if (!Cop2ChainCompute(r,acc,active,bits,sticky,normal)) [[unlikely]]
			{
				if (r!=first) {
					vst1q_u32(VU0.ACC.UL,acc);
					Cop2Commit(NWEEcop2Math::Pack(last_bits,NW_EE3_COP2_ACTIVE((r-1)->mask)),causes);
					VU0.code=(r-1)->cop2_raw;
				}
#endif
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
				++cop2_chain_stats.rejected[r-first]; cop2_chain_stats.covered+=r-first; cop2_chain_stats.arithmetic+=r-first;
#endif
				[[clang::musttail]] return r->single(r,c);
			}
			last_bits=bits;
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
		}
#else
#if defined(NW_NOJIT_EE_COP2_CHAIN_LEAN) && NW_NOJIT_EE_COP2_CHAIN_LEAN
			Cop2Causes(bits,active,zero,sign);
#else
			causes|=NWEEcop2Math::CauseOnly(bits,active)|sticky;
#endif
			acc=Cop2Store(r,acc,active,bits);
		}
#endif
		vst1q_u32(VU0.ACC.UL,acc);
#if defined(NW_NOJIT_EE_COP2_CHAIN_LEAN) && NW_NOJIT_EE_COP2_CHAIN_LEAN
		Cop2Commit(NWEEcop2Math::Pack(last_bits,NW_EE3_COP2_ACTIVE((r-1)->mask)),Cop2CausesReduce(zero,sign));
#else
		Cop2Commit(NWEEcop2Math::Pack(last_bits,NW_EE3_COP2_ACTIVE((r-1)->mask)),causes);
#endif
		VU0.code=(r-1)->cop2_raw;
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
		++cop2_chain_stats.completed; cop2_chain_stats.covered+=r-first; cop2_chain_stats.arithmetic+=r-first;
#endif
		[[clang::musttail]] return r->handler(r,c);
	}
#endif

	static Handler ResolveCop2(Record& r,u32 code)
	{
		if ((code>>26)!=0x12) return nullptr;
		r.cop2_raw=code; r.fs=(code>>11)&31; r.ft=(code>>16)&31; r.fd=(code>>6)&31; r.mask=(code>>21)&15;
		r.cop2_op=static_cast<u8>(Cop2Op::None);
		const u32 format=(code>>21)&31;
		if (format<16) {
			if (code&1) return nullptr;
			switch(format) {
#if defined(NW_NOJIT_EE_COP2_DIRECT_MOVES) && NW_NOJIT_EE_COP2_DIRECT_MOVES
			case 1: return Cop2Moves<Cop2Move::Qmfc2>;
			case 5: return Cop2Moves<Cop2Move::Qmtc2>;
#else
			case 1: return Cop2Legacy<QMFC2>;
			case 5: return Cop2Legacy<QMTC2>;
#endif
			case 2: return Cop2Legacy<CFC2>;
			case 6: if (r.fs!=REG_FBRST && r.fs!=REG_CMSAR1) return Cop2Legacy<CTC2>; break;
			}
			return nullptr;
		}
		if ((code&63)<60) switch(code&63) {
			case 0: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,false>;
			case 1: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,false>;
			case 2: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,false>;
			case 3: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,false>;
			case 4: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,false>;
			case 5: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,false>;
			case 6: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,false>;
			case 7: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,false>;
			case 8: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,false>;
			case 9: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,false>;
			case 10: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,false>;
			case 11: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,false>;
			case 12: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,false>;
			case 13: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,false>;
			case 14: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,false>;
			case 15: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,false>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 16: return NW_EE3_LANES(Max,Broadcast,0,0);
#else
			case 16: return Cop2Legacy<VMAXx>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 17: return NW_EE3_LANES(Max,Broadcast,0,1);
#else
			case 17: return Cop2Legacy<VMAXy>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 18: return NW_EE3_LANES(Max,Broadcast,0,2);
#else
			case 18: return Cop2Legacy<VMAXz>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 19: return NW_EE3_LANES(Max,Broadcast,0,3);
#else
			case 19: return Cop2Legacy<VMAXw>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 20: return NW_EE3_LANES(Mini,Broadcast,0,0);
#else
			case 20: return Cop2Legacy<VMINIx>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 21: return NW_EE3_LANES(Mini,Broadcast,0,1);
#else
			case 21: return Cop2Legacy<VMINIy>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 22: return NW_EE3_LANES(Mini,Broadcast,0,2);
#else
			case 22: return Cop2Legacy<VMINIz>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 23: return NW_EE3_LANES(Mini,Broadcast,0,3);
#else
			case 23: return Cop2Legacy<VMINIw>;
#endif
			case 24: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,false>;
			case 25: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,false>;
			case 26: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,false>;
			case 27: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,false>;
			case 28: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::Q,false>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 29: return NW_EE3_LANES(Max,I,0,0);
#else
			case 29: return Cop2Legacy<VMAXi>;
#endif
			case 30: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::I,false>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 31: return NW_EE3_LANES(Mini,I,0,0);
#else
			case 31: return Cop2Legacy<VMINIi>;
#endif
			case 32: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::Q,false>;
			case 33: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::Q,false>;
			case 34: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::I,false>;
			case 35: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::I,false>;
			case 36: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::Q,false>;
			case 37: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Q,false>;
			case 38: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::I,false>;
			case 39: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::I,false>;
			case 40: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Add,Cop2Source::Vector,false>;
			case 41: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Madd,Cop2Source::Vector,false>;
			case 42: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Mul,Cop2Source::Vector,false>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 43: return NW_EE3_LANES(Max,Vector,0,0);
#else
			case 43: return Cop2Legacy<VMAX>;
#endif
			case 44: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Sub,Cop2Source::Vector,false>;
			case 45: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Vector,false>;
			case 46: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Cross); r.bc=0; r.acc=0; return Cop2Arith<Cop2Op::Msub,Cop2Source::Cross,false>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 47: return NW_EE3_LANES(Mini,Vector,0,0);
#else
			case 47: return Cop2Legacy<VMINI>;
#endif
		}
		else switch((code&3)|((code>>4)&124)) {
			case 0: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,true>;
			case 1: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,true>;
			case 2: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,true>;
			case 3: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::Broadcast,true>;
			case 4: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,true>;
			case 5: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,true>;
			case 6: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,true>;
			case 7: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::Broadcast,true>;
			case 8: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,true>;
			case 9: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,true>;
			case 10: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,true>;
			case 11: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::Broadcast,true>;
			case 12: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,true>;
			case 13: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,true>;
			case 14: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,true>;
			case 15: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::Broadcast,true>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 16: return NW_EE3_LANES(Itof,Vector,0,0);
#else
			case 16: return Cop2Legacy<VITOF0>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 17: return NW_EE3_LANES(Itof,Vector,4,0);
#else
			case 17: return Cop2Legacy<VITOF4>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 18: return NW_EE3_LANES(Itof,Vector,12,0);
#else
			case 18: return Cop2Legacy<VITOF12>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 19: return NW_EE3_LANES(Itof,Vector,15,0);
#else
			case 19: return Cop2Legacy<VITOF15>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 20: return NW_EE3_LANES(Ftoi,Vector,0,0);
#else
			case 20: return Cop2Legacy<VFTOI0>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 21: return NW_EE3_LANES(Ftoi,Vector,4,0);
#else
			case 21: return Cop2Legacy<VFTOI4>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 22: return NW_EE3_LANES(Ftoi,Vector,12,0);
#else
			case 22: return Cop2Legacy<VFTOI12>;
#endif
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 23: return NW_EE3_LANES(Ftoi,Vector,15,0);
#else
			case 23: return Cop2Legacy<VFTOI15>;
#endif
			case 24: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,true>;
			case 25: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=1; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,true>;
			case 26: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=2; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,true>;
			case 27: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Broadcast); r.bc=3; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Broadcast,true>;
			case 28: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Q,true>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 29: return NW_EE3_LANES(Abs,Vector,0,0);
#else
			case 29: return Cop2Legacy<VABS>;
#endif
			case 30: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::I,true>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_LANES) && NW_NOJIT_EE_COP2_DIRECT_LANES
			case 31: return NW_EE3_LANES(Clip,Vector,0,0);
#else
			case 31: return Cop2Legacy<VCLIPw>;
#endif
			case 32: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::Q,true>;
			case 33: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::Q,true>;
			case 34: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::I,true>;
			case 35: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::I,true>;
			case 36: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::Q,true>;
			case 37: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Q); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::Q,true>;
			case 38: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::I,true>;
			case 39: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::I); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::I,true>;
			case 40: r.cop2_op=static_cast<u8>(Cop2Op::Add); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Add,Cop2Source::Vector,true>;
			case 41: r.cop2_op=static_cast<u8>(Cop2Op::Madd); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Madd,Cop2Source::Vector,true>;
			case 42: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Vector,true>;
			case 44: r.cop2_op=static_cast<u8>(Cop2Op::Sub); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Sub,Cop2Source::Vector,true>;
			case 45: r.cop2_op=static_cast<u8>(Cop2Op::Msub); r.source=static_cast<u8>(Cop2Source::Vector); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Msub,Cop2Source::Vector,true>;
			case 46: r.cop2_op=static_cast<u8>(Cop2Op::Mul); r.source=static_cast<u8>(Cop2Source::Cross); r.bc=0; r.acc=1; return Cop2Arith<Cop2Op::Mul,Cop2Source::Cross,true>;
#if defined(NW_NOJIT_EE_COP2_DIRECT_MOVES) && NW_NOJIT_EE_COP2_DIRECT_MOVES
			case 47: return Cop2Moves<Cop2Move::Nop>;
			case 48: return Cop2Moves<Cop2Move::Move>;
			case 49: return Cop2Moves<Cop2Move::Mr32>;
#else
			case 47: return Cop2Legacy<VNOP>;
			case 48: return Cop2Legacy<VMOVE>;
			case 49: return Cop2Legacy<VMR32>;
#endif
		}
		return nullptr;
	}
