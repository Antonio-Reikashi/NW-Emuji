// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later


static constexpr size_t Joins = size_t(With::Count);

template <size_t I>
constexpr Fn UpperAt()
{
	constexpr With w = static_cast<With>(I % Joins);
	constexpr size_t i = I / Joins;
	constexpr bool flag = i % 2, full = i / 2 % 2, scalar = i / 12 % 2;
	constexpr Dest d = static_cast<Dest>(i / 4 % 3);
	constexpr Arith o = static_cast<Arith>(i / 24);
	if constexpr (d == Dest::None && (!flag || w != With::None))
		return nullptr;
	else
		return Upper<o, scalar, d, full, flag, w>;
}
template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeUppers(std::index_sequence<I...>) { return {UpperAt<I>()...}; }
static constexpr auto s_uppers = MakeUppers(std::make_index_sequence<120 * Joins>{});
static Fn SelectUpper(Arith o, bool scalar, Dest d, bool full, bool flag, With w)
{
	return s_uppers[((((size_t(o) * 2 + scalar) * 3 + size_t(d)) * 2 + full) * 2 + flag) * Joins + size_t(w)];
}
template <size_t I>
constexpr Fn ScreenedAt()
{
	return Screened<static_cast<Arith>(I / 24), bool(I / 12 % 2), static_cast<Dest>(I / 4 % 3), bool(I / 2 % 2), bool(I % 2)>;
}
template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeScreened(std::index_sequence<I...>) { return {ScreenedAt<I>()...}; }
static constexpr auto s_screened = MakeScreened(std::make_index_sequence<120>{});
template <size_t I>
constexpr Fn ExactAt()
{
	return Exact<bool(I / 24), bool(I / 12 % 2), static_cast<Dest>(I / 4 % 3), bool(I / 2 % 2), bool(I % 2)>;
}
template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeExact(std::index_sequence<I...>) { return {ExactAt<I>()...}; }
static constexpr auto s_exact = MakeExact(std::make_index_sequence<48>{});
template <size_t I>
constexpr Fn MiscAt()
{
	constexpr size_t i = I / Joins;
	constexpr Misc o = static_cast<Misc>(i / 4);
	constexpr bool scalar = i / 2 % 2;
	if constexpr (scalar && o != Misc::Max && o != Misc::Mini)
		return nullptr;
	else
		return MiscOp<o, scalar, bool(i % 2), static_cast<With>(I % Joins)>;
}
template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeMiscs(std::index_sequence<I...>) { return {MiscAt<I>()...}; }
static constexpr auto s_miscs = MakeMiscs(std::make_index_sequence<44 * Joins>{});
static Fn SelectMisc(Misc o, bool scalar, bool full, With w) { return s_miscs[((size_t(o) * 2 + scalar) * 2 + full) * Joins + size_t(w)]; }

template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeSides(std::index_sequence<I...>)
{
	return {SideBranch<static_cast<Cond>(I / 8), static_cast<Old>(I / 2 % 4), bool(I % 2)>...};
}
static constexpr auto s_sides = MakeSides(std::make_index_sequence<48>{});
template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeJumps(std::index_sequence<I...>)
{
	return {Jump<static_cast<Cond>(I / 4), static_cast<Old>(I % 4)>...};
}
static constexpr auto s_jumps = MakeJumps(std::make_index_sequence<32>{});
template <size_t... I>
constexpr std::array<Fn, sizeof...(I)> MakeEnds(std::index_sequence<I...>)
{
	return {EndOther<bool(I / 8), bool(I / 4 % 2), bool(I / 2 % 2), bool(I % 2)>...};
}
static constexpr auto s_ends = MakeEnds(std::make_index_sequence<16>{});
static constexpr Fn s_divides[3][3] = {
	{DivOp<Div::Div, Publish::Later>, DivOp<Div::Div, Publish::Early>, DivOp<Div::Div, Publish::EarlyKeep>},
	{DivOp<Div::Sqrt, Publish::Later>, DivOp<Div::Sqrt, Publish::Early>, DivOp<Div::Sqrt, Publish::EarlyKeep>},
	{DivOp<Div::Rsqrt, Publish::Later>, DivOp<Div::Rsqrt, Publish::Early>, DivOp<Div::Rsqrt, Publish::EarlyKeep>}};

#ifndef NX_ARENA_KB
#define NX_ARENA_KB (24u << 10)
#endif
#ifndef NX_MAX_OPS
#define NX_MAX_OPS 1400
#endif
static constexpr size_t ArenaSize = size_t(NX_ARENA_KB) << 10, ArenaReserve = 512u << 10;
alignas(64) static u8 s_arena[ArenaSize];
static size_t s_arenaUsed;
static bool s_spareUsedUp;
static constexpr u32 Buckets = 1u << 13;
static Block* s_bucket[Buckets];
static Wish s_wish[4096];
static Doubt s_doubt[2048];
static Doubt& DoubtOf(u32 pc)
{
	u32 w[2];
	std::memcpy(w, VU1.Micro + pc, 8);
	return s_doubt[((pc >> 3) * 0x9E5u ^ w[0] * 0x9E3779B1u >> 15 ^ w[1] * 0x85EBCA77u >> 17) & 2047u];
}
static Wish& WishOf(u32 branchAt, u32 pc) { return s_wish[((branchAt >> 3) * 0x9E5u ^ (pc >> 3) * 0x3Bu) & 4095u]; }
enum class Follow : u8 { Guess, Taken, Fall };
static Follow s_follow[0x800];
static u8 s_flips[0x800];

static constexpr size_t SpareSize = 256u << 10;
alignas(64) static u8 s_spare[SpareSize];
static size_t s_spareUsed;
static bool s_useSpare;
static Stream s_spareStream;

static void* Take(size_t size, size_t align = 8)
{
	if (s_useSpare)
	{
		s_spareUsed = (s_spareUsed + align - 1) & ~(align - 1);
		void* const p = s_spare + s_spareUsed;
		s_spareUsed += size;
		return p;
	}
	s_arenaUsed = (s_arenaUsed + align - 1) & ~(align - 1);
	void* const p = s_arena + s_arenaUsed;
	s_arenaUsed += size;
	return p;
}

static void DropBlocks()
{
	std::memset(s_bucket, 0, sizeof(s_bucket));
	s_arenaUsed = s_spareUsed = 0;
	s_spareUsedUp = false;
	++s_store;
	++g_stat[StFlush];
}

static void ForgetHabits()
{
	std::memset(s_wish, 0, sizeof(s_wish));
	std::memset(s_doubt, 0, sizeof(s_doubt));
	std::memset(s_follow, 0, sizeof(s_follow));
	std::memset(s_flips, 0, sizeof(s_flips));
}

static u32 BucketOf(u32 pc, const Key& k)
{
	u64 h = (k.fmac ^ (k.rest * 0x9E3779B97F4A7C15ull) ^ pc) * 0xD6E8FEB86659FD93ull;
	return static_cast<u32>(h >> 40) & (Buckets - 1);
}

static bool WordsMatch(const Block& b, const u8* micro)
{
	const u32* w = b.words;
	for (u32 i = 0; i < b.runCount; w += b.runs[i++].pairs * 2)
		if (std::memcmp(w, micro + b.runs[i].pc, b.runs[i].pairs * 8))
			return false;
	return true;
}

struct Op
{
	enum Kind : u8 { Plain, FmacFast, FmacScreened, PacketOnly, ProofOnly, MiscKind, Divide, SideOp, JumpOp, EndOp } kind = Plain;
	Rec rec{};
	Arith arith{};
	Misc misc{};
	bool scalar = false, full = false, flag = false, exact = false;
	Dest dest{};
	With with = With::None;
	const PairPlan* pair = nullptr;
	u32 cycle = 0;
	u32 index = 0;
};

enum class Lane : u8 { Entry, Clean, Unknown };

struct ExitPlan
{
	u32 last = 0;
	u32 branch = 0;
	u32 pc = 0;
	bool leaveWhen = false;
	Key key{};
	s32 mac[4], clip[4], hist[4];
	s32 history = -1;
	u32 regs = 0, first = 0;
	ExitPlan() { std::fill_n(mac, 4, -1); std::fill_n(clip, 4, -1); std::fill_n(hist, 4, -1); }
};

struct Builder
{
	static constexpr u32 MaxExits = 24, MaxOps = NX_MAX_OPS, ExitOps = 128;

	struct Known
	{
		Lane lane[33][4];
		Lane laneQ = Lane::Entry;
		bool iKnown = false, iProven = false;
		u32 iValue = 0;
		bool entryQ = false, pendingDivide = false, early = false, divUsed = false, entryP = false, pendingEfu = false;
		u32 writes = 1;
	};

	u32 pc = 0, count = 0;
	Key key;
	PairPlan pair[MaxPairs + 2];
	u32 at[MaxPairs + 2];
	Pipes pipes;
	Instances mac, clip, hist;
	ExitPlan exit[MaxExits + 1];
	u32 sides = 0;
	Op op[MaxOps + ExitOps];
	u32 ops = 0, room = MaxOps;
	Known k;
	u64 need[2] = {};
	u32 jumpPair = ~0u;
	s32 jumpHistory = -1;
	u64 logs = 0;
	u32 maxPairs = MaxPairs;
	bool crowded = false;
	bool stop = false, kick = false, kickInE = false;
	Block* self = nullptr;
	Doubt doubt{};
	u32 macOf[MaxPairs + 2]{}, macSeen[MaxPairs + 2]{}, clipOf[MaxPairs + 2]{}, clipSeen[MaxPairs + 2]{};
	u32 depends[MaxPairs + 2 + (MaxExits + 1) * 100];
	u32 dependCount = 0;
	Block* again = nullptr;
	u32 follow = 0;

	explicit Builder(u32 start, const Key& entry) : pc(start), key(entry), pipes(entry) {}
	ExitPlan& Last() { return exit[sides]; }

	Op& Emit(Fn fn)
	{
		if (ops == room)
		{
			crowded = true;
			--ops;
		}
		Op& o = op[ops++];
		o = {};
		o.rec.fn = fn;
		return o;
	}

	void Depend(u32 address)
	{
		if (dependCount < std::size(depends))
			depends[dependCount++] = address;
	}
	bool Read(u32 n, u32 address)
	{
		u32 w[2];
		std::memcpy(w, VU1.Micro + address, 8);
		Depend(address);
		at[n] = address;
		if ((w[1] >> 28 & 1 && key.rest & StopsOnD) || (w[1] >> 27 & 1 && key.rest & StopsOnT))
			return false;
		return DecodePair(w[0], w[1], pair[n]);
	}
	static bool EndsProgram(const PairPlan& p) { return p.upper >> 30 & 1; }
	u32 TargetOf(u32 n) const { return (at[n] + 8 + (u32(s32(pair[n].lower << 21) >> 21) * 8)) & 0x3fffu; }

	void HistoryRegs(u32 address, u32 i, u32 before, ExitPlan& x, u32 depth = 4)
	{
		for (; i < depth; ++i, address = (address + 8) & 0x3fffu)
		{
			u32 w[2];
			std::memcpy(w, VU1.Micro + address, 8);
			Depend(address);
			Lo lo = Lo::Nop;
			if (!(w[1] >> 31) && !DecodeLower(w[0], lo))
				return;
			if (IsConditional(lo))
			{
				const u32 tests = 1u << (w[0] >> 11 & 15) | (lo == Lo::IBEQ || lo == Lo::IBNE ? 1u << (w[0] >> 16 & 15) : 0);
				if (i == 0)
					x.first |= tests;
				else
					x.regs |= tests & (1u << before);
			}
			if (IsBranch(lo) && i + 2 < depth)
			{
				const u32 slot = (address + 8) & 0x3fffu;
				u32 d[2];
				std::memcpy(d, VU1.Micro + slot, 8);
				Depend(slot);
				Lo next = Lo::Nop;
				if (!(d[1] >> 31) && (!DecodeLower(d[0], next) || IsBranch(next)))
					return;
				if (lo == Lo::JR || lo == Lo::JALR)
				{
					x.regs = x.first = 0xffffu;
					return;
				}
				const u32 wrote = WrittenVi(next, d[0]);
				HistoryRegs((address + 8 + (u32(s32(w[0] << 21) >> 21) * 8)) & 0x3fffu, i + 2, wrote, x, depth);
				if (IsConditional(lo))
					HistoryRegs((address + 16) & 0x3fffu, i + 2, wrote, x, depth);
				return;
			}
			if (IsBranch(lo))
				return;
			before = WrittenVi(lo, w[0]);
		}
	}

	bool Shape()
	{
		if (key.rest >> 44 & 1)
		{
			if (!Read(0, pc) || IsBranch(pair[0].lo) || EndsProgram(pair[0]))
				return false;
			count = 1;
			stop = true;
			kick = pair[0].lo == Lo::XGKICK;
			Last().pc = (pc + 8) & 0x3fffu;
			return true;
		}
		u32 next = pc;
		while (count + 2 <= maxPairs)
		{
			const u32 n = count;
			if (n && next == pc && (n >= 8 && n * 2 > maxPairs))
				break;
			if (!Read(n, next))
				break;
			const PairPlan& p = pair[n];
			const bool e = EndsProgram(p), b = IsBranch(p.lo);
			if (e && b && p.lo != Lo::B && p.lo != Lo::BAL)
				break;
			if (p.lo == Lo::XGKICK)
			{
				kick = true;
				kickInE = e;
				next = (next + 8) & 0x3fffu;
				++count;
				break;
			}
			if (!e && !b)
			{
				next = (next + 8) & 0x3fffu;
				++count;
				continue;
			}
			const u32 slot = (next + 8) & 0x3fffu, after = (next + 16) & 0x3fffu;
			if (!Read(n + 1, slot) || IsBranch(pair[n + 1].lo) || EndsProgram(pair[n + 1]))
				break;
			const bool slotKicks = pair[n + 1].lo == Lo::XGKICK;
			if (e)
			{
				kick = slotKicks;
				stop = true;
				count += 2;
				next = b ? TargetOf(n) : after;
				break;
			}
			const u32 target = TargetOf(n);
			if (p.lo == Lo::JR || p.lo == Lo::JALR || slotKicks)
			{
				jumpPair = n;
				kick = slotKicks;
				count += 2;
				next = after;
				break;
			}
			if (!IsConditional(p.lo))
			{
				count += 2;
				next = target;
				continue;
			}
			if (sides == MaxExits)
				break;
			const Follow f = s_follow[next >> 3];
			const bool taken = again ? again->follow >> sides & 1 : f == Follow::Guess ? target <= next : f == Follow::Taken;
			follow |= u32(taken) << sides;
			ExitPlan& x = exit[sides++];
			x.branch = n;
			x.last = n + 1;
			x.leaveWhen = !taken;
			x.pc = taken ? after : target;
			count += 2;
			next = taken ? target : after;
		}
		if (!count)
			return false;
		for (u32 i = 0; i < sides; ++i)
			HistoryRegs(exit[i].pc, 0, 0, exit[i]);
		Last().pc = next;
		if (jumpPair != ~0u)
			Last().regs = 0xffffu;
		else if (!stop)
			HistoryRegs(next, 0, 0, Last());
		return true;
	}

	u32 MaskOffset(u32 m) const { return m * 16; }
	static u32 LaneBit(u32 l) { return 8u >> l; }

	void EmitProof(Fn fn, u32 at, u32 mask, u32 n)
	{
		Op& o = Emit(fn);
		o.kind = Op::ProofOnly;
		o.rec.a = u16(at);
		o.rec.e = MaskOffset(mask);
		o.rec.g = u16(n);
	}
	bool Prove4(u32 reg, u32 mask, u32 n)
	{
		u32 test = 0;
		u64 ask[2] = {};
		for (u32 l = 0; l < 4; ++l)
		{
			if (!(mask & LaneBit(l)))
				continue;
			if (k.lane[reg][l] == Lane::Unknown)
				test |= LaneBit(l);
			else if (k.lane[reg][l] == Lane::Entry && reg == 32)
				ask[0] |= (mask & 1) ? CleanAcc : CleanAcc3;
			else if (k.lane[reg][l] == Lane::Entry)
				ask[reg >> 4] |= u64(1) << ((reg & 15) * 4 + l);
		}
		if ((ask[0] & doubt.lanes[0]) | (ask[1] & doubt.lanes[1]))
			return false;
		need[0] |= ask[0];
		need[1] |= ask[1];
		if (test)
			EmitProof(reg == 32 ? ProveAcc : Prove, reg == 32 ? 0 : VfOff(reg), test, n);
		SetLanes(reg, mask, Lane::Clean);
		return true;
	}
	bool ProveScalar(const UpperOp& u, u32 n)
	{
		if (u.source >= 1 && u.source <= 4)
			return Prove4(u.ft, LaneBit(u.source - 1), n);
		if (u.source == SourceQ)
		{
			if (k.laneQ == Lane::Entry)
			{
				if (doubt.lanes[0] & CleanQ)
					return false;
				need[0] |= CleanQ;
			}
			else if (k.laneQ == Lane::Unknown)
				EmitProof(ProveWord, ViOff(REG_Q), 15, n);
			k.laneQ = Lane::Clean;
			return true;
		}
		if (k.iKnown)
			return IsClean(k.iValue);
		if (!k.iProven)
			EmitProof(ProveWord, ViOff(REG_I), 15, n);
		k.iProven = true;
		return true;
	}
	void SetLanes(u32 reg, u32 mask, Lane s)
	{
		if (!reg)
			return;
		for (u32 l = 0; l < 4; ++l)
			if (mask & LaneBit(l))
				k.lane[reg][l] = s;
	}
	bool CleanNow(u32 reg, u32 l) const { return k.lane[reg][l] == Lane::Clean; }

	static u32 ScalarOffset(const UpperOp& u)
	{
		return u.source == SourceI ? ViOff(REG_I) : u.source == SourceQ ? ViOff(REG_Q) : VfOff(u.ft) + (u.source - 1) * 4;
	}

	void EmitUpper(u32 n)
	{
		const PairPlan& p = pair[n];
		const UpperOp& u = p.up;
		const u32 dst = u.toAcc ? 32 : u.fd;
		if (u.kind == UpperKind::Fmac || u.kind == UpperKind::Cross)
		{
			const Dest dest = u.toAcc ? Dest::Acc : u.fd ? Dest::VF : Dest::None;
			s32 slot = mac.item[macOf[n]].slot;
			if (slot < 0 && dest == Dest::None)
				slot = 3 + Temps;
			const bool flag = slot >= 0, sums = u.arith == Arith::Madd || u.arith == Arith::Msub;
			const bool cross = u.kind == UpperKind::Cross;
			const bool exact = s_addSubExact && (u.arith == Arith::Add || u.arith == Arith::Sub) && !cross;
			const bool fast = !exact && u.mask && !(cross && (u.mask & 1)) && !(doubt.pairs >> n & 1) && Prove4(u.fs, p.ur.VFr0xyzw, n) &&
				(cross ? Prove4(u.ft, p.ur.VFr1xyzw, n) : u.source ? ProveScalar(u, n) : Prove4(u.ft, u.mask, n)) && (!sums || Prove4(32, u.mask, n));
			const u32 slotOffset = flag ? u32(offsetof(Ctx, mac) + slot * 16) : 0;
			if (!fast && (cross || !u.mask))
			{
				Op& o = Emit(PacketOp);
				o.kind = Op::PacketOnly;
				o.pair = &p;
				o.cycle = p.issue;
				o.rec.d = flag ? slotOffset : 0xffffu;
				SetLanes(dst, u.mask, Lane::Unknown);
				return;
			}
			const bool full = u.mask == 15;
			SetLanes(dst, u.mask, fast ? Lane::Clean : Lane::Unknown);
			Op& o = Emit(nullptr);
			o.kind = fast ? Op::FmacFast : Op::FmacScreened;
			o.exact = exact;
			o.pair = &p;
			o.cycle = p.issue;
			o.arith = u.arith;
			o.scalar = u.source != 0;
			o.full = full;
			o.flag = flag;
			o.dest = dest;
			o.rec.a = VfOff(u.fs);
			o.rec.b = u.source ? ScalarOffset(u) : VfOff(u.ft);
			o.rec.c = VfOff(u.fd);
			o.rec.d = slotOffset;
			o.rec.e = MaskOffset(u.mask);
			if (cross)
			{
				static constexpr Fn fns[2][3][2] = {{{Cross<false, Dest::VF, false>, Cross<false, Dest::VF, true>},
					{Cross<false, Dest::Acc, false>, Cross<false, Dest::Acc, true>}, {Cross<false, Dest::None, false>, Cross<false, Dest::None, true>}},
					{{Cross<true, Dest::VF, false>, Cross<true, Dest::VF, true>}, {Cross<true, Dest::Acc, false>, Cross<true, Dest::Acc, true>},
					{Cross<true, Dest::None, false>, Cross<true, Dest::None, true>}}};
				o.rec.fn = fns[u.arith == Arith::Msub][size_t(dest)][flag];
			}
			return;
		}
		if (u.kind == UpperKind::Clip)
		{
			const s32 slot = clip.item[clipOf[n]].slot;
			Op& o = Emit(ClipOp);
			o.rec.a = VfOff(u.fs);
			o.rec.b = VfOff(u.ft) + 12;
			o.rec.d = u16(offsetof(Ctx, clip) + 4 * (slot >= 0 ? slot : s32(3 + Temps)));
			return;
		}
		if (u.kind != UpperKind::Misc || !u.fd || !u.mask)
			return;
		Op& o = Emit(nullptr);
		o.kind = Op::MiscKind;
		o.misc = u.misc;
		o.scalar = u.source != 0;
		o.full = u.mask == 15;
		o.rec.a = VfOff(u.fs);
		o.rec.b = u.source ? ScalarOffset(u) : VfOff(u.ft);
		o.rec.c = VfOff(u.fd);
		o.rec.e = MaskOffset(u.mask);
		for (u32 l = 0; l < 4; ++l)
		{
			if (!(u.mask & LaneBit(l)))
				continue;
			Lane s = Lane::Unknown;
			if (u.misc >= Misc::Itof0 && u.misc <= Misc::Itof15)
				s = Lane::Clean;
			else if (u.misc == Misc::Abs && CleanNow(u.fs, l))
				s = Lane::Clean;
			else if ((u.misc == Misc::Max || u.misc == Misc::Mini) && CleanNow(u.fs, l))
			{
				const bool other = !u.source ? CleanNow(u.ft, l) : u.source == SourceI ? k.iKnown && IsClean(k.iValue) : CleanNow(u.ft, u.source - 1);
				if (other)
					s = Lane::Clean;
			}
			k.lane[u.fd][l] = s;
		}
	}

	void EmitMove(Fn full, Fn masked, u32 from, u32 ft, u32 mask)
	{
		Op& o = Emit(mask == 15 ? full : masked);
		o.rec.a = from;
		o.rec.c = VfOff(ft);
		o.rec.e = MaskOffset(mask);
	}

	void StudyDivide(u32 n, Publish& how, bool& used) const
	{
		bool early = !(pair[n].up.source == SourceQ && pair[n].lowerFirst), retired = false;
		u32 until = count;
		used = false;
		for (u32 m = n + 1; m < count; ++m)
		{
			const PairPlan& p = pair[m];
			if (!retired && p.retireQ)
			{
				retired = true;
				until = m;
			}
			const bool reads = p.up.kind == UpperKind::Fmac && p.up.source == SourceQ;
			const bool status = !p.dropLower && p.lo >= Lo::FSAND && p.lo <= Lo::FSOR;
			if (!retired && (reads || status))
				early = false;
			if (retired && reads)
				used = true;
			if (retired && p.lo >= Lo::DIV && p.lo <= Lo::RSQRT && !p.dropLower)
				break;
		}
		how = early && retired ? Publish::Early : Publish::Later;
		for (u32 i = 0; i < sides && how == Publish::Early; ++i)
			if (exit[i].last > n && exit[i].last < until)
				how = Publish::EarlyKeep;
	}
	bool StudyEfu(u32 n) const
	{
		for (u32 m = n + 1; m < count; ++m)
		{
			if (pair[m].retireP)
			{
				for (u32 i = 0; i < sides; ++i)
					if (exit[i].last > n && exit[i].last < m)
						return false;
				return true;
			}
			if (pair[m].lo == Lo::MFP && !pair[m].dropLower)
				return false;
		}
		return false;
	}

	void EmitJump(u32 n)
	{
		Op& o = Emit(nullptr);
		o.kind = Op::JumpOp;
		o.index = n;
	}
	static Cond CondOf(Lo k)
	{
		static constexpr Cond conds[] = {Cond::Always, Cond::Always, Cond::Register, Cond::Register, Cond::Eq, Cond::Ne, Cond::Ltz, Cond::Gtz, Cond::Lez, Cond::Gez};
		return conds[size_t(k) - size_t(Lo::B)];
	}
	Old OldOf(u32 n, s32 history, u16& slot) const
	{
		if (history < 0)
			return Old::None;
		const u32 c = pair[n].lower;
		const auto& h = hist.item[history];
		const bool is = (c >> 11 & 15) == h.reg, it = (c >> 16 & 15) == h.reg && (pair[n].lo == Lo::IBEQ || pair[n].lo == Lo::IBNE);
		slot = u16(offsetof(Ctx, hist) + 2 * h.slot);
		return is && it ? Old::Both : is ? Old::Is : Old::It;
	}
	void EmitSide(u32 n)
	{
		u32 i = 0;
		while (exit[i].branch != n)
			++i;
		u16 slot = 0;
		const Old old = OldOf(n, exit[i].history, slot);
		Op& o = Emit(s_sides[(size_t(CondOf(pair[n].lo)) * 4 + size_t(old)) * 2 + exit[i].leaveWhen]);
		o.kind = Op::SideOp;
		o.index = i;
		o.rec.a = ViOff(pair[n].lower >> 11 & 15);
		o.rec.b = ViOff(pair[n].lower >> 16 & 15);
		o.rec.d = slot;
		atSide[i] = k;
	}
	Known atSide[MaxExits];

	void EmitLower(u32 n, bool aside)
	{
		const PairPlan& p = pair[n];
		const u32 c = p.lower;
		const u32 ft = c >> 16 & 31, fs = c >> 11 & 31, it = ft & 15, is = fs & 15, id = c >> 6 & 15, mask = c >> 21 & 15;
		const u32 fsf = c >> 21 & 3, ftf = c >> 23 & 3;
		const u16 imm11 = u16((c & 0x400) ? (c & 0x3ff) | 0xfc00 : (c & 0x3ff));
		const u16 imm15 = u16((c >> 10 & 0x7800) | (c & 0x7ff));
		const auto memory = [&](Fn fn, u32 vi, u32 imm, u32 moved, With with) {
			Op& o = Emit(fn);
			o.rec.a = ViOff(vi);
			o.rec.b = u16(imm);
			o.rec.c = u16(moved);
			o.rec.e = MaskOffset(mask);
			o.rec.lo = p.issue;
			o.with = mask == 15 ? with : with == With::LQ ? With::LQm : with == With::SQ ? With::SQm : With::None;
			return &o;
		};
		const auto vi = [&](Vi op, u32 a, u32 b, u32 dst) {
			if (!dst)
				return;
			static constexpr Fn fns[] = {ViOp<Vi::AddImm>, ViOp<Vi::Add>, ViOp<Vi::Sub>, ViOp<Vi::And>, ViOp<Vi::Or>};
			if (keepOld)
			{
				if (op == Vi::Add && a != dst)
					std::swap(a, b), a = (a - ViOff(0)) / sizeof(REG_VI), b = ViOff(b);
				Op& o = Emit(op == Vi::Add ? ViOp<Vi::Add, true> : ViOp<Vi::AddImm, true>);
				o.rec.a = ViOff(a);
				o.rec.b = u16(b);
				o.rec.c = ViOff(dst);
				o.rec.e = keepOld;
				o.with = op == Vi::Add ? With::AddKeep : With::AddImmKeep;
				keepOld = 0;
				return;
			}
			Op& o = Emit(fns[size_t(op)]);
			o.rec.a = ViOff(a);
			o.rec.b = u16(b);
			o.rec.c = ViOff(dst);
			static constexpr With joins[] = {With::AddImm, With::Add, With::None, With::And, With::Or};
			o.with = joins[size_t(op)];
		};
		switch (p.lo)
		{
			case Lo::LQ:
				if (ft)
					memory(mask == 15 ? Load<Step::None, 2> : Load<Step::None, 1>, is, imm11, VfOff(ft), With::LQ), SetLanes(ft, mask, Lane::Unknown);
				break;
			case Lo::LQI:
				if (!is)
				{
					if (ft)
						memory(mask == 15 ? Load<Step::None, 2> : Load<Step::None, 1>, 0, 0, VfOff(ft), With::LQ);
				}
				else if (ft)
					memory(mask == 15 ? Load<Step::After, 2> : Load<Step::After, 1>, is, 0, VfOff(ft), With::LQI);
				else
					vi(Vi::AddImm, is, 1, is);
				SetLanes(ft, mask, Lane::Unknown);
				break;
			case Lo::LQD:
				if (!is)
				{
					if (ft)
						memory(mask == 15 ? Load<Step::BeforeVi0, 2> : Load<Step::BeforeVi0, 1>, 0, 0, VfOff(ft), With::None);
				}
				else if (ft)
					memory(mask == 15 ? Load<Step::Before, 2> : Load<Step::Before, 1>, is, 0, VfOff(ft), With::None);
				else
					vi(Vi::AddImm, is, 0xffff, is);
				SetLanes(ft, mask, Lane::Unknown);
				break;
			case Lo::SQ: memory(mask == 15 ? StoreOp<Step::None, true> : StoreOp<Step::None, false>, it, imm11, VfOff(fs), With::SQ); break;
			case Lo::SQI:
				if (it)
					memory(mask == 15 ? StoreOp<Step::After, true> : StoreOp<Step::After, false>, it, 0, VfOff(fs), With::SQI);
				else
					memory(mask == 15 ? StoreOp<Step::None, true> : StoreOp<Step::None, false>, 0, 0, VfOff(fs), With::SQ);
				break;
			case Lo::SQD:
				if (it)
					memory(mask == 15 ? StoreOp<Step::Before, true> : StoreOp<Step::Before, false>, it, 0, VfOff(fs), With::None);
				else
					memory(mask == 15 ? StoreOp<Step::BeforeVi0, true> : StoreOp<Step::BeforeVi0, false>, 0, 0, VfOff(fs), With::None);
				break;
			case Lo::ILW: case Lo::ILWR:
				if (it)
					memory(LoadVi, is, p.lo == Lo::ILW ? imm11 : 0, ViOff(it), With::None)->rec.d = u16(VuIlwLaneOffset(c));
				break;
			case Lo::ISW: case Lo::ISWR: memory(StoreVi<>, is, p.lo == Lo::ISW ? imm11 : 0, ViOff(it), With::None); break;
			case Lo::IADDIU: vi(Vi::AddImm, is, imm15, it); break;
			case Lo::ISUBIU: vi(Vi::AddImm, is, u16(-imm15), it); break;
			case Lo::IADDI: vi(Vi::AddImm, is, u16((c >> 6 & 0x10 ? 0xfff0 : 0) | (c >> 6 & 0xf)), it); break;
			case Lo::IADD: vi(Vi::Add, is, ViOff(it), id); break;
			case Lo::ISUB: vi(Vi::Sub, is, ViOff(it), id); break;
			case Lo::IAND: vi(Vi::And, is, ViOff(it), id); break;
			case Lo::IOR: vi(Vi::Or, is, ViOff(it), id); break;
			case Lo::MOVE: case Lo::MR32:
				if (ft && mask)
				{
					const bool turn = p.lo == Lo::MR32;
					Lane from[4];
					for (u32 l = 0; l < 4; ++l)
						from[l] = k.lane[fs][turn ? (l + 1) & 3 : l] == Lane::Clean ? Lane::Clean : Lane::Unknown;
					if (turn)
						EmitMove(MoveOp<Move::Rotate, true>, MoveOp<Move::Rotate, false>, VfOff(fs), ft, mask);
					else if (ft != fs)
						EmitMove(MoveOp<Move::Copy, true>, MoveOp<Move::Copy, false>, VfOff(fs), ft, mask);
					else
						break;
					for (u32 l = 0; l < 4; ++l)
						if (mask & LaneBit(l))
							k.lane[ft][l] = from[l];
				}
				break;
			case Lo::MFIR:
				if (ft)
					EmitMove(MoveOp<Move::FromVi, true>, MoveOp<Move::FromVi, false>, ViOff(is), ft, mask), SetLanes(ft, mask, Lane::Unknown);
				break;
			case Lo::MFP:
				if (ft)
					EmitMove(MoveOp<Move::Splat, true>, MoveOp<Move::Splat, false>, ViOff(REG_P), ft, mask), SetLanes(ft, mask, Lane::Unknown);
				break;
			case Lo::RNEXT: case Lo::RGET:
				if (!ft)
					break;
				if (p.lo == Lo::RNEXT)
					Emit(RandomOp<Random::Next>);
				EmitMove(MoveOp<Move::Splat, true>, MoveOp<Move::Splat, false>, ViOff(REG_R), ft, mask);
				SetLanes(ft, mask, Lane::Unknown);
				break;
			case Lo::RINIT: Emit(RandomOp<Random::Init>).rec.a = VfOff(fs) + fsf * 4; break;
			case Lo::RXOR: Emit(RandomOp<Random::Xor>).rec.a = VfOff(fs) + fsf * 4; break;
			case Lo::MTIR:
				if (it)
				{
					Op& o = Emit(ToVi);
					o.rec.a = VfOff(fs) + fsf * 4;
					o.rec.c = ViOff(it);
					o.with = With::ToVi;
				}
				break;
			case Lo::XTOP: case Lo::XITOP:
				if (it)
				{
					Op& o = Emit(SetVi);
					o.rec.c = ViOff(it);
					o.rec.ptr = p.lo == Lo::XTOP ? &vu1Thread.vifRegs.top : &vu1Thread.vifRegs.itop;
				}
				break;
			case Lo::FMAND: case Lo::FMEQ: case Lo::FMOR:
				if (it)
				{
					Op& o = Emit(p.lo == Lo::FMAND ? MacTest<Test::And> : p.lo == Lo::FMEQ ? MacTest<Test::Equal> : MacTest<Test::Or>);
					o.rec.a = ViOff(is);
					o.rec.c = ViOff(it);
					o.rec.d = u16(offsetof(Ctx, mac) + 16 * mac.item[macSeen[n]].slot);
				}
				break;
			case Lo::FSAND: case Lo::FSEQ: case Lo::FSOR:
				if (it)
				{
					Op& o = Emit(p.lo == Lo::FSAND ? StatusTest<Test::And> : p.lo == Lo::FSEQ ? StatusTest<Test::Equal> : StatusTest<Test::Or>);
					o.rec.b = u16((c >> 21 & 1) << 11 | (c & 0x7ff));
					o.rec.c = ViOff(it);
					o.rec.d = u16(offsetof(Ctx, mac) + 16 * mac.item[macSeen[n]].slot);
					o.rec.lo = p.issue;
				}
				break;
			case Lo::FCAND: case Lo::FCEQ: case Lo::FCOR: case Lo::FCGET:
			{
				if (p.lo == Lo::FCGET && !it)
					break;
				Op& o = Emit(p.lo == Lo::FCAND ? ClipTest<Test::And> : p.lo == Lo::FCEQ ? ClipTest<Test::Equal> : p.lo == Lo::FCOR ? ClipTest<Test::Or> : ClipGet);
				o.rec.c = ViOff(it);
				o.rec.d = u16(offsetof(Ctx, clip) + 4 * clip.item[clipSeen[n]].slot);
				o.rec.lo = c & 0xffffffu;
				break;
			}
			case Lo::FCSET:
			{
				const s32 slot = clip.item[clipOf[n]].slot;
				Op& o = Emit(ClipSet);
				o.rec.d = u16(offsetof(Ctx, clip) + 4 * (slot >= 0 ? slot : s32(3 + Temps)));
				o.rec.lo = c & 0xffffffu;
				break;
			}
			case Lo::DIV: case Lo::SQRT: case Lo::RSQRT:
			{
				Publish how = Publish::Later;
				bool used = false;
				if (!aside)
					StudyDivide(n, how, used);
				used = used && !(doubt.pairs >> n & 1);
				Op& o = Emit(s_divides[size_t(p.lo) - size_t(Lo::DIV)][size_t(how)]);
				o.kind = Op::Divide;
				o.rec.a = VfOff(fs) + fsf * 4;
				o.rec.b = VfOff(ft) + ftf * 4;
				o.rec.d = used;
				o.rec.g = u16(n);
				o.rec.e = how == Publish::Later ? CleanPendingQ : CleanQ;
				k.divUsed = used;
				k.pendingDivide = how == Publish::Later;
				k.early = how == Publish::EarlyKeep;
				if (how != Publish::Later)
					k.laneQ = used ? Lane::Clean : Lane::Unknown;
				break;
			}
			case Lo::EFU:
			{
				const bool direct = !aside && StudyEfu(n);
				Op& o = Emit(direct ? EfuOp<true> : EfuOp<false>);
				auto* leaf = static_cast<Leaf*>(Take(sizeof(Leaf)));
				*leaf = {p.lowerLeaf, c};
				o.rec.ptr = leaf;
				k.pendingEfu = !direct;
				break;
			}
			case Lo::BAL: if (it && n != jumpPair) vi(Vi::AddImm, 0, u16((at[n] + 16) >> 3), it); [[fallthrough]];
			case Lo::B: if (n == jumpPair) EmitJump(n); break;
			case Lo::Nop: case Lo::WAIT: case Lo::XGKICK: break;
			default:
				if (n == jumpPair)
					EmitJump(n);
				else
					EmitSide(n);
				break;
		}
	}
	s32 HistoryFor(u32 n)
	{
		const u32 c = pair[n].lower, is = c >> 11 & 15, it = c >> 16 & 15;
		const bool two = pair[n].lo == Lo::IBEQ || pair[n].lo == Lo::IBNE;
		const u32 last = hist.SeenAt(pair[n].issue - 1);
		const auto& w = hist.item[last];
		if (!w.reg || w.issue != pair[n].issue - 1 || !(w.reg == is || (two && w.reg == it)))
			return -1;
		u32 first = last;
		for (u32 i = last; i-- > 0 && w.issue - hist.item[i].issue <= 3;)
			if (hist.item[i].reg == w.reg)
				first = i;
		return static_cast<s32>(first);
	}

	bool Analyze()
	{
		if (!Shape())
			return false;
		u32 next = 0;
		for (u32 n = 0; n < count; ++n)
		{
			pipes.Issue(pair[n]);
			if (next < sides && exit[next].last == n)
				pipes.Leave(exit[next++].key);
		}
		pipes.Leave(Last().key);
		Last().last = count - 1;
		if (kickInE)
			Last().key.rest |= u64(1) << 44;
		for (u32 i = 0; i <= sides; ++i)
			exit[i].key.rest |= key.rest & (StopsOnD | StopsOnT);
		return true;
	}

	void Study()
	{
		mac.Entry(-1000, 0);
		clip.Entry(-1000, 0);
		hist.Entry(-1000, 0);
		for (s32 age = 3; age >= 0; --age)
		{
			if (age < 3 && (key.rest >> age & 1))
				mac.Entry(-age, 3 - age);
			if (age < 3 && (key.rest >> (3 + age) & 1))
				clip.Entry(-age, 3 - age);
			if (const u32 reg = key.rest >> (28 + 4 * age) & 15)
				hist.Entry(-age, age, u8(reg));
		}
		const auto read = [](Instances& t, u32 i, u32 n) { t.item[i].lastRead = std::max(t.item[i].lastRead, s32(n)); };
		u32 next = 0;
		for (u32 n = 0; n < count; ++n)
		{
			const PairPlan& p = pair[n];
			macSeen[n] = mac.SeenAt(p.issue - 4);
			clipSeen[n] = clip.SeenAt(p.issue - 4);
			if (!p.dropLower)
			{
				if (p.lo >= Lo::FMAND && p.lo <= Lo::FSOR)
					read(mac, macSeen[n], n);
				if (p.lo >= Lo::FCAND && p.lo <= Lo::FCGET)
					read(clip, clipSeen[n], n);
				if (IsConditional(p.lo))
				{
					const s32 h = HistoryFor(n);
					if (h >= 0)
						read(hist, h, n);
					(n == jumpPair ? jumpHistory : exit[next].history) = h;
				}
			}
			if (p.up.kind == UpperKind::Fmac || p.up.kind == UpperKind::Cross)
				macOf[n] = mac.Produce(p.issue, n);
			if (p.up.kind == UpperKind::Clip || (p.lo == Lo::FCSET && !p.dropLower))
				clipOf[n] = clip.Produce(p.issue, n);
			if (p.wrote)
				hist.Produce(p.issue, n, p.wrote);
			if (next < sides && exit[next].last == n)
				Leave(exit[next++], false);
		}
		Leave(Last(), true);
		for (u32 i = 0; i <= sides; ++i)
			if (i != sides || !stop)
				Carry(exit[i]);
		mac.Place();
		clip.Place();
		hist.Place();
	}

	void Carry(const ExitPlan& x)
	{
		s32 after = pair[x.last].issue;
		u32 found = 0;
		for (u32 n = x.last + 1; n-- > 0 && after - pair[n].issue < 4 && found < 4;)
		{
			if (!pair[n].wrote)
				continue;
			logs |= u64(1) << n;
			after = pair[n].issue;
			++found;
		}
	}

	void Leave(ExitPlan& x, bool last)
	{
		const s32 end = pair[x.last].issue;
		const auto flags = [&](Instances& t, s32* slots, u32 shift) {
			const u32 newest = t.count - 1, visible = t.SeenAt(end - 3);
			for (u32 i = 0; i < t.count; ++i)
			{
				const s32 age = end - t.item[i].issue;
				if (last && stop && i != newest)
					continue;
				s32 slot;
				if (age <= 2)
				{
					slot = 3 - age;
					x.key.rest |= u64(1) << (shift + age);
				}
				else if (i == visible)
					slot = 0;
				else
					continue;
				slots[slot] = i;
				Use(t.item[i], x, slot, last);
			}
		};
		flags(mac, x.mac, 0);
		flags(clip, x.clip, 3);
		if (last && stop)
			return;
		const auto& newest = hist.item[hist.count - 1];
		const u32 regs = x.regs | (newest.issue == end ? x.first & (1u << newest.reg) : 0);
		for (u32 i = 1; i < hist.count; ++i)
		{
			const s32 age = end - hist.item[i].issue;
			if (age > 3 || !(regs >> hist.item[i].reg & 1))
				continue;
			x.hist[age] = i;
			x.key.rest |= u64(hist.item[i].reg) << (28 + 4 * age);
			Use(hist.item[i], x, age, last);
		}
	}
	static void Use(Instances::Item& item, const ExitPlan& x, s32 slot, bool last)
	{
		if (last)
			item.leaves = slot;
		else
			item.lastRead = std::max(item.lastRead, s32(x.last));
	}

	template <class T>
	void EmitMoves(const Instances& t, const s32* slots, size_t base)
	{
		s32 from[4];
		u32 todo = 0;
		for (s32 to = 0; to < 4; ++to)
			if (slots[to] >= 0 && t.item[slots[to]].slot != to)
			{
				from[to] = t.item[slots[to]].slot;
				todo |= 1u << to;
			}
		const auto move = [&](u32 a, u32 b) {
			Op& o = Emit(MoveSlot<T>);
			o.rec.a = u16(base + a * sizeof(T));
			o.rec.b = u16(base + b * sizeof(T));
		};
		const u32 spare = 4 + Temps - 2;
		while (todo)
		{
			u32 ready = 4;
			for (u32 to = 0; to < 4 && ready == 4; ++to)
			{
				if (!(todo >> to & 1))
					continue;
				bool busy = false;
				for (u32 other = 0; other < 4; ++other)
					busy |= (todo >> other & 1) && other != to && from[other] == s32(to);
				if (!busy)
					ready = to;
			}
			if (ready == 4)
			{
				ready = std::countr_zero(todo);
				move(ready, spare);
				for (u32 other = 0; other < 4; ++other)
					if ((todo >> other & 1) && from[other] == s32(ready))
						from[other] = spare;
			}
			move(from[ready], ready);
			todo &= ~(1u << ready);
		}
	}

	static bool StepsItself(const PairPlan& p)
	{
		const u32 is = p.lower >> 11 & 15, it = p.lower >> 16 & 15;
		if (p.lo == Lo::IADD)
			return p.wrote == is || p.wrote == it;
		return (p.lo == Lo::IADDIU || p.lo == Lo::ISUBIU || p.lo == Lo::IADDI) && p.wrote == is;
	}
	u16 keepOld = 0;

	void EmitPair(u32 n, bool aside)
	{
		const PairPlan& p = pair[n];
		if (p.retireQ)
		{
			if (k.entryQ)
			{
				const bool ask = !(doubt.lanes[0] & CleanPendingQ);
				if (ask)
					need[0] |= CleanPendingQ;
				Emit(RetireQ);
				k.laneQ = ask ? Lane::Clean : Lane::Unknown;
			}
			else if (k.pendingDivide)
			{
				Emit(RetireQ);
				k.laneQ = k.divUsed ? Lane::Clean : Lane::Unknown;
			}
			k.entryQ = k.pendingDivide = k.early = false;
		}
		if (p.retireP && (k.entryP || k.pendingEfu))
		{
			Emit(RetireP);
			k.entryP = k.pendingEfu = false;
		}
		if (p.wrote && (logs >> n & 1))
		{
			Op& o = Emit(LogVi);
			o.rec.a = ViOff(p.wrote);
			o.rec.lo = u32(p.wrote) << 16;
			o.rec.hi = p.issue;
		}
		if (p.wrote)
		{
			const auto& h = hist.item[k.writes++];
			const u32 at = u32(offsetof(Ctx, hist) + 2 * h.slot);
			if (h.slot >= 0 && StepsItself(p))
				keepOld = u16(at);
			else if (h.slot >= 0)
			{
				Op& o = Emit(SaveVi);
				o.rec.a = ViOff(p.wrote);
				o.rec.d = u16(at);
			}
		}
		const auto lower = [&] {
			if (p.immediate)
			{
				Emit(SetI).rec.lo = p.lower;
				k.iKnown = true;
				k.iValue = p.lower;
			}
			else if (!p.dropLower)
				EmitLower(n, aside);
		};
		if (p.exchange)
		{
			const u32 reg = p.ur.VFwrite;
			Lane before[4], after[4];
			Emit(SetAside).rec.a = VfOff(reg);
			std::memcpy(before, k.lane[reg], sizeof(before));
			EmitUpper(n);
			std::memcpy(after, k.lane[reg], sizeof(after));
			std::memcpy(k.lane[reg], before, sizeof(before));
			Emit(Exchange).rec.a = VfOff(reg);
			lower();
			std::memcpy(k.lane[reg], after, sizeof(after));
			Emit(Exchange).rec.a = VfOff(reg);
		}
		else if (p.lowerFirst)
		{
			lower();
			EmitUpper(n);
		}
		else
		{
			EmitUpper(n);
			lower();
		}
	}

	void EmitExit(u32 index)
	{
		ExitPlan& x = exit[index];
		const bool last = index == sides;
		if (k.early)
			Emit(WithdrawQ);
		EmitMoves<Vec>(mac, x.mac, offsetof(Ctx, mac));
		EmitMoves<u32>(clip, x.clip, offsetof(Ctx, clip));
		EmitMoves<u16>(hist, x.hist, offsetof(Ctx, hist));
		Wish wanted = WishOf(last ? at[count - 1] : at[x.branch], last && jumpPair != ~0u ? 0 : x.pc);
		if (again && again->ends[index])
			wanted = again->granted[index];
		else if (again)
			again->granted[index] = wanted;
		granted[index] = wanted;
		u64 keep[2] = {~u64(0), ~u64(0)}, gen[2] = {};
		for (u32 reg = 1; reg < 32 && !(last && stop); ++reg)
		{
			u32 test = 0, bits = 0;
			for (u32 l = 0; l < 4; ++l)
			{
				const u64 bit = u64(1) << ((reg & 15) * 4 + l);
				if (k.lane[reg][l] == Lane::Clean)
					gen[reg >> 4] |= bit;
				else if (k.lane[reg][l] == Lane::Unknown)
				{
					if (wanted.lanes[reg >> 4] & bit)
						test |= LaneBit(l), bits |= 1u << l;
					else
						keep[reg >> 4] &= ~bit;
				}
			}
			if (test)
			{
				Op& o = Emit(NoteClean);
				o.rec.a = VfOff(reg);
				o.rec.d = u16((reg & 15) * 4);
				o.rec.e = MaskOffset(test);
				o.rec.f = u16(bits);
				o.rec.h = reg >> 4;
			}
		}
		const Lane* a = k.lane[32];
		const auto all = [&](u32 lanes, Lane s) { for (u32 l = 0; l < lanes; ++l) if (a[l] != s) return false; return true; };
		const auto any = [&](u32 lanes, Lane s) { for (u32 l = 0; l < lanes; ++l) if (a[l] == s) return true; return false; };
		if (all(4, Lane::Clean)) gen[0] |= CleanAcc; else if (any(4, Lane::Unknown)) keep[0] &= ~CleanAcc;
		if (all(3, Lane::Clean)) gen[0] |= CleanAcc3; else if (any(3, Lane::Unknown)) keep[0] &= ~CleanAcc3;
		Op& o = Emit(nullptr);
		o.kind = Op::EndOp;
		o.index = index;
		EndRec& e = ends[index];
		e = {};
		e.next = &s_stub[StubFall];
		e.keep0 = keep[0];
		e.keep1 = keep[1];
		e.gen0 = gen[0];
		e.gen1 = gen[1];
		e.len = pair[x.last].issue;
		e.self = self;
		e.index = index;
		e.key = x.key;
		e.pc = x.pc;
		e.pairs = x.last + 1;
		e.branchAt = last ? NoBranch : at[x.branch];
		e.lastAt = last ? at[count - 1] : at[x.branch];
		if (last && kick)
			e.kickReg = ViOff(pair[count - 1].lower >> 11 & 15);
	}
	EndRec ends[MaxExits + 1];
	Wish granted[MaxExits + 1]{};
	u32 lastPart = 0, mainOps = 0;

	void EmitMain()
	{
		Study();
		std::memset(k.lane, 0, sizeof(k.lane));
		for (Lane& l : k.lane[0])
			l = Lane::Clean;
		while (k.writes < hist.count && hist.item[k.writes].pair < 0)
			++k.writes;
		k.entryQ = key.rest >> 18 & 15;
		k.entryP = key.rest >> 22 & 63;
		for (u32 n = 0; n < count; ++n)
			EmitPair(n, false);
		lastPart = ops;
		EmitExit(sides);
		mainOps = ops;
	}
	u32 EmitSideExit(u32 i)
	{
		const u32 first = ops;
		room = std::size(op);
		k = atSide[i];
		EmitPair(exit[i].last, true);
		EmitExit(i);
		return first;
	}

	void FillJump(JumpRec& j, u32 n)
	{
		const PairPlan& p = pair[n];
		const u32 c = p.lower;
		const Cond cond = CondOf(p.lo);
		j = {};
		j.taken = &s_stub[StubTaken];
		j.fall = &s_stub[StubFall];
		j.is = ViOff(c >> 11 & 15);
		j.it = ViOff(c >> 16 & 15);
		j.pc = cond == Cond::Register ? ~0u : TargetOf(n);
		j.fallPC = (at[n] + 16) & 0x3fffu;
		if ((p.lo == Lo::BAL || p.lo == Lo::JALR) && (c >> 16 & 15))
		{
			j.link = ViOff(c >> 16 & 15);
			j.linkValue = (at[n] + 16) >> 3;
		}
		const Old old = OldOf(n, jumpHistory, j.old);
		if (cond == Cond::Register)
			j.old = RegisterJump;
		j.fn = s_jumps[size_t(cond) * 4 + size_t(old)];
	}

	const u8* Lower(bool safe, u32 section, u32 first, u32* where, Stream* stream)
	{
		u8* const base = static_cast<u8*>(Take((ops - first) * sizeof(Rec) + sizeof(EndRec) + sizeof(JumpRec), 32));
		u8* out = base;
		JumpRec* jump = nullptr;
		for (u32 i = first; i < ops; ++i)
		{
			where[i - first] = u32(out - base);
			const Op& o = op[i];
			if (o.kind == Op::JumpOp)
			{
				jump = reinterpret_cast<JumpRec*>(out);
				FillJump(*jump, o.index);
				out += sizeof(JumpRec);
				continue;
			}
			if (o.kind == Op::EndOp)
			{
				EndRec& e = *reinterpret_cast<EndRec*>(out);
				out += sizeof(EndRec);
				e = ends[o.index];
				if (const EndRec* old = self->ends ? self->ends[o.index] : nullptr; old && !safe)
					e.hits = old->hits;
				const bool last = o.index == sides;
				if (last)
					e.jump = jump ? jump : jumpPair != ~0u ? self->ends[o.index]->jump : nullptr;
				const bool linked = !e.jump, kicks = last && kick, stops = last && stop;
				e.fn = (safe || kicks || stops) ? s_ends[linked * 8 + safe * 4 + kicks * 2 + stops] : !last ? End<true, true> : linked ? End<true, false> : End<false, false>;
				if (!safe && self->ends)
					self->ends[o.index] = &e;
				continue;
			}
			Rec& r = *reinterpret_cast<Rec*>(out);
			out += sizeof(Rec);
			r = o.rec;
			if (o.kind == Op::PacketOnly || o.kind == Op::FmacScreened || (safe && o.kind == Op::FmacFast))
			{
				auto* packet = static_cast<Arithmetic::Packet*>(Take(sizeof(Arithmetic::Packet)));
				*packet = {};
				Arithmetic::Prepare(o.pair->upper, o.pair->upperLeaf, *packet);
				r.fn = o.kind == Op::PacketOnly || r.fn ? PacketOp :
					o.exact ? s_exact[(((size_t(o.arith == Arith::Sub) * 2 + o.scalar) * 3 + size_t(o.dest)) * 2 + o.full) * 2 + o.flag] :
					s_screened[(((size_t(o.arith) * 2 + o.scalar) * 3 + size_t(o.dest)) * 2 + o.full) * 2 + o.flag];
				r.ptr = packet;
				r.f = u16(o.cycle);
				if (o.kind != Op::PacketOnly && !o.flag)
					r.d = 0xffffu;
				continue;
			}
			if (o.kind == Op::ProofOnly || o.kind == Op::Divide)
			{
				if (safe && o.kind == Op::ProofOnly)
					r.fn = Skip;
				if (safe && o.kind == Op::Divide)
					r.d = 0;
				r.ptr = self;
				r.f = u16(section);
				r.h = u16(i + 1 - first);
				continue;
			}
			const bool misc = o.kind == Op::MiscKind;
			if (!misc && (o.kind != Op::FmacFast || r.fn))
				continue;
			With w = With::None;
#if NX_FUSE
			if (!safe && o.dest != Dest::None && op[i + 1].kind == Op::Plain && op[i + 1].with != With::None)
			{
				const Rec& l = op[i + 1].rec;
				w = op[i + 1].with;
				r.f = l.a;
				r.g = l.b;
				r.h = l.c;
				r.lo = l.lo;
				r.hi = l.e;
				++i;
			}
#endif
			r.fn = misc ? SelectMisc(o.misc, o.scalar, o.full, w) : SelectUpper(o.arith, o.scalar, o.dest, o.full, o.flag, w);
		}
		if (stream && section == 0)
		{
			stream->base = base;
			stream->last = base + where[lastPart - first];
			stream->sides = static_cast<Rec**>(Take((sides + 1) * sizeof(Rec*)));
			Rec* const stubs = static_cast<Rec*>(Take(sides * sizeof(Rec), 32));
			for (u32 i = first; i < ops; ++i)
			{
				if (op[i].kind != Op::SideOp)
					continue;
				const u32 index = op[i].index;
				stubs[index] = {};
				stubs[index].fn = FirstExit;
				stubs[index].a = u16(index);
				stubs[index].b = safe;
				stubs[index].ptr = self;
				Rec* const branch = reinterpret_cast<Rec*>(base + where[i - first]);
				branch->ptr = &stubs[index];
				stream->sides[index] = branch;
			}
		}
		return base;
	}
};

alignas(Builder) static u8 s_builder[sizeof(Builder)];
static u32 s_where[Builder::MaxOps];

static Builder& Prepare(u32 pc, const Key& key, Block* self, Block* again, u32 maxPairs, bool& ok)
{
	Builder& b = *new (s_builder) Builder(pc, key);
	b.self = self;
	b.again = again;
	if (again)
		b.room = u32(std::size(b.op));
	b.doubt = self->doubt;
	if (maxPairs)
		b.maxPairs = maxPairs;
	ok = b.Analyze();
	if (ok)
		b.EmitMain();
	if (b.crowded)
		return Prepare(pc, key, self, again, b.maxPairs / 2, ok);
	return b;
}

static void RecordWords(Block* block, Builder& b)
{
	std::sort(b.depends, b.depends + b.dependCount);
	const u32 n = u32(std::unique(b.depends, b.depends + b.dependCount) - b.depends);
	Run* const runs = static_cast<Run*>(Take(n * sizeof(Run)));
	u32* const words = static_cast<u32*>(Take(n * 8));
	for (u32 i = 0; i < n; ++i)
	{
		std::memcpy(words + i * 2, VU1.Micro + b.depends[i], 8);
		if (i && b.depends[i] == b.depends[i - 1] + 8)
			++runs[block->runCount - 1].pairs;
		else
			runs[block->runCount++] = {b.depends[i], 1};
	}
	block->words = words;
	block->runs = runs;
}

static Block* Build(Ctx* cx, u32 pc, const Key& key)
{
	Block* const block = static_cast<Block*>(Take(sizeof(Block), 64));
	*block = {};
	block->pc = pc;
	block->key = key;
	block->gen = cx->gen;
	block->doubt = DoubtOf(pc);
	bool ok;
	Builder& b = Prepare(pc, key, block, nullptr, 0, ok);
	RecordWords(block, b);
	++g_stat[StBuilt];
	if (!ok)
	{
		block->bail = true;
		block->len = ~0u;
		return block;
	}
	block->pairs = b.count;
	block->maxPairs = b.maxPairs;
	block->follow = b.follow;
	block->len = b.pipes.now;
	block->need0 = b.need[0];
	block->need1 = b.need[1];
	block->endCount = b.sides + 1;
	block->ends = static_cast<EndRec**>(Take(block->endCount * sizeof(EndRec*)));
	std::memset(block->ends, 0, block->endCount * sizeof(EndRec*));
	block->granted = static_cast<Wish*>(Take(block->endCount * sizeof(Wish)));
	std::memset(block->granted, 0, block->endCount * sizeof(Wish));
	block->granted[b.sides] = b.granted[b.sides];
	block->fast = b.Lower(false, 0, 0, s_where, &block->main);
	return block;
}

struct Room
{
	Room()
	{
		s_useSpare = ArenaSize - s_arenaUsed < SpareSize;
		if (!s_useSpare)
			return;
		s_spareUsedUp = true;
		s_ctx.gen = NoContent;
	}
	~Room() { s_useSpare = false; }
};

static const u8* SafeStream(Block* block)
{
	if (!block->safe.base)
	{
		const Room room;
		Stream made{};
		bool ok;
		Builder& b = Prepare(block->pc, block->key, block, block, block->maxPairs, ok);
		made.at = static_cast<u32*>(Take((b.ops + 1) * 4));
		made.sideAt = static_cast<u32**>(Take(block->endCount * sizeof(u32*)));
		std::memset(made.sideAt, 0, block->endCount * sizeof(u32*));
		const u8* const base = b.Lower(true, 0, 0, made.at, &made);
		if (s_useSpare)
		{
			s_spareStream = made;
			return base;
		}
		block->safe = made;
	}
	return block->safe.base;
}

static const u8* MakeExit(Block* block, u32 index, bool safe)
{
	const Room room;
	++g_stat[StExits];
	Stream& stream = !safe ? block->main : block->safe.base ? block->safe : s_spareStream;
	bool ok;
	Builder& b = Prepare(block->pc, block->key, block, block, block->maxPairs, ok);
	const bool last = index + 1 == block->endCount;
	const u32 first = last ? b.lastPart : b.EmitSideExit(index);
	if (last)
		b.ops = b.mainOps;
	u32* where = s_where;
	if (safe)
		where = stream.sideAt[index] = static_cast<u32*>(Take((b.ops - first + 1) * 4));
	const u8* const made = b.Lower(safe, last ? 0 : 1 + index, first, where, nullptr);
	if (last)
	{
		Rec& gate = *reinterpret_cast<Rec*>(stream.last);
		gate.fn = Goto;
		gate.ptr = made;
	}
	else
		stream.sides[index]->ptr = made;
	return made;
}

static const u8* SafeAt(Block* block, u32 section, u32 operation)
{
	const u8* const base = SafeStream(block);
	Stream& stream = block->safe.base ? block->safe : s_spareStream;
	if (!section)
		return base + stream.at[operation];
	if (!stream.sideAt[section - 1])
		MakeExit(block, section - 1, true);
	return static_cast<const u8*>(stream.sides[section - 1]->ptr) + stream.sideAt[section - 1][operation];
}

static bool StoreFull() { return s_spareUsedUp || ArenaSize - s_arenaUsed < ArenaReserve; }

static const Block* Find(Ctx* cx, u32 pc, const Key& key)
{
	if (StoreFull())
		DropBlocks();
	cx->gen = cx->content;
	Block** const bucket = &s_bucket[BucketOf(pc, key)];
	for (Block* b = *bucket; b; b = b->chain)
	{
		if (b->pc != pc || !(b->key == key) || b->stale)
			continue;
		if (b->gen != cx->gen)
		{
			if (!WordsMatch(*b, VU1.Micro))
				continue;
			b->gen = cx->gen;
		}
		return b;
	}
	Block* const b = Build(cx, pc, key);
	b->chain = *bucket;
	*bucket = b;
	return b;
}

static u32 AsksHistory(u32 pc)
{
	Builder& b = *new (s_builder) Builder(pc, Key{});
	ExitPlan x;
	b.HistoryRegs(pc, 0, 0, x, 12);
	return x.regs;
}

static void Retire(Block* block)
{
	block->stale = true;
	block->gen = 0;
}

static void NoteScan(const EndRec* q, u64 miss0, u64 miss1)
{
	Block* const block = q->self;
	if (block->stale || !block->ends || block->ends[q->index] != q)
		return;
	Wish& w = WishOf(q->lastAt, q->jump ? 0 : q->pc);
	w.lanes[0] |= miss0;
	w.lanes[1] |= miss1;
	Wish& granted = block->granted[q->index];
	if (++block->scans < 8 || !((miss0 & ~granted.lanes[0]) | (miss1 & ~granted.lanes[1])) || ArenaSize - s_arenaUsed < ArenaReserve)
		return;
	block->scans = 0;
	granted = w;
	++g_stat[StRemade];
	MakeExit(block, q->index, false);
}

static bool FailsOften(Block* block)
{
	if ((++block->misses & 7) || block->stale)
		return false;
	u64 runs = 0;
	for (u32 i = 0; i < block->endCount; ++i)
		runs += block->ends[i] ? block->ends[i]->hits : 0;
	return u64(block->misses) * 4 > runs + block->misses;
}
static void Settle(Block* block, Doubt& d)
{
	if (block->doubt.times >= 3)
		return;
	if (++d.times >= 3)
		d.lanes[0] = d.lanes[1] = d.pairs = ~u64(0);
	++g_stat[StDoubts];
	Retire(block);
}
static void NoteMiss(Block* block, u64 miss0, u64 miss1)
{
	if (!FailsOften(block))
		return;
	Doubt& d = DoubtOf(block->pc);
	d.lanes[0] |= miss0;
	d.lanes[1] |= miss1;
	Settle(block, d);
}
static void NoteSlip(Block* block, u32 pair)
{
	if (!FailsOften(block))
		return;
	Doubt& d = DoubtOf(block->pc);
	d.pairs |= u64(1) << pair;
	Settle(block, d);
}

static void Judge(const EndRec* q)
{
	Block* const block = q->self;
	if (block->stale)
		return;
	u64 past = 0;
	for (u32 i = q->index + 1; i < block->endCount; ++i)
		past += block->ends[i] ? block->ends[i]->hits : 0;
	const u32 index = q->branchAt >> 3;
	if (q->hits <= past || s_flips[index] >= 4)
		return;
	++s_flips[index];
	++g_stat[StFlips];
	s_follow[index] = (block->follow >> q->index & 1) ? Follow::Fall : Follow::Taken;
	Retire(block);
}
