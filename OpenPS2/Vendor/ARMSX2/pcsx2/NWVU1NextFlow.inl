// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

enum class Cond : u8 { Eq, Ne, Ltz, Gtz, Lez, Gez, Always, Register };
enum class Old : u8 { None, Is, It, Both };

template <Cond C, Old H>
[[gnu::always_inline]] inline bool Holds(VURegs* vu, Ctx* cx, u32 isAt, u32 itAt, u32 old)
{
	const s16 is = (H == Old::Is || H == Old::Both) ? At<s16>(cx, old) : At<s16>(vu, isAt);
	if constexpr (C == Cond::Eq || C == Cond::Ne)
	{
		const s16 it = (H == Old::It || H == Old::Both) ? At<s16>(cx, old) : At<s16>(vu, itAt);
		return C == Cond::Eq ? is == it : is != it;
	}
	else
		return C == Cond::Ltz ? is < 0 : C == Cond::Gtz ? is > 0 : C == Cond::Lez ? is <= 0 : is >= 0;
}

template <Cond C, Old H, bool LeaveWhen>
NX_HOT SideBranch(NX_PARAMS)
{
	NX_REC;
	if (Holds<C, H>(vu, cx, q.a, q.b, q.d) == LeaveWhen)
	{
		r = static_cast<const u8*>(q.ptr);
		[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
	}
	NX_NEXT(sizeof(Rec));
}

template <Cond C, Old H>
NX_HOT Jump(NX_PARAMS)
{
	const JumpRec& q = *reinterpret_cast<const JumpRec*>(r);
	if constexpr (C == Cond::Register)
	{
		const u32 pc = (At<u16>(vu, q.is) * 8u) & 0x3fffu;
		cx->jumpPC = pc;
		nb = pc == q.pc ? q.taken : &s_stub[StubTaken];
	}
	else if constexpr (C == Cond::Always)
		nb = q.taken;
	else
		nb = Holds<C, H>(vu, cx, q.is, q.it, q.old) ? q.taken : q.fall;
	if (q.link)
		At<u16>(vu, q.link) = static_cast<u16>(q.linkValue);
	NX_NEXT(sizeof(JumpRec));
}

static void Scan(const VURegs* vu, const u64 want[2], u64 clean[2]);
static void Judge(const EndRec* q);
static const u8* Resolve(Ctx* cx, VURegs* vu, const EndRec* q, const Block* nb);
static const u8* RunKick(Ctx* cx, VURegs* vu, const EndRec* q, const Block* nb);
static void FinishProgram(Ctx* cx, VURegs* vu, const Key& key, u32 pc, u64 cycle);

#define NX_SPILL() (vst1q_f32(vu->ACC.F, acc), cx->clean[0] = clean0, cx->clean[1] = clean1, cx->left = left)
#define NX_RELOAD() (acc = vld1q_f32(vu->ACC.F), clean0 = cx->clean[0], clean1 = cx->clean[1], left = cx->left)

NX_HOT EndMiss(NX_PARAMS)
{
	NX_SPILL();
	r = Resolve(cx, vu, reinterpret_cast<const EndRec*>(r), nb);
	if (!r)
		return;
	NX_RELOAD();
	[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
}

NX_COLD EndJudge(NX_PARAMS)
{
	Judge(reinterpret_cast<const EndRec*>(r));
	[[clang::musttail]] return EndMiss(NX_ARGS);
}

template <bool Linked, bool Side>
NX_HOT End(NX_PARAMS)
{
	EndRec& q = *const_cast<EndRec*>(reinterpret_cast<const EndRec*>(r));
	if constexpr (Linked)
		nb = q.next;
	const u32 hits = ++q.hits;
#if NX_STATS
	++g_stat[StBlocks];
	g_stat[StPairs] += q.pairs;
#endif
	left -= q.len;
	clean0 = (clean0 & q.keep0) | q.gen0;
	clean1 = (clean1 & q.keep1) | q.gen1;
	if constexpr (Side)
	{
		if (__builtin_expect((hits & 127) == 0, 0))
		{
			[[clang::musttail]] return EndJudge(NX_ARGS);
		}
	}
	if (__builtin_expect((nb->gen == cx->gen) & (((nb->need0 & ~clean0) | (nb->need1 & ~clean1)) == 0) & (left > s64(nb->len)), 1))
	{
		r = nb->fast;
		[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
	}
	[[clang::musttail]] return EndMiss(NX_ARGS);
}

template <bool Linked, bool Safe, bool Kick, bool Stop>
NX_HOT EndOther(NX_PARAMS)
{
	EndRec& q = *const_cast<EndRec*>(reinterpret_cast<const EndRec*>(r));
	if constexpr (Linked)
		nb = q.next;
	++q.hits;
#if NX_STATS
	++g_stat[StBlocks];
	g_stat[StPairs] += q.pairs;
#endif
	left -= q.len;
	clean0 = (clean0 & q.keep0) | q.gen0;
	clean1 = (clean1 & q.keep1) | q.gen1;
	NX_SPILL();
	if constexpr (Safe)
	{
		static constexpr u64 all[2] = {~u64(0), ~u64(0)};
		Scan(vu, all, cx->clean);
	}
	if constexpr (Kick)
		r = RunKick(cx, vu, &q, Stop ? nullptr : nb);
	else if constexpr (!Stop)
		r = Resolve(cx, vu, &q, nb);
	if constexpr (Stop)
	{
		if constexpr (!Kick)
			FinishProgram(cx, vu, q.key, q.pc, static_cast<u64>(cx->limit - cx->left));
		return;
	}
	else
	{
		if (!r)
			return;
		NX_RELOAD();
		[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
	}
}

NX_COLD ToSafe(NX_PARAMS)
{
	const Rec& q = *reinterpret_cast<const Rec*>(r);
	Block* const block = const_cast<Block*>(static_cast<const Block*>(q.ptr));
	vst1q_f32(vu->ACC.F, acc);
	++g_stat[StSafeBlocks];
	NoteSlip(block, q.g);
	r = SafeAt(block, q.f, q.h);
	acc = vld1q_f32(vu->ACC.F);
	[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
}

NX_COLD FirstExit(NX_PARAMS)
{
	const Rec& q = *reinterpret_cast<const Rec*>(r);
	vst1q_f32(vu->ACC.F, acc);
	r = MakeExit(const_cast<Block*>(static_cast<const Block*>(q.ptr)), q.a, q.b != 0);
	acc = vld1q_f32(vu->ACC.F);
	[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
}
NX_HOT Goto(NX_PARAMS)
{
	r = static_cast<const u8*>(reinterpret_cast<const Rec*>(r)->ptr);
	[[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS);
}

static constexpr u32 NoStore = ~0u;
static void RefreshKickRange(Ctx* cx, VURegs* vu, u32 store = NoStore)
{
	if (!vu->xgkickenable)
	{
		cx->kickLo = cx->kickLen = 0;
		return;
	}
	u32 at = vu->xgkickaddr & 0x3fffu, size = vu->xgkicksizeremaining;
	cx->kickLo = at;
	bool last = size && vu->xgkickendpacket;
	for (unsigned tags = 0; !last && size < 0x4000u; ++tags)
	{
		if (tags == 64 || ((at + size) & 0x3fffu) == store)
		{
			size = 0x4000u;
			break;
		}
		const Gif_Tag tag(&vu->Mem[(at + size) & 0x3fffu]);
		if (tag.len + 16 >= 0x4000u)
		{
			size = 0x4000u;
			break;
		}
		size += 16 + tag.len;
		last = tag.tag.EOP != 0;
	}
	cx->kickLen = std::min(size, 0x4000u);
}

static void StepKick(VURegs* vu, u64 cycle)
{
	if (!vu->xgkickenable)
		return;
	const s64 behind = static_cast<s64>(cycle - vu->xgkicklastcycle) - 1;
	if (behind > 0)
		_vuXGKICKTransfer(static_cast<s32>(behind), false);
}
static void KickCatchUp(Ctx* cx, VURegs* vu, u64 cycle, u32 store)
{
	++g_stat[StKickTouch];
	StepKick(vu, cycle);
	RefreshKickRange(cx, vu, store);
}

static u32 EntryStatus(const Ctx* cx, const Vec& slot, u64 issue)
{
	u32 sticky = 0xC0u | cx->uoPub;
	for (u32 i = 0; i < cx->events; ++i)
		if (cx->event[i].visible <= issue + 4)
			sticky |= cx->event[i].bits;
	return CauseOf(slot) | sticky;
}

static void StoreVisible(Ctx* cx, VURegs* vu, const Vec& mac, u32 clip, u64 cycle)
{
	SettleSticky(cx, cycle);
	vu->VI[REG_MAC_FLAG].UL = MacOf(mac);
	vu->VI[REG_STATUS_FLAG].UL = CauseOf(mac) | 0xC0u | cx->uoPub | cx->diPub;
	vu->VI[REG_CLIP_FLAG].UL = clip;
}

static const Vec& NewestMac(const Ctx* cx, const Key& key)
{
	for (u32 age = 0; age < 3; ++age)
		if (key.rest >> age & 1)
			return cx->mac[3 - age];
	return cx->mac[0];
}

struct Writes
{
	struct { u32 cycle; u16 old; u8 reg; } w[4];
	u32 count;
	u32 since;
};
static Writes ReadWrites(const Ctx* cx, u32 now)
{
	const auto passed = [&](u32 from, u32 to) {
		u32 cycles = to - from;
		for (u32 i = 0; i < std::min<u32>(cx->stalls, std::size(cx->stall)); ++i)
			if (cx->stall[i].cycle - from < to - from)
				cycles -= cx->stall[i].length;
		return cycles;
	};
	Writes t{};
	t.since = 4;
	for (u32 i = 0; i < 4; ++i)
	{
		const u64 x = cx->wrote[(cx->writeAt / 8 + 3 - i) % 4];
		if (!x)
			break;
		const u32 cycle = static_cast<u32>(x >> 32) + static_cast<u32>(cx->limit);
		const u32 gap = passed(cycle, i ? t.w[i - 1].cycle : now);
		if (!i)
			t.since = std::min(gap, 4u);
		else if (gap >= 4)
			break;
		t.w[i] = {cycle, static_cast<u16>(x), static_cast<u8>(x >> 16)};
		t.count = i + 1;
	}
	return t;
}

static u32 AliasedWrites(const Ctx* cx, u64 cycle, u32 stall)
{
	const Writes t = ReadWrites(cx, static_cast<u32>(cycle));
	u32 found = 0;
	for (u32 i = 0; t.since < 4 && i < std::min(t.count, 3u); ++i)
		if (((stall + static_cast<u32>(cycle) - t.w[i].cycle + 9) & 0xffu) < 12)
			found |= 1u << t.w[i].reg;
	return found;
}

static void Materialize(Ctx* cx, VURegs* vu, const Key& key, u32 pc, u64 cycle)
{
	if (vu->xgkickenable)
		StepKick(vu, cycle);
	vu->cycle = cycle;
	vu->VI[REG_TPC].UL = pc;
	vu->branch = 0;
	vu->takedelaybranch = false;
	vu->ebit = key.rest >> 44 & 1;
	StoreVisible(cx, vu, cx->mac[0], cx->clip[0], cycle);
	const Vec& newest = NewestMac(cx, key);
	vu->macflag = MacOf(newest);
	vu->statusflag = CauseOf(newest) | 0xC0u | cx->uoLive | cx->diLive;
	vu->clipflag = cx->clipLive;

	std::memset(vu->fmac, 0, sizeof(vu->fmac));
	vu->fmacreadpos = vu->fmaccount = 0;
	u32 mac = 0, clip = cx->clip[0];
	for (s32 age = 3; age >= 0; --age)
	{
		if (age < 3 && (key.rest >> age & 1))
			mac = 3 - age;
		const bool clipped = age < 3 && (key.rest >> (3 + age) & 1);
		if (clipped)
			clip = cx->clip[3 - age];
		if (!(key.fmac >> (54 + age) & 1))
			continue;
		fmacPipe& p = vu->fmac[vu->fmaccount++];
		if (age < 3)
		{
			const u32 w = static_cast<u32>(key.fmac >> (18 * age)) & 0x3ffffu;
			p.xyzwupper = w & 15u;
			p.regupper = w >> 4 & 31u;
			p.xyzwlower = w >> 9 & 15u;
			p.reglower = w >> 13 & 31u;
		}
		p.flagreg = clipped ? 1 << REG_CLIP_FLAG : 0;
		p.sCycle = cycle - age;
		p.Cycle = 4;
		p.macflag = MacOf(cx->mac[mac]);
		p.statusflag = EntryStatus(cx, cx->mac[mac], cycle - age);
		p.clipflag = clip;
	}
	vu->fmacwritepos = vu->fmaccount & 3;

	std::memset(vu->ialu, 0, sizeof(vu->ialu));
	vu->ialureadpos = vu->ialucount = 0;
	for (s32 age = 2; age >= 0; --age)
		if (const u32 reg = key.rest >> (6 + 4 * age) & 15u)
			vu->ialu[vu->ialucount++] = {1 << reg, cycle - age, 4};
	vu->ialuwritepos = vu->ialucount & 3;

	const u32 q = key.rest >> 18 & 15u, p = key.rest >> 22 & 63u;
	vu->fdiv.enable = q != 0;
	vu->fdiv.sCycle = cycle;
	vu->fdiv.Cycle = q;
	vu->fdiv.statusflag = cx->diPend;
	vu->efu.enable = p != 0;
	vu->efu.sCycle = cycle;
	vu->efu.Cycle = p;

	const Writes t = ReadWrites(cx, static_cast<u32>(cycle));
	vu->VIBackupCycles = static_cast<u8>(4 - t.since);
	if (t.count)
	{
		for (u32 i = 0; i < std::size(vu->VIWrites); ++i)
			vu->VIWrites[i] = i < t.count ? VIWriteRec{t.w[i].old, t.w[i].reg, static_cast<u8>(t.w[i].cycle)} : VIWriteRec{};
		vu->VIRegNumber = t.w[0].reg;
		for (u32 i = 0; i < t.count; ++i)
			if (t.w[i].reg == t.w[0].reg && static_cast<u8>(t.w[0].cycle - t.w[i].cycle) <= 3)
				vu->VIOldValue = t.w[i].old;
	}
}

static void FinishProgram(Ctx* cx, VURegs* vu, const Key& key, u32 pc, u64 cycle)
{
	StepKick(vu, cycle);
	const u64 last = cycle;
	if (const u32 q = key.rest >> 18 & 15u)
	{
		vu->VI[REG_Q].UL = vu->fdiv.reg.UL;
		cx->diPub = (cx->diPub & 0xC00u) | cx->diPend;
		cycle = std::max(cycle, last + q);
	}
	if (const u32 p = key.rest >> 22 & 63u)
	{
		vu->VI[REG_P].UL = vu->efu.reg.UL;
		cycle = std::max(cycle, last + p);
	}
	vu->cycle = cycle;
	vu->VIBackupCycles = 0;
	const Vec& newest = NewestMac(cx, key);
	StoreVisible(cx, vu, newest, cx->clipLive, ~u64(0));
	vu->macflag = vu->VI[REG_MAC_FLAG].UL;
	vu->statusflag = CauseOf(newest) | 0xC0u | cx->uoLive | cx->diLive;
	vu->clipflag = cx->clipLive;
	vu->fdiv.enable = vu->efu.enable = 0;
	vu->fmaccount = vu->ialucount = 0;
	vu->branch = vu->ebit = 0;
	vu->VI[REG_TPC].UL = pc;
	vu1Thread.interpreterRunning = false;
	if (vu->xgkickenable)
		_vuXGKICKTransfer(0, true);
	if (!NW_HALF_RENDER_SHADOW_RUN())
		vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUEBit, std::memory_order_release);
	cx->exit = ExitDone;
}

static void Scan(const VURegs* vu, const u64 want[2], u64 clean[2])
{
	alignas(16) static constexpr u32 weights[4] = {1, 2, 4, 8};
	const uint32x4_t w = vld1q_u32(weights);
	const auto lanes = [&](const VECTOR& v) { return static_cast<u64>(vaddvq_u32(vandq_u32(CleanLanes(vld1q_u32(v.UL)), w))); };
	for (u32 half = 0; half < 2; ++half)
	{
		u64 found = 0;
		for (u64 left = want[half] & (half ? ~u64(0) : ~u64(15)); left;)
		{
			const u32 reg = static_cast<u32>(std::countr_zero(left)) / 4;
			found |= lanes(vu->VF[half * 16 + reg]) << (reg * 4);
			left &= ~(u64(15) << (reg * 4));
		}
		if (!half && (want[0] & 15))
		{
			const u64 a = lanes(vu->ACC);
			found |= (a == 15 ? CleanAcc : 0) | ((a & 7) == 7 ? CleanAcc3 : 0) | (IsClean(vu->VI[REG_Q].UL) ? CleanQ : 0) |
				(IsClean(vu->fdiv.reg.UL) ? CleanPendingQ : 0);
		}
		clean[half] = (clean[half] & ~want[half]) | (found & want[half]);
	}
}

static const Block** ExitLink(Ctx* cx, const EndRec* q, const Block* nb, u32& pc)
{
	JumpRec* const j = q->jump;
	if (!j)
	{
		pc = q->pc;
		return const_cast<const Block**>(&q->next);
	}
	if (j->old == RegisterJump)
	{
		pc = cx->jumpPC;
		return &j->taken;
	}
	if (nb == &s_stub[StubTaken] || (nb != &s_stub[StubFall] && nb->pc == j->pc))
	{
		pc = j->pc;
		return &j->taken;
	}
	pc = j->fallPC;
	return &j->fall;
}

static const u8* Enter(Ctx* cx, VURegs* vu, const EndRec* from, const Block* next, const Key& key, bool leave = false)
{
	const u64 cycle = static_cast<u64>(cx->limit - cx->left);
	if (next->bail || cx->left <= static_cast<s64>(next->len) || leave)
	{
		++g_stat[next->bail ? StBailCode : leave ? StBailClock : StBailBudget];
		Materialize(cx, vu, key, next->pc, cycle);
		cx->exit = ExitHandOver;
		return nullptr;
	}
	++g_stat[StEndMiss];
	u64 miss0 = next->need0 & ~cx->clean[0], miss1 = next->need1 & ~cx->clean[1];
	if (miss0 | miss1)
	{
		++g_stat[StProofScan];
		const u64 want[2] = {miss0, miss1};
		Scan(vu, want, cx->clean);
		miss0 = next->need0 & ~cx->clean[0];
		miss1 = next->need1 & ~cx->clean[1];
		if (from)
			NoteScan(from, want[0], want[1]);
		if (miss0 | miss1)
		{
			++g_stat[StProofMiss];
			NoteMiss(const_cast<Block*>(next), miss0, miss1);
			return SafeStream(const_cast<Block*>(next));
		}
	}
	return next->fast;
}

static const u8* Resolve(Ctx* cx, VURegs* vu, const EndRec* q, const Block* nb)
{
	if (nb->gen != cx->gen)
	{
		u32 pc;
		const Block** link = ExitLink(cx, q, nb, pc);
		const Key key = q->key;
		const u32 store = s_store;
		nb = Find(cx, pc, key);
		if (store != s_store)
			return Enter(cx, vu, nullptr, nb, key);
		*link = nb;
		if (q->jump && q->jump->old == RegisterJump)
			q->jump->pc = pc;
	}
	return Enter(cx, vu, q, nb, q->key);
}

static Key AfterStall(Ctx* cx, VURegs* vu, const Key& k, u32 s)
{
	Key n{};
	n.fmac = (k.fmac & 0x3ffffu) | (k.fmac & (u64(1) << 54));
	if (s == 2)
		n.fmac |= (k.fmac >> 55 & 1) << 57;
	n.rest = k.rest & ((u64(1) << 0) | (u64(1) << 3) | (u64(15) << 6) | (u64(15) << 28) | (u64(1) << 44) | StopsOnD | StopsOnT);
	for (s32 age = 2; age >= 1; --age)
	{
		if (k.rest >> age & 1)
			cx->mac[0] = cx->mac[3 - age];
		if (k.rest >> (3 + age) & 1)
			cx->clip[0] = cx->clip[3 - age];
	}
	if (s == 2 && (k.rest >> 32 & 15u))
	{
		n.rest |= (k.rest >> 32 & 15u) << 40;
		cx->hist[3] = cx->hist[1];
	}
	if (const u32 q = k.rest >> 18 & 15u)
	{
		if (q > s)
			n.rest |= u64(q - s) << 18;
		else
		{
			vu->VI[REG_Q].UL = vu->fdiv.reg.UL;
			cx->diPub = (cx->diPub & 0xC00u) | cx->diPend;
			cx->clean[0] = (cx->clean[0] & ~CleanQ) | (cx->clean[0] & CleanPendingQ ? CleanQ : 0);
		}
	}
	if (const u32 p = k.rest >> 22 & 63u)
	{
		if (p > s)
			n.rest |= u64(p - s) << 22;
		else
			vu->VI[REG_P].UL = vu->efu.reg.UL;
	}
	return n;
}

static const u8* RunKick(Ctx* cx, VURegs* vu, const EndRec* q, const Block* nb)
{
	++g_stat[StKicks];
	const u64 cycle = static_cast<u64>(cx->limit - cx->left);
	u32 stall = 0;
	StepKick(vu, cycle);
	if (vu->xgkickenable)
	{
		vu->cycle = cycle;
		vu->fmaccount = vu->ialucount = 0;
		vu->fdiv.enable = vu->efu.enable = 0;
		_vuXGKICKTransfer(0, true);
		stall = static_cast<u32>(vu->cycle - cycle);
	}
	const u32 addr = (At<u16>(vu, q->kickReg) & 0x3ffu) * 16;
	vu->xgkickenable = true;
	vu->xgkickaddr = addr;
	vu->xgkickdiff = 0x4000u - addr;
	vu->xgkicksizeremaining = 0;
	vu->xgkickendpacket = false;
	vu->xgkicklastcycle = cycle + stall;
	vu->xgkickcyclecount = 1;
	RefreshKickRange(cx, vu);
	if (!stall)
	{
		if (!nb)
		{
			FinishProgram(cx, vu, q->key, q->pc, cycle);
			return nullptr;
		}
		if (nb->gen == cx->gen && !((nb->need0 & ~cx->clean[0]) | (nb->need1 & ~cx->clean[1])) && cx->left > s64(nb->len))
			return nb->fast;
		return Resolve(cx, vu, q, nb);
	}
	++g_stat[StKickStalls];
	cx->left -= stall;
	for (u32 i = 0; i < cx->events; ++i)
		if (cx->event[i].visible == cycle + 4)
			cx->event[i].visible += stall;
	const Key key = AfterStall(cx, vu, q->key, stall);
	if (!nb)
	{
		FinishProgram(cx, vu, key, q->pc, static_cast<u64>(cx->limit - cx->left));
		return nullptr;
	}
	u32 pc;
	ExitLink(cx, q, nb, pc);
	const Block* next = q->stallNext;
	const u32 aliased = AliasedWrites(cx, cycle, stall);
	cx->stall[cx->stalls++ % std::size(cx->stall)] = {static_cast<u32>(cycle), stall};
	if (!next || next->gen != cx->gen || next->pc != pc || !(next->key == key))
	{
		const u32 store = s_store;
		next = Find(cx, pc, key);
		if (store != s_store)
			q = nullptr;
		else
			const_cast<EndRec*>(q)->stallNext = next;
	}
	return Enter(cx, vu, q, next, key, aliased && (aliased & AsksHistory(pc)));
}
