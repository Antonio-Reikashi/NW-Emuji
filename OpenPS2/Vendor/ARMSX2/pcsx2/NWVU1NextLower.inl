// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

enum class Step : u8 { None, After, Before, AfterVi0, BeforeVi0 };

template <Step S>
[[gnu::always_inline]] inline u32 Address(VURegs* vu, const Rec& q)
{
	if constexpr (S == Step::Before)
	{
		const u16 stepped = static_cast<u16>(At<u16>(vu, q.a) - 1);
		return (stepped & 0x3ffu) << 4;
	}
	else if constexpr (S == Step::BeforeVi0)
		return 0x3ff0u;
	else
		return MemAt(vu, q.a, q.b);
}
template <Step S>
[[gnu::always_inline]] inline void Advance(VURegs* vu, const Rec& q)
{
	if constexpr (S == Step::After)
		At<u16>(vu, q.a) = static_cast<u16>(At<u16>(vu, q.a) + 1);
	else if constexpr (S == Step::Before)
		At<u16>(vu, q.a) = static_cast<u16>(At<u16>(vu, q.a) - 1);
}

template <Step S, u32 Store>
NX_HOT Load(NX_PARAMS)
{
	NX_REC;
	if constexpr (Store != 0)
	{
		const uint32x4_t v = LoadQ(mem, Address<S>(vu, q));
		StoreQ(vu, q.c, Store == 2 ? v : vbslq_u32(MaskBytes(q.e), v, LoadQ(vu, q.c)));
	}
	Advance<S>(vu, q);
	NX_NEXT(sizeof(Rec));
}

template <Step S, bool Full, bool Checked = true>
NX_HOT StoreOp(NX_PARAMS)
{
	NX_REC;
	const u32 addr = Address<S>(vu, q);
	if constexpr (Checked)
	{
		if (TouchesKick(cx, addr))
		{ [[clang::musttail]] return Touch<StoreOp<S, Full, false>>(NX_ARGS); }
	}
	const uint32x4_t v = LoadQ(vu, q.c);
	StoreQ(mem, addr, Full ? v : vbslq_u32(MaskBytes(q.e), v, LoadQ(mem, addr)));
	Advance<S>(vu, q);
	NX_NEXT(sizeof(Rec));
}

NX_HOT LoadVi(NX_PARAMS)
{
	NX_REC;
	At<u16>(vu, q.c) = At<u16>(mem, MemAt(vu, q.a, q.b) + q.d);
	NX_NEXT(sizeof(Rec));
}
template <bool Checked = true>
NX_HOT StoreVi(NX_PARAMS)
{
	NX_REC;
	const u32 addr = MemAt(vu, q.a, q.b);
	if constexpr (Checked)
	{
		if (TouchesKick(cx, addr))
		{ [[clang::musttail]] return Touch<StoreVi<false>>(NX_ARGS); }
	}
	StoreQ(mem, addr, vbslq_u32(MaskBytes(q.e), vdupq_n_u32(At<u16>(vu, q.c)), LoadQ(mem, addr)));
	NX_NEXT(sizeof(Rec));
}

enum class Vi : u8 { AddImm, Add, Sub, And, Or };
template <Vi O, bool Keep = false>
NX_HOT ViOp(NX_PARAMS)
{
	NX_REC;
	const u32 x = At<u16>(vu, q.a);
	if constexpr (Keep)
		At<u16>(cx, q.e) = static_cast<u16>(x);
	u32 v;
	if constexpr (O == Vi::AddImm) v = x + q.b;
	if constexpr (O == Vi::Add) v = x + At<u16>(vu, q.b);
	if constexpr (O == Vi::Sub) v = x - At<u16>(vu, q.b);
	if constexpr (O == Vi::And) v = x & At<u16>(vu, q.b);
	if constexpr (O == Vi::Or) v = x | At<u16>(vu, q.b);
	At<u16>(vu, q.c) = static_cast<u16>(v);
	NX_NEXT(sizeof(Rec));
}
NX_HOT SaveVi(NX_PARAMS)
{
	NX_REC;
	At<u16>(cx, q.d) = At<u16>(vu, q.a);
	NX_NEXT(sizeof(Rec));
}
NX_HOT LogVi(NX_PARAMS)
{
	NX_REC;
	const u64 rest = std::bit_cast<u64>(q.ptr) - (static_cast<u64>(left) << 32);
	const u32 at = cx->writeAt;
	At<u64>(cx->wrote, at) = At<u16>(vu, q.a) | rest;
	cx->writeAt = (at + 8) % sizeof(cx->wrote);
	NX_NEXT(sizeof(Rec));
}
NX_HOT SetVi(NX_PARAMS)
{
	NX_REC;
	At<u16>(vu, q.c) = static_cast<u16>(*static_cast<const u32*>(q.ptr));
	NX_NEXT(sizeof(Rec));
}

enum class Move : u8 { Copy, Rotate, FromVi, Splat };
template <Move O, bool Full>
NX_HOT MoveOp(NX_PARAMS)
{
	NX_REC;
	uint32x4_t v;
	if constexpr (O == Move::Copy) v = LoadQ(vu, q.a);
	if constexpr (O == Move::Rotate) { v = LoadQ(vu, q.a); v = vextq_u32(v, v, 1); }
	if constexpr (O == Move::FromVi) v = vdupq_n_u32(static_cast<u32>(static_cast<s32>(At<s16>(vu, q.a))));
	if constexpr (O == Move::Splat) v = vdupq_n_u32(At<u32>(vu, q.a));
	StoreQ(vu, q.c, Full ? v : vbslq_u32(MaskBytes(q.e), v, LoadQ(vu, q.c)));
	NX_NEXT(sizeof(Rec));
}
NX_HOT ToVi(NX_PARAMS)
{
	NX_REC;
	At<u16>(vu, q.c) = At<u16>(vu, q.a);
	NX_NEXT(sizeof(Rec));
}
NX_HOT SetI(NX_PARAMS)
{
	NX_REC;
	vu->VI[REG_I].UL = q.lo;
	NX_NEXT(sizeof(Rec));
}

enum class Random : u8 { Init, Next, Xor };
template <Random O>
NX_HOT RandomOp(NX_PARAMS)
{
	NX_REC;
	u32 v = vu->VI[REG_R].UL;
	if constexpr (O == Random::Init)
		v = 0x3F800000u | (At<u32>(vu, q.a) & 0x007FFFFFu);
	else if constexpr (O == Random::Xor)
		v = 0x3F800000u | ((v ^ At<u32>(vu, q.a)) & 0x007FFFFFu);
	else
	{
		const u32 x = (v >> 4) & 1u, y = (v >> 22) & 1u;
		v = (((v << 1) ^ x ^ y) & 0x7fffffu) | 0x3f800000u;
	}
	vu->VI[REG_R].UL = v;
	NX_NEXT(sizeof(Rec));
}

enum class Test : u8 { And, Equal, Or };
template <Test O>
NX_HOT MacTest(NX_PARAMS)
{
	NX_REC;
	const u32 mac = MacOf(At<Vec>(cx, q.d)), is = At<u16>(vu, q.a);
	At<u16>(vu, q.c) = static_cast<u16>(O == Test::And ? (is & mac) : O == Test::Or ? (is | mac) : u32(is == mac));
	NX_NEXT(sizeof(Rec));
}
template <Test O>
NX_HOT StatusTest(NX_PARAMS)
{
	NX_REC;
	const u32 status = StatusOf(cx, At<Vec>(cx, q.d), static_cast<u64>(cx->limit - left) + q.lo);
	At<u16>(vu, q.c) = static_cast<u16>(O == Test::And ? (status & q.b) : O == Test::Or ? (status | q.b) : u32(status == q.b));
	NX_NEXT(sizeof(Rec));
}
template <Test O>
NX_HOT ClipTest(NX_PARAMS)
{
	NX_REC;
	const u32 clip = At<u32>(cx, q.d);
	vu->VI[1].US[0] = static_cast<u16>(O == Test::And ? (clip & q.lo) != 0 : O == Test::Or ? (clip | q.lo) == 0xFFFFFFu : clip == q.lo);
	NX_NEXT(sizeof(Rec));
}
NX_HOT ClipGet(NX_PARAMS)
{
	NX_REC;
	At<u16>(vu, q.c) = static_cast<u16>(At<u32>(cx, q.d) & 0xFFFu);
	NX_NEXT(sizeof(Rec));
}
NX_HOT ClipSet(NX_PARAMS)
{
	NX_REC;
	cx->clipLive = q.lo;
	At<u32>(cx, q.d) = q.lo;
	NX_NEXT(sizeof(Rec));
}

template <class T>
NX_HOT MoveSlot(NX_PARAMS)
{
	NX_REC;
	At<T>(cx, q.b) = At<T>(cx, q.a);
	NX_NEXT(sizeof(Rec));
}
NX_HOT SetAside(NX_PARAMS)
{
	NX_REC;
	StoreQ(cx, offsetof(Ctx, save), LoadQ(vu, q.a));
	NX_NEXT(sizeof(Rec));
}
NX_HOT Exchange(NX_PARAMS)
{
	NX_REC;
	const uint32x4_t v = LoadQ(vu, q.a);
	StoreQ(vu, q.a, LoadQ(cx, offsetof(Ctx, save)));
	StoreQ(cx, offsetof(Ctx, save), v);
	NX_NEXT(sizeof(Rec));
}

enum class Div : u8 { Div, Sqrt, Rsqrt };

[[gnu::noinline]] static u64 DivideAny(Div op, u32 a, u32 b)
{
	u32 di = 0, v;
	if (op == Div::Div)
	{
		if ((b & 0x7F800000u) == 0)
		{
			di = (a & 0x7F800000u) == 0 ? 0x10u : 0x20u;
			v = ((a ^ b) & 0x80000000u) | 0x7FFFFFFFu;
		}
		else
			v = EeFpuModel::Divide(a, b);
	}
	else if (op == Div::Sqrt)
	{
		if (b & 0x80000000u)
			di = 0x10u;
		v = EeFpuModel::SqrtBits(b);
	}
	else
	{
		if (b & 0x80000000u)
			di = 0x10u;
		if ((b & 0x7F800000u) == 0)
		{
			di |= (a & 0x7F800000u) == 0 ? 0x10u : 0x20u;
			v = (a & 0x80000000u) | 0x7FFFFFFFu;
		}
		else
			v = EeFpuModel::RecipSqrt(a, b);
	}
	return v | (static_cast<u64>(di) << 32);
}

[[gnu::always_inline]] inline bool DivideFast(u32 a, u32 b, u32& out)
{
	const u32 key = b & 0x7FFFFFu;
	const float ma = std::bit_cast<float>((a & 0x7FFFFFu) | 0x3F800000u), mb = std::bit_cast<float>(key | 0x3F800000u);
	const float q = ma / mb;
	const float rest = __builtin_fmaf(-q, mb, ma);
	const bool less = ma < mb;
	const float limit = !less ? (mb - 0.5f) * 0x1p-23f : mb > 1.5f ? 0x1p-25f : (mb - 1.0f) * 0x1p-24f;
	const bool settled = rest < limit;
	const u32 code = (EeFpuModel::DivMemo[key >> 2].load(std::memory_order_relaxed) >> ((key & 3u) * 2u)) & 3u;
	const bool known = (a & 0x7FFFFFu) == 0 && less && code - 1u < 2u;
	if (__builtin_expect(!(settled | known), 0))
		return false;
	const u32 bits = std::bit_cast<u32>(q) + (settled ? 0 : code >> 1);
	const u32 sign = (a ^ b) & 0x80000000u;
	const s32 e = static_cast<s32>(bits >> 23) + static_cast<s32>((a >> 23) & 0xFFu) - static_cast<s32>((b >> 23) & 0xFFu);
	out = sign | (static_cast<u32>(e) << 23) | (bits & 0x7FFFFFu);
	if (__builtin_expect(static_cast<u32>(e - 1) >= 255u, 0))
		out = e > 255 ? sign | 0x7FFFFFFFu : sign;
	return true;
}

NX_COLD ToSafe(NX_PARAMS);

enum class Publish : u8 { Later, Early, EarlyKeep };
template <Div O, Publish P, bool Slow = false>
NX_HOT DivOp(NX_PARAMS)
{
	NX_REC;
	const u32 a = At<u32>(vu, q.a), b = At<u32>(vu, q.b);
	u32 v, di = 0;
	if constexpr (O == Div::Div && !Slow)
	{
		const auto unusual = [](u32 x) { return ((x >> 23) & 0xFFu) - 1u >= 254u; };
		if (__builtin_expect(unusual(a) || unusual(b) || !DivideFast(a, b, v), 0))
		{
			[[clang::musttail]] return DivOp<O, P, true>(NX_ARGS);
		}
	}
	else
	{
		const u64 x = DivideAny(O, a, b);
		v = static_cast<u32>(x);
		di = static_cast<u32>(x >> 32);
	}
	vu->q.UL = v;
	const u32 live = (cx->diLive & 0xC00u) | di | (di << 6);
	cx->diLive = live;
	if constexpr (P == Publish::EarlyKeep)
	{
		cx->oldQ = vu->VI[REG_Q].UL;
		cx->oldDi = cx->diPub;
	}
	if constexpr (P != Publish::Later)
	{
		vu->VI[REG_Q].UL = v;
		cx->diPub = (cx->diPub & 0xC00u) | live;
	}
	else
	{
		vu->fdiv.reg.UL = v;
		cx->diPend = live;
	}
	if (q.d | q.e)
	{
		const bool clean = IsClean(v);
		clean0 = (clean0 & ~u64(q.e)) | (clean ? u64(q.e) : 0);
		if (q.d && !clean)
		{
			[[clang::musttail]] return ToSafe(NX_ARGS);
		}
	}
	NX_NEXT(sizeof(Rec));
}
NX_HOT RetireQ(NX_PARAMS)
{
	vu->VI[REG_Q].UL = vu->fdiv.reg.UL;
	cx->diPub = (cx->diPub & 0xC00u) | cx->diPend;
	static_assert(CleanPendingQ == CleanQ << 1);
	clean0 = (clean0 & ~CleanQ) | ((clean0 >> 1) & CleanQ);
	NX_NEXT(sizeof(Rec));
}
NX_HOT WithdrawQ(NX_PARAMS)
{
	vu->fdiv.reg.UL = vu->VI[REG_Q].UL;
	cx->diPend = cx->diLive;
	vu->VI[REG_Q].UL = cx->oldQ;
	cx->diPub = cx->oldDi;
	clean0 = (clean0 & ~(CleanQ | CleanPendingQ)) | ((clean0 & CleanQ) << 1);
	NX_NEXT(sizeof(Rec));
}
struct Leaf
{
	void (*run)();
	u32 code;
};
template <bool Direct>
NX_HOT EfuOp(NX_PARAMS)
{
	NX_REC;
	const Leaf& leaf = *static_cast<const Leaf*>(q.ptr);
	vu->code = leaf.code;
	leaf.run();
	(Direct ? vu->VI[REG_P].UL : vu->efu.reg.UL) = vu->p.UL;
	NX_NEXT(sizeof(Rec));
}
NX_HOT RetireP(NX_PARAMS)
{
	vu->VI[REG_P].UL = vu->efu.reg.UL;
	NX_NEXT(sizeof(Rec));
}

NX_HOT Prove(NX_PARAMS)
{
	NX_REC;
	const uint32x4_t bad = vbicq_u32(MaskBytes(q.e), CleanLanes(LoadQ(vu, q.a)));
	if (__builtin_expect(vmaxvq_u32(bad) != 0, 0))
	{
		[[clang::musttail]] return ToSafe(NX_ARGS);
	}
	NX_NEXT(sizeof(Rec));
}
NX_HOT ProveAcc(NX_PARAMS)
{
	NX_REC;
	const uint32x4_t bad = vbicq_u32(MaskBytes(q.e), CleanLanes(Bits(acc)));
	if (__builtin_expect(vmaxvq_u32(bad) != 0, 0))
	{
		[[clang::musttail]] return ToSafe(NX_ARGS);
	}
	NX_NEXT(sizeof(Rec));
}
NX_HOT ProveWord(NX_PARAMS)
{
	NX_REC;
	if (__builtin_expect(!IsClean(At<u32>(vu, q.a)), 0))
	{
		[[clang::musttail]] return ToSafe(NX_ARGS);
	}
	NX_NEXT(sizeof(Rec));
}
NX_HOT NoteClean(NX_PARAMS)
{
	NX_REC;
	alignas(16) static constexpr u32 weights[4] = {1, 2, 4, 8};
	const uint32x4_t lanes = vandq_u32(MaskBytes(q.e), vld1q_u32(weights));
	const u64 all = static_cast<u64>(q.f) << q.d;
	const u64 good = static_cast<u64>(vaddvq_u32(vandq_u32(CleanLanes(LoadQ(vu, q.a)), lanes))) << q.d;
	if (q.h)
		clean1 = (clean1 & ~all) | good;
	else
		clean0 = (clean0 & ~all) | good;
	NX_NEXT(sizeof(Rec));
}
NX_HOT Skip(NX_PARAMS) { NX_NEXT(sizeof(Rec)); }
