// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

enum class Arith : u8 { Add, Sub, Mul, Madd, Msub };
enum class Dest : u8 { VF, Acc, None };
enum class With : u8 { None, LQ, SQ, LQI, SQI, LQm, SQm, AddImm, Add, And, Or, ToVi, AddImmKeep, AddKeep, Count };

[[gnu::always_inline]] inline uint32x4_t Bits(float32x4_t v) { return vreinterpretq_u32_f32(v); }
[[gnu::always_inline]] inline float32x4_t Flt(uint32x4_t v) { return vreinterpretq_f32_u32(v); }
[[gnu::always_inline]] inline uint32x4_t LoadQ(void* base, u32 off) { return vld1q_u32(&At<u32>(base, off)); }
[[gnu::always_inline]] inline void StoreQ(void* base, u32 off, uint32x4_t v) { vst1q_u32(&At<u32>(base, off), v); }
[[gnu::always_inline]] inline uint32x4_t MaskBytes(u32 off)
{
	return vld1q_u32(reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(&Masks) + off));
}

template <Arith O>
[[gnu::always_inline]] inline float32x4_t Accumulate(float32x4_t acc, float32x4_t p)
{
	if constexpr (O == Arith::Madd)
		return vaddq_f32(acc, p);
	else if constexpr (O == Arith::Msub)
		return vsubq_f32(acc, p);
	else
		return p;
}

template <Arith O, bool Scalar>
[[gnu::always_inline]] inline float32x4_t Compute(VURegs* vu, u32 fs, u32 ft, float32x4_t acc)
{
	const float32x4_t a = Flt(LoadQ(vu, fs));
	if constexpr (O == Arith::Add || O == Arith::Sub)
	{
		const float32x4_t b = Scalar ? vdupq_n_f32(At<float>(vu, ft)) : Flt(LoadQ(vu, ft));
		return O == Arith::Add ? vaddq_f32(a, b) : vsubq_f32(a, b);
	}
	else if constexpr (Scalar)
		return Accumulate<O>(acc, vmulq_n_f32(a, At<float>(vu, ft)));
	else
		return Accumulate<O>(acc, vmulq_f32(a, Flt(LoadQ(vu, ft))));
}

template <Dest D, bool Full, bool Flag>
[[gnu::always_inline]] inline void Commit(VURegs* vu, Ctx* cx, float32x4_t v, float32x4_t& acc, u32 fd, u32 flag, u32 mask)
{
	if constexpr (Full)
	{
		if constexpr (Flag)
			StoreQ(cx, flag, Bits(v));
		if constexpr (D == Dest::VF)
			StoreQ(vu, fd, Bits(v));
		else if constexpr (D == Dest::Acc)
			acc = v;
	}
	else
	{
		const uint32x4_t m = MaskBytes(mask);
		if constexpr (Flag)
			StoreQ(cx, flag, Bits(vbslq_f32(m, v, vdupq_n_f32(1.0f))));
		if constexpr (D == Dest::VF)
			StoreQ(vu, fd, vbslq_u32(m, Bits(v), LoadQ(vu, fd)));
		else if constexpr (D == Dest::Acc)
			acc = vbslq_f32(m, v, acc);
	}
}

[[gnu::always_inline]] inline u32 MemAt(VURegs* vu, u32 vi, u32 imm) { return ((At<u16>(vu, vi) + imm) & 0x3ffu) << 4; }

[[gnu::always_inline]] inline bool TouchesKick(Ctx* cx, u32 addr)
{
	if (__builtin_expect(((addr - cx->kickLo) & 0x3fffu) >= cx->kickLen, 1))
		return false;
	cx->touched = addr;
	return true;
}
static void KickCatchUp(Ctx* cx, VURegs* vu, u64 cycle, u32 store);
template <Fn F>
NX_COLD Touch(NX_PARAMS)
{
	KickCatchUp(cx, vu, static_cast<u64>(cx->limit - left) + reinterpret_cast<const Rec*>(r)->lo, cx->touched);
	[[clang::musttail]] return F(NX_ARGS);
}

template <With W>
constexpr bool IsStore = W == With::SQ || W == With::SQI || W == With::SQm;
template <With W>
constexpr bool IsLoad = W == With::LQ || W == With::LQI || W == With::LQm;

template <With W>
[[gnu::always_inline]] inline u32 JoinedAddress(VURegs* vu, const Rec& q)
{
	if constexpr (IsStore<W> || IsLoad<W>)
		return MemAt(vu, q.f, q.g);
	else
		return 0;
}
template <With W>
[[gnu::always_inline]] inline void Joined(VURegs* vu, u8* mem, Ctx* cx, const Rec& q, u32 addr)
{
	if constexpr (W == With::LQ || W == With::LQI)
		StoreQ(vu, q.h, LoadQ(mem, addr));
	if constexpr (W == With::LQm)
		StoreQ(vu, q.h, vbslq_u32(MaskBytes(q.hi), LoadQ(mem, addr), LoadQ(vu, q.h)));
	if constexpr (W == With::SQ || W == With::SQI)
		StoreQ(mem, addr, LoadQ(vu, q.h));
	if constexpr (W == With::SQm)
		StoreQ(mem, addr, vbslq_u32(MaskBytes(q.hi), LoadQ(vu, q.h), LoadQ(mem, addr)));
	if constexpr (W == With::LQI || W == With::SQI)
		At<u16>(vu, q.f) = static_cast<u16>(At<u16>(vu, q.f) + 1);
	if constexpr (W == With::AddImm || W == With::Add || W == With::AddImmKeep || W == With::AddKeep)
	{
		const u16 x = At<u16>(vu, q.f);
		if constexpr (W == With::AddImmKeep || W == With::AddKeep)
			At<u16>(cx, q.hi) = x;
		At<u16>(vu, q.h) = static_cast<u16>(x + (W == With::AddImm || W == With::AddImmKeep ? q.g : At<u16>(vu, q.g)));
	}
	if constexpr (W == With::And)
		At<u16>(vu, q.h) = At<u16>(vu, q.f) & At<u16>(vu, q.g);
	if constexpr (W == With::Or)
		At<u16>(vu, q.h) = At<u16>(vu, q.f) | At<u16>(vu, q.g);
	if constexpr (W == With::ToVi)
		At<u16>(vu, q.h) = At<u16>(vu, q.f);
}

template <Arith O, bool Scalar, Dest D, bool Full, bool Flag, With W, bool Checked = true>
NX_HOT Upper(NX_PARAMS)
{
	NX_REC;
	const u32 addr = JoinedAddress<W>(vu, q);
	if constexpr (IsStore<W> && Checked)
	{
		if (TouchesKick(cx, addr))
		{ [[clang::musttail]] return Touch<Upper<O, Scalar, D, Full, Flag, W, false>>(NX_ARGS); }
	}
	const float32x4_t v = Compute<O, Scalar>(vu, q.a, q.b, acc);
	Commit<D, Full, Flag>(vu, cx, v, acc, q.c, q.d, q.e);
	Joined<W>(vu, mem, cx, q, addr);
	NX_NEXT(sizeof(Rec));
}

template <bool Sub, Dest D, bool Flag>
NX_HOT Cross(NX_PARAMS)
{
	NX_REC;
	alignas(16) static constexpr u8 order[2][16] = {
		{4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 255, 255, 255, 255}, {8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 255, 255, 255, 255}};
	const float32x4_t a = vreinterpretq_f32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(LoadQ(vu, q.a)), vld1q_u8(order[0])));
	const float32x4_t b = vreinterpretq_f32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(LoadQ(vu, q.b)), vld1q_u8(order[1])));
	const float32x4_t v = Accumulate<Sub ? Arith::Msub : Arith::Mul>(acc, vmulq_f32(a, b));
	Commit<D, false, Flag>(vu, cx, v, acc, q.c, q.d, q.e);
	NX_NEXT(sizeof(Rec));
}

enum class Misc : u8 { Max, Mini, Abs, Itof0, Itof4, Itof12, Itof15, Ftoi0, Ftoi4, Ftoi12, Ftoi15 };

template <Misc O, bool Scalar>
[[gnu::always_inline]] inline uint32x4_t MiscValue(VURegs* vu, u32 fs, u32 ft)
{
	const uint32x4_t a = LoadQ(vu, fs);
	if constexpr (O == Misc::Max || O == Misc::Mini)
	{
		const uint32x4_t b = Scalar ? vdupq_n_u32(At<u32>(vu, ft)) : LoadQ(vu, ft);
		const int32x4_t sa = vreinterpretq_s32_u32(a), sb = vreinterpretq_s32_u32(b);
		const uint32x4_t lo = vreinterpretq_u32_s32(vminq_s32(sa, sb)), hi = vreinterpretq_u32_s32(vmaxq_s32(sa, sb));
		const uint32x4_t negative = vcltzq_s32(vreinterpretq_s32_u32(vandq_u32(a, b)));
		return O == Misc::Max ? vbslq_u32(negative, lo, hi) : vbslq_u32(negative, hi, lo);
	}
	else if constexpr (O == Misc::Abs)
		return vbicq_u32(a, vdupq_n_u32(0x80000000u));
	else if constexpr (O >= Misc::Ftoi0)
	{
		constexpr u32 shift = O == Misc::Ftoi4 ? 4 : O == Misc::Ftoi12 ? 12 : O == Misc::Ftoi15 ? 15 : 0;
		float32x4_t v = Flt(a);
		if constexpr (shift)
			v = vmulq_f32(v, Flt(vdupq_n_u32(0x3f800000u + (shift << 23))));
		const uint32x4_t scaled = Bits(v);
		const uint32x4_t big = vcgeq_u32(vandq_u32(scaled, vdupq_n_u32(0x7f800000u)), vdupq_n_u32(0x4f000000u));
		const uint32x4_t edge = veorq_u32(vdupq_n_u32(0x7fffffffu), vcltzq_s32(vreinterpretq_s32_u32(scaled)));
		return vbslq_u32(big, edge, vreinterpretq_u32_s32(vcvtq_s32_f32(v)));
	}
	else
	{
		constexpr u32 shift = O == Misc::Itof4 ? 4 : O == Misc::Itof12 ? 12 : O == Misc::Itof15 ? 15 : 0;
		float32x4_t v = vcvtq_f32_s32(vreinterpretq_s32_u32(a));
		if constexpr (shift)
		{
			asm volatile("" : "+w"(v));
			v = vmulq_f32(v, Flt(vdupq_n_u32(0x3f800000u - (shift << 23))));
		}
		return Bits(v);
	}
}

template <Misc O, bool Scalar, bool Full, With W, bool Checked = true>
NX_HOT MiscOp(NX_PARAMS)
{
	NX_REC;
	const u32 addr = JoinedAddress<W>(vu, q);
	if constexpr (IsStore<W> && Checked)
	{
		if (TouchesKick(cx, addr))
		{ [[clang::musttail]] return Touch<MiscOp<O, Scalar, Full, W, false>>(NX_ARGS); }
	}
	const uint32x4_t v = MiscValue<O, Scalar>(vu, q.a, q.b);
	if constexpr (Full)
		StoreQ(vu, q.c, v);
	else
		StoreQ(vu, q.c, vbslq_u32(MaskBytes(q.e), v, LoadQ(vu, q.c)));
	Joined<W>(vu, mem, cx, q, addr);
	NX_NEXT(sizeof(Rec));
}

NX_HOT ClipOp(NX_PARAMS)
{
	NX_REC;
	const u32 w = At<u32>(vu, q.b);
	const int32x4_t limit = vdupq_n_s32(static_cast<s32>((w & 0x7f800000u) ? w & 0x7fffffffu : 0x007fffffu));
	const uint32x4_t a = LoadQ(vu, q.a);
	const uint32x4_t pos = vcgtq_s32(vreinterpretq_s32_u32(a), limit);
	const uint32x4_t neg = vcgtq_s32(vreinterpretq_s32_u32(veorq_u32(a, vdupq_n_u32(0x80000000u))), limit);
	alignas(16) static constexpr u32 weights[2][4] = {{1, 4, 16, 0}, {2, 8, 32, 0}};
	const u32 flags = vaddvq_u32(vorrq_u32(vandq_u32(pos, vld1q_u32(weights[0])), vandq_u32(neg, vld1q_u32(weights[1]))));
	const u32 clip = ((cx->clipLive << 6) | flags) & 0xffffffu;
	cx->clipLive = clip;
	At<u32>(cx, q.d) = clip;
	NX_NEXT(sizeof(Rec));
}

NX_HOT PacketOp(NX_PARAMS)
{
	NX_REC;
	++g_stat[StSafeOps];
	const auto& packet = *static_cast<const Arithmetic::Packet*>(q.ptr);
	vst1q_f32(vu->ACC.F, acc);
	vu->statusflag = 0xC0u | cx->uoLive;
	vu->code = packet.originalCode;
	packet.execute(*static_cast<Arithmetic::Context*>(cx->arith), packet);
	acc = vld1q_f32(vu->ACC.F);
	const u32 mac = vu->macflag;
	if (const u32 bits = vu->statusflag & 0x300u & ~cx->uoLive)
		RaiseSticky(cx, static_cast<u64>(cx->limit - left) + q.f, bits);
	if (q.d != 0xffffu)
		StoreQ(cx, q.d, MacWord(mac));
	NX_NEXT(sizeof(Rec));
}

[[gnu::always_inline]] inline uint32x4_t Rank(uint32x4_t w)
{
	const uint32x4_t m = vshlq_n_u32(w, 1);
	return vbicq_u32(vsubq_u32(m, vdupq_n_u32(0x01000000u)), vceqzq_u32(m));
}

template <Arith O, bool Scalar, Dest D, bool Full, bool Flag>
NX_HOT Screened(NX_PARAMS)
{
	NX_REC;
	uint32x4_t rank = vmaxq_u32(Rank(LoadQ(vu, q.a)), Rank(Scalar ? vdupq_n_u32(At<u32>(vu, q.b)) : LoadQ(vu, q.b)));
	if constexpr (O == Arith::Madd || O == Arith::Msub)
		rank = vmaxq_u32(rank, Rank(Bits(acc)));
	if constexpr (!Full)
		rank = vandq_u32(rank, MaskBytes(q.e));
	if (__builtin_expect(vmaxvq_u32(rank) > 0xfdffffffu, 0))
	{
		[[clang::musttail]] return PacketOp(NX_ARGS);
	}
	const float32x4_t v = Compute<O, Scalar>(vu, q.a, q.b, acc);
	Commit<D, Full, Flag>(vu, cx, v, acc, q.c, q.d, q.e);
	NX_NEXT(sizeof(Rec));
}

[[gnu::always_inline]] inline uint32x4_t Exponent(uint32x4_t w) { return vandq_u32(vshrq_n_u32(w, 23), vdupq_n_u32(255)); }

template <bool Sub>
[[gnu::always_inline]] inline bool ExactSum(uint32x4_t a, uint32x4_t b, const uint32x4_t* m, float32x4_t& v)
{
	const uint32x4_t sign = vdupq_n_u32(0x80000000u);
	const int32x4_t diff = vsubq_s32(vreinterpretq_s32_u32(Exponent(a)), vreinterpretq_s32_u32(Exponent(b)));
	const int32x4_t neg = vnegq_s32(diff);
	const uint32x4_t bShift = vandq_u32(vcgeq_s32(diff, vdupq_n_s32(2)), vcltq_s32(diff, vdupq_n_s32(25)));
	const uint32x4_t aShift = vandq_u32(vcgeq_s32(neg, vdupq_n_s32(2)), vcltq_s32(neg, vdupq_n_s32(25)));
	const int32x4_t bCount = vbslq_s32(bShift, vsubq_s32(diff, vdupq_n_s32(1)), vdupq_n_s32(0));
	const int32x4_t aCount = vbslq_s32(aShift, vsubq_s32(neg, vdupq_n_s32(1)), vdupq_n_s32(0));
	b = vbslq_u32(bShift, vandq_u32(b, vshlq_u32(vdupq_n_u32(~0u), bCount)), b);
	a = vbslq_u32(aShift, vandq_u32(a, vshlq_u32(vdupq_n_u32(~0u), aCount)), a);
	b = vbslq_u32(vcgeq_s32(diff, vdupq_n_s32(25)), vandq_u32(b, sign), b);
	a = vbslq_u32(vcleq_s32(diff, vdupq_n_s32(-25)), vandq_u32(a, sign), a);
	if constexpr (Sub)
		b = veorq_u32(b, sign);
	if (m)
	{
		a = vandq_u32(a, *m);
		b = vandq_u32(b, *m);
	}
	const uint32x4_t ea = Exponent(a), eb = Exponent(b);
	const uint32x4_t aZero = vceqzq_u32(ea), bZero = vceqzq_u32(eb);
	const uint32x4_t aSafe = vorrq_u32(aZero, vcleq_u32(vsubq_u32(ea, vdupq_n_u32(25)), vdupq_n_u32(225)));
	const uint32x4_t bSafe = vorrq_u32(bZero, vcleq_u32(vsubq_u32(eb, vdupq_n_u32(25)), vdupq_n_u32(225)));
	if (__builtin_expect(vminvq_u32(vandq_u32(aSafe, bSafe)) != ~0u, 0))
		return false;
	a = vbslq_u32(aZero, vandq_u32(a, sign), a);
	b = vbslq_u32(bZero, vandq_u32(b, sign), b);
	v = vaddq_f32(Flt(a), Flt(b));
	return true;
}

template <bool Sub, bool Scalar, Dest D, bool Full, bool Flag>
NX_HOT Exact(NX_PARAMS)
{
	NX_REC;
	const uint32x4_t a = LoadQ(vu, q.a);
	const uint32x4_t b = Scalar ? vdupq_n_u32(At<u32>(vu, q.b)) : LoadQ(vu, q.b);
	const uint32x4_t m = Full ? vdupq_n_u32(~0u) : MaskBytes(q.e);
	float32x4_t v;
	if (__builtin_expect(!ExactSum<Sub>(a, b, Full ? nullptr : &m, v), 0))
	{
		[[clang::musttail]] return PacketOp(NX_ARGS);
	}
	Commit<D, Full, Flag>(vu, cx, v, acc, q.c, q.d, q.e);
	NX_NEXT(sizeof(Rec));
}
