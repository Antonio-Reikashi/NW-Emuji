// SPDX-License-Identifier: GPL-3.0+
#if !defined(__clang__) || !__has_attribute(musttail)
#error "NW_NOJIT_IOP_CHAIN requires clang::musttail"
#endif
#include "IopMem.h"
#include "IopBios.h"
#include "common/ARCADE.h"
#include <cstdlib>
#include <string>

namespace NWIOPChain
{
struct Record;
struct Block;
enum Status : u32
{
	Mid,
	Head,
	SliceDone,
	RunEnded,
};
struct Context
{
	u64 cycle0;
	const Record* exit;
	u8* ram;
	u64* last;
	u32 ramMask, codeLo, codeBytes, status;
};
using Handler = void (*)(const Record*, Context*);
struct Successor
{
	const Block* block;
	u32 pc;
};
struct Record
{
	Handler run;
	u32 raw, pc;
	s32 imm;
	u8 rs, rt, rd, sa;
	u32 index;
	u32 target;
	const Record* delay;
	mutable Successor next;
};
static constexpr u32 kWords = 32, kBranches = 8, kMaxRecords = kWords + 1 + 2 * kBranches;
static constexpr u32 kBlocks = 8192, kSlots = 16384, kRecords = 1u << 16;
struct Block
{
	u32 pc, count;
	u64 verified;
	u32 codeLo;
	const u8* source;
	Record* records;
	bool idle;
	u32 code[kWords];
};
struct Cache
{
	Block* slots[kSlots];
	u32 blocks, records, flushes;
	u8 codePages[(8u << 20) >> 12];
	Block block[kBlocks];
	Record record[kRecords];
};
static Cache* s_cache;
static u64 s_epoch;

static void Reset()
{
	std::free(s_cache);
	s_cache = nullptr;
}

static void Flush()
{
	std::memset(s_cache->slots, 0, sizeof(s_cache->slots));
	std::memset(s_cache->codePages, 0, sizeof(s_cache->codePages));
	s_cache->blocks = s_cache->records = 0;
	++s_cache->flushes;
	++s_epoch;
}

static __fi u32 Slot(u32 pc)
{
	return ((pc >> 2) * 0x9E3779B1u) >> 18;
}

static __fi void Publish(const Record* r, const Context* c)
{
	psxRegs.code = r->raw;
	psxRegs.pc = r->pc + 4;
	psxRegs.cycle = c->cycle0 + r->index + 1;
}

#define NW_IOPC_NEXT() do { ++r; [[clang::musttail]] return r->run(r, c); } while (0)

static void Nop(const Record* r, Context* c)
{
	NW_IOPC_NEXT();
}

static void DelayReturn(const Record*, Context*) {}

static __fi bool AdmitBlock();
static __fi void Enter(Context* c, const Block* b);
static __fi const Block* Hit(const Record* x, u32 pc);

static void End(const Record* r, Context* c)
{
	psxRegs.code = r->raw;
	psxRegs.pc = r->pc;
	psxRegs.cycle = c->cycle0 + r->index;
	c->exit = r;
	const Block* nb = Hit(r, r->pc);
	if (!nb)
		return;
	Enter(c, nb);
	[[clang::musttail]] return nb->records->run(nb->records, c);
}

static void Generic(const Record* r, Context* c)
{
	Publish(r, c);
	c->exit = nullptr;
	++s_epoch;
	psxBSC[r->raw >> 26]();
}

template <u32 op>
static void Pure(const Record* r, Context* c)
{
	const u32 s = psxRegs.GPR.r[r->rs], t = psxRegs.GPR.r[r->rt];
	u32 value = 0;
	if constexpr (op == 8 || op == 9) value = s + r->imm;
	if constexpr (op == 10) value = static_cast<s32>(s) < r->imm;
	if constexpr (op == 11) value = s < static_cast<u32>(r->imm);
	if constexpr (op == 12) value = s & static_cast<u32>(r->imm);
	if constexpr (op == 13) value = s | static_cast<u32>(r->imm);
	if constexpr (op == 14) value = s ^ static_cast<u32>(r->imm);
	if constexpr (op == 15) value = r->raw << 16;
	if constexpr (op == 64) value = t << r->sa;
	if constexpr (op == 66) value = t >> r->sa;
	if constexpr (op == 67) value = static_cast<s32>(t) >> r->sa;
	if constexpr (op == 68) value = t << (s & 31);
	if constexpr (op == 70) value = t >> (s & 31);
	if constexpr (op == 71) value = static_cast<s32>(t) >> (s & 31);
	if constexpr (op == 80) value = psxRegs.GPR.n.hi;
	if constexpr (op == 82) value = psxRegs.GPR.n.lo;
	if constexpr (op == 81) psxRegs.GPR.n.hi = s;
	if constexpr (op == 83) psxRegs.GPR.n.lo = s;
	if constexpr (op == 88)
	{
		const u64 res = static_cast<u64>(static_cast<s64>(static_cast<s32>(s)) * static_cast<s64>(static_cast<s32>(t)));
		psxRegs.GPR.n.lo = static_cast<u32>(res);
		psxRegs.GPR.n.hi = static_cast<u32>(res >> 32);
	}
	if constexpr (op == 89)
	{
		const u64 res = static_cast<u64>(s) * static_cast<u64>(t);
		psxRegs.GPR.n.lo = static_cast<u32>(res);
		psxRegs.GPR.n.hi = static_cast<u32>(res >> 32);
	}
	if constexpr (op == 90)
	{
		if (t == 0)
		{
			psxRegs.GPR.n.lo = static_cast<s32>(s) < 0 ? 1 : 0xFFFFFFFFu;
			psxRegs.GPR.n.hi = s;
		}
		else if (s == 0x80000000u && t == 0xFFFFFFFFu)
		{
			psxRegs.GPR.n.lo = 0x80000000u;
			psxRegs.GPR.n.hi = 0;
		}
		else
		{
			psxRegs.GPR.n.lo = static_cast<s32>(s) / static_cast<s32>(t);
			psxRegs.GPR.n.hi = static_cast<s32>(s) % static_cast<s32>(t);
		}
	}
	if constexpr (op == 91)
	{
		if (t == 0)
		{
			psxRegs.GPR.n.lo = 0xFFFFFFFFu;
			psxRegs.GPR.n.hi = s;
		}
		else
		{
			psxRegs.GPR.n.lo = s / t;
			psxRegs.GPR.n.hi = s % t;
		}
	}
	if constexpr (op == 96 || op == 97) value = s + t;
	if constexpr (op == 98 || op == 99) value = s - t;
	if constexpr (op == 100) value = s & t;
	if constexpr (op == 101) value = s | t;
	if constexpr (op == 102) value = s ^ t;
	if constexpr (op == 103) value = ~(s | t);
	if constexpr (op == 106) value = static_cast<s32>(s) < static_cast<s32>(t);
	if constexpr (op == 107) value = s < t;
	if constexpr (op != 81 && op != 83 && (op < 88 || op > 91))
		psxRegs.GPR.r[r->rd] = value;
	NW_IOPC_NEXT();
}

template <u32 bytes>
static __fi bool Direct(u32 address)
{
	return !(address & (0x1f800000u | (bytes - 1)));
}

template <u32 op>
static void Load(const Record* r, Context* c)
{
	constexpr u32 bytes = (op == 32 || op == 36) ? 1 : (op == 33 || op == 37) ? 2 : 4;
	const u32 address = psxRegs.GPR.r[r->rs] + r->imm;
	if (!Direct<bytes>(address)) [[unlikely]]
	{
		[[clang::musttail]] return Generic(r, c);
	}
	const u8* p = c->ram + (address & c->ramMask);
	u32 value;
	if constexpr (op == 32) value = static_cast<s8>(*p);
	if constexpr (op == 36) value = *p;
	if constexpr (op == 33) value = static_cast<s16>(*reinterpret_cast<const u16*>(p));
	if constexpr (op == 37) value = *reinterpret_cast<const u16*>(p);
	if constexpr (op == 35) value = *reinterpret_cast<const u32*>(p);
	if (r->rt)
		psxRegs.GPR.r[r->rt] = value;
	NW_IOPC_NEXT();
}

template <u32 op>
static void Store(const Record* r, Context* c)
{
	constexpr u32 bytes = op == 40 ? 1 : op == 41 ? 2 : 4;
	const u32 address = psxRegs.GPR.r[r->rs] + r->imm;
	if (!Direct<bytes>(address)) [[unlikely]]
	{
		[[clang::musttail]] return Generic(r, c);
	}
	const u32 ram = address & c->ramMask;
	u8* p = c->ram + ram;
	const u32 value = psxRegs.GPR.r[r->rt];
	if constexpr (bytes == 1) *p = static_cast<u8>(value);
	if constexpr (bytes == 2) *reinterpret_cast<u16*>(p) = static_cast<u16>(value);
	if constexpr (bytes == 4) *reinterpret_cast<u32*>(p) = value;
	NWCodeGeneration::WriteIOP((address & 0x1fffffffu) & ~3u, 4);
	if (s_cache->codePages[ram >> 12]) [[unlikely]]
	{
		++s_epoch;
		if (ram - c->codeLo < c->codeBytes)
		{
			Publish(r, c);
			c->exit = nullptr;
			return;
		}
	}
	NW_IOPC_NEXT();
}

static __fi void EventTest()
{
	bool due = static_cast<int>(psxRegs.cycle - psxNextStartCounter) >= psxNextDeltaCounter;
	for (u32 pending = psxRegs.interrupt; pending && !due; pending &= pending - 1)
	{
		const u32 n = static_cast<u32>(__builtin_ctz(pending));
		due = static_cast<int>(psxRegs.cycle - psxRegs.sCycle[n]) >= psxRegs.eCycle[n];
	}
	if (due) [[unlikely]]
		++s_epoch;
	nwIopEventTestAtBoundary();
}

static __fi bool AdmitBlock()
{
	return !(psxRegs.CP0.n.Status & 0x10000) && !(psxHu32(HW_ICFG) & 8);
}

static __fi void Enter(Context* c, const Block* b)
{
	c->cycle0 = psxRegs.cycle;
	c->exit = nullptr;
	c->codeLo = b->codeLo;
	c->codeBytes = b->count * 4;
	c->status = Mid;
}

static __fi const Block* Hit(const Record* x, u32 pc)
{
	const Block* nb = x->next.block;
	return nb && x->next.pc == pc && nb->pc == pc && nb->count && nb->verified == s_epoch ? nb : nullptr;
}

static __fi void IdleSkip(const Context* c)
{
#if defined(NW_NOJIT_IOP_IDLE_SKIP) && NW_NOJIT_IOP_IDLE_SKIP
	const u32 pc = psxRegs.pc;
	if (psxRegs.code != 0 || (pc & 3) || pc == 0 || pc > 0x1ffff8u)
		return;
	u32 words[2];
	std::memcpy(words, c->ram + pc, sizeof(words));
	if (words[1] != 0 || (words[0] != 0x1000ffffu && words[0] != (0x08000000u | (pc >> 2))))
		return;
	const u64 before = psxRegs.cycle;
	nwTryIOPIdleSkip();
	if (psxRegs.cycle != before)
		++s_epoch;
#endif
}

static __fi const Block* TakenTail(const Record* r, Context* c)
{
	if (psxHu32(HW_ICFG) & 8)
	{
		c->status = RunEnded;
		return nullptr;
	}
	psxRegs.iopCycleEE -= (psxRegs.cycle - *c->last) * 8;
	IdleSkip(c);
	if (psxRegs.iopCycleEE <= 0 || (*c->last = psxRegs.cycle, !AdmitBlock()))
	{
		c->status = SliceDone;
		return nullptr;
	}
	branch2 = 0;
#if defined(NW_NOJIT_IOP_IDLE_FUSED) && NW_NOJIT_IOP_IDLE_FUSED
	s_nw_idle_words_pc = ~0u;
#endif
	c->status = Head;
	const Block* nb = Hit(r, psxRegs.pc);
#if defined(NW_NOJIT_IOP_IDLE_FAST) && NW_NOJIT_IOP_IDLE_FAST
	if (nb && nb->idle)
		return nullptr;
#endif
	if (nb)
		Enter(c, nb);
	return nb;
}

enum class Kind : u32 { J, Jal, Jr, Jalr, Eq, Ne, Lez, Gtz, Ltz, Gez, Ltzal, Gezal };

static constexpr bool Unconditional(Kind k)
{
	return k == Kind::J || k == Kind::Jal || k == Kind::Jr || k == Kind::Jalr;
}

template <Kind k, bool DelayNop>
static __noinline void Taken(const Record* r, Context* c)
{
	u32 target = r->target;
	if constexpr (k == Kind::Jr) target = psxRegs.GPR.r[r->rs];
	if constexpr (k == Kind::Jalr)
	{
		target = psxRegs.GPR.r[r->rs];
		if (r->rd)
			psxRegs.GPR.r[r->rd] = r->pc + 8;
	}
	if constexpr (k == Kind::Jal)
		psxRegs.GPR.n.ra = r->pc + 8;
	if constexpr (k == Kind::Jr || k == Kind::Jalr)
		nwIopBranchHooks(target);
	branch2 = iopIsDelaySlot = true;
	branchPC = target;
	const Record* d = r->delay;
	psxRegs.code = d->raw;
	psxRegs.pc = d->pc + 4;
	psxRegs.cycle = c->cycle0 + d->index + 1;
	if constexpr (!DelayNop)
		d->run(d, c);
	iopIsDelaySlot = false;
	psxRegs.pc = branchPC;
	EventTest();
	c->exit = r;
	const Block* nb = TakenTail(r, c);
	if (!nb)
		return;
	[[clang::musttail]] return nb->records->run(nb->records, c);
}

template <Kind k, bool DelayNop>
static void Branch(const Record* r, Context* c)
{
	if constexpr (k == Kind::Ltzal || k == Kind::Gezal)
		psxRegs.GPR.n.ra = r->pc + 8;
	bool taken = false;
	if constexpr (k == Kind::Eq) taken = static_cast<s32>(psxRegs.GPR.r[r->rs]) == static_cast<s32>(psxRegs.GPR.r[r->rt]);
	if constexpr (k == Kind::Ne) taken = static_cast<s32>(psxRegs.GPR.r[r->rs]) != static_cast<s32>(psxRegs.GPR.r[r->rt]);
	if constexpr (k == Kind::Lez) taken = static_cast<s32>(psxRegs.GPR.r[r->rs]) <= 0;
	if constexpr (k == Kind::Gtz) taken = static_cast<s32>(psxRegs.GPR.r[r->rs]) > 0;
	if constexpr (k == Kind::Ltz || k == Kind::Ltzal) taken = static_cast<s32>(psxRegs.GPR.r[r->rs]) < 0;
	if constexpr (k == Kind::Gez || k == Kind::Gezal) taken = static_cast<s32>(psxRegs.GPR.r[r->rs]) >= 0;
	if (taken)
	{
		[[clang::musttail]] return Taken<k, DelayNop>(r, c);
	}
	NW_IOPC_NEXT();
}
#undef NW_IOPC_NEXT

#if !defined(NW_HLE_TRACE) || !NW_HLE_TRACE
struct ImportMemo
{
	u32 pc, table;
	u64 name, epoch;
	u16 index;
	bool plain;
};
static ImportMemo s_imports[256];

static __noinline bool ImportCheck(const Record* r, const Context* c)
{
	ImportMemo& m = s_imports[(r->pc >> 3) & 255];
	const u32 pc = r->pc, entry = pc + 4, physical = entry & 0x1fffffffu;
	if (physical < 0x2018 || physical >= 0x800000u)
		return false;
	const auto word = [c](u32 a) {
		u32 w;
		std::memcpy(&w, c->ram + ((a & 0x1fffffffu) & c->ramMask), 4);
		return w;
	};
	const auto byte = [c](u32 a) { return c->ram[(a & 0x1fffffffu) & c->ramMask]; };
	u32 table = 0;
	for (u32 i = entry - 0x18; entry - i < 0x2000; i -= 4)
	{
		if (word(i) == 0x41e00000u)
		{
			table = i;
			break;
		}
	}
	u64 name = 0;
	for (u32 k = 0; table && k < 8; ++k)
		name |= static_cast<u64>(byte(table + 12 + k)) << (8 * k);
	const u16 index = static_cast<u16>(r->delay->raw);
	if (!(m.pc == pc && m.table == table && m.name == name && m.index == index))
	{
		bool plain = true;
		if (table)
		{
			std::string libname;
			for (u32 k = 0; k < 8 && (name >> (8 * k)) & 0xff; ++k)
				libname.push_back(static_cast<char>((name >> (8 * k)) & 0xff));
			plain = !R3000A::irxImportHLE(libname, index) && !R3000A::irxImportDebug(libname, index);
		}
		m = {pc, table, name, 0, index, plain};
	}
	const u32 low = ((table ? table : entry - 0x1ffcu) & 0x1fffffffu) & c->ramMask;
	const u32 high = physical & c->ramMask;
	for (u32 page = low >> 12; page <= (high >> 12); ++page)
		s_cache->codePages[page] = 1;
	m.epoch = s_epoch;
	return m.plain;
}

static void ImportJ(const Record* r, Context* c)
{
	const ImportMemo& m = s_imports[(r->pc >> 3) & 255];
	if (m.pc == r->pc && m.epoch == s_epoch ? m.plain : ImportCheck(r, c))
	{
		[[clang::musttail]] return Taken<Kind::J, false>(r, c);
	}
	[[clang::musttail]] return Generic(r, c);
}
#endif

static __fi bool IsBranch(u32 raw)
{
	const u32 op = raw >> 26;
	if (op >= 2 && op <= 7) return true;
	if (op == 1) return true;
	return op == 0 && ((raw & 63) == 8 || (raw & 63) == 9);
}

static Handler Decode(u32 raw)
{
	if (raw == 0)
		return Nop;
	const u32 op = raw >> 26, rt = (raw >> 16) & 31, rd = (raw >> 11) & 31;
	switch (op)
	{
#define NW_IOPC_I(n) case n: return rt ? Pure<n> : Nop
		NW_IOPC_I(8); NW_IOPC_I(9); NW_IOPC_I(10); NW_IOPC_I(11);
		NW_IOPC_I(12); NW_IOPC_I(13); NW_IOPC_I(14); NW_IOPC_I(15);
#undef NW_IOPC_I
		case 32: return Load<32>;
		case 33: return Load<33>;
		case 35: return Load<35>;
		case 36: return Load<36>;
		case 37: return Load<37>;
		case 40: return Store<40>;
		case 41: return Store<41>;
		case 43: return Store<43>;
		case 0:
			switch (raw & 63)
			{
#define NW_IOPC_R(n) case n: return rd ? Pure<64 + n> : Nop
				NW_IOPC_R(0); NW_IOPC_R(2); NW_IOPC_R(3); NW_IOPC_R(4); NW_IOPC_R(6); NW_IOPC_R(7);
				NW_IOPC_R(16); NW_IOPC_R(18);
				NW_IOPC_R(32); NW_IOPC_R(33); NW_IOPC_R(34); NW_IOPC_R(35);
				NW_IOPC_R(36); NW_IOPC_R(37); NW_IOPC_R(38); NW_IOPC_R(39);
				NW_IOPC_R(42); NW_IOPC_R(43);
#undef NW_IOPC_R
				case 17: return Pure<81>;
				case 19: return Pure<83>;
				case 24: return Pure<88>;
				case 25: return Pure<89>;
				case 26: return Pure<90>;
				case 27: return Pure<91>;
			}
			break;
	}
	return Generic;
}

template <Kind k>
static Handler BranchHandler(bool delayNop)
{
	if constexpr (Unconditional(k))
		return delayNop ? Taken<k, true> : Taken<k, false>;
	else
		return delayNop ? Branch<k, true> : Branch<k, false>;
}

static Handler BranchRecord(u32 raw, u32 pc, u32 delayRaw, u32& target, bool& unconditional)
{
	const u32 op = raw >> 26;
	const u32 next = pc + 4;
	unconditional = false;
	target = static_cast<u32>(static_cast<s32>(static_cast<s16>(raw)) * 4) + next;
	const bool nop = delayRaw == 0;
	Handler h = nullptr;
	switch (op)
	{
		case 0:
			unconditional = true;
			target = 0;
			return (raw & 63) == 8 ? BranchHandler<Kind::Jr>(nop) : BranchHandler<Kind::Jalr>(nop);
		case 1:
			switch ((raw >> 16) & 31)
			{
				case 0: h = BranchHandler<Kind::Ltz>(nop); break;
				case 1: h = BranchHandler<Kind::Gez>(nop); break;
				case 16: h = BranchHandler<Kind::Ltzal>(nop); break;
				case 17: h = BranchHandler<Kind::Gezal>(nop); break;
				default: return nullptr;
			}
			break;
		case 2:
		case 3:
			unconditional = true;
			target = ((raw & 0x03ffffffu) << 2) + (next & 0xf0000000u);
			if (op == 2 && (delayRaw >> 16) == 0x2400)
#if !defined(NW_HLE_TRACE) || !NW_HLE_TRACE
				h = ImportJ;
#else
				return nullptr;
#endif
			else
				h = op == 2 ? BranchHandler<Kind::J>(nop) : BranchHandler<Kind::Jal>(nop);
			break;
		case 4: h = BranchHandler<Kind::Eq>(nop); break;
		case 5: h = BranchHandler<Kind::Ne>(nop); break;
		case 6: h = BranchHandler<Kind::Lez>(nop); break;
		case 7: h = BranchHandler<Kind::Gtz>(nop); break;
	}
	if (target == 0 || target == 0x890 || target == 0xbfc4a000u)
		return nullptr;
	return h;
}

static __fi void Fill(Record& r, Handler run, u32 raw, u32 pc, u32 index)
{
	const u32 op = raw >> 26;
	r = {};
	r.run = run;
	r.raw = raw;
	r.pc = pc;
	r.imm = (op >= 12 && op <= 14) ? static_cast<s32>(raw & 0xffff) : static_cast<s16>(raw);
	r.rs = static_cast<u8>((raw >> 21) & 31);
	r.rt = static_cast<u8>((raw >> 16) & 31);
	r.rd = static_cast<u8>((raw >> (op >= 8 && op <= 15 ? 16 : 11)) & 31);
	r.sa = static_cast<u8>((raw >> 6) & 31);
	r.index = index;
}

static const Block* Build(Block* existing, u32 pc, const u8* source)
{
	Cache& cache = *s_cache;
	if (cache.records + kMaxRecords > kRecords || (!existing && cache.blocks == kBlocks))
	{
		Flush();
		existing = nullptr;
	}
	Block& b = existing ? *existing : cache.block[cache.blocks];
	Record* records = &cache.record[cache.records];
	Record copies[2 * kBranches];
	u32 owners[kBranches];
	b.count = 0;
	const u32 capacity = std::min<u32>(kWords, (4096 - (pc & 4095)) / 4);
	u32 n = 0, branches = 0;
	bool open = true;
	while (n < capacity)
	{
		const u32 rpc = pc + n * 4;
		if (rpc == 0x1630)
			break;
		u32 raw;
		std::memcpy(&raw, source + n * 4, 4);
		b.code[n] = raw;
		if (!IsBranch(raw))
		{
			const Handler h = Decode(raw);
			Fill(records[n], h, raw, rpc, n);
			++n;
			if (h == Generic)
				break;
			continue;
		}
		u32 delayRaw = 0, target = 0;
		bool unconditional = false;
		Handler h = nullptr;
		const bool delayFits = n + 1 < capacity && rpc + 4 != 0x1630;
		if (delayFits)
		{
			std::memcpy(&delayRaw, source + (n + 1) * 4, 4);
			if (!IsBranch(delayRaw))
				h = BranchRecord(raw, rpc, delayRaw, target, unconditional);
			if (h && !unconditional && branches == kBranches)
				break;
		}
		if (!h)
		{
			if (!delayFits && n)
				break;
			Fill(records[n], Generic, raw, rpc, n);
			++n;
			break;
		}
		const Handler delay = Decode(delayRaw);
		Fill(records[n], h, raw, rpc, n);
		records[n].target = target;
		b.code[n + 1] = delayRaw;
		Fill(records[n + 1], delay, delayRaw, rpc + 4, n + 1);
		if (unconditional)
		{
			records[n].delay = &records[n + 1];
			n += 2;
			Fill(records[n], DelayReturn, 0, pc + n * 4, n);
			open = false;
			break;
		}
		Fill(copies[2 * branches], delay, delayRaw, rpc + 4, n + 1);
		Fill(copies[2 * branches + 1], DelayReturn, 0, rpc + 8, n + 2);
		owners[branches++] = n;
		n += 2;
		if (delay == Generic)
			break;
	}
	if (!n)
		return nullptr;
	if (open)
		Fill(records[n], End, b.code[n - 1], pc + n * 4, n);
	for (u32 i = 0; i < branches; ++i)
	{
		Record* copy = &records[n + 1 + 2 * i];
		copy[0] = copies[2 * i];
		copy[1] = copies[2 * i + 1];
		records[owners[i]].delay = copy;
	}
	cache.records += n + 1 + 2 * branches;
	if (!existing)
	{
		++cache.blocks;
		u32 h = Slot(pc);
		while (cache.slots[h])
			h = (h + 1) & (kSlots - 1);
		cache.slots[h] = &b;
	}
	b.pc = pc;
	b.source = source;
	b.records = records;
	b.verified = s_epoch;
	b.codeLo = (pc & 0x1fffffffu) & (Ps2MemSize::ExposedIopRam - 1);
	cache.codePages[((pc & 0x1fffffffu) & (Ps2MemSize::ExposedIopRam - 1)) >> 12] = 1;
	b.idle = b.code[0] == 0x1000ffffu || b.code[0] == (0x08000000u | ((pc >> 2) & 0x03ffffffu));
	b.count = n;
	return &b;
}

static __fi bool Same(const Block& b)
{
	if (b.verified == s_epoch)
		return true;
	const u8* s = b.source;
	const u8* k = reinterpret_cast<const u8*>(b.code);
	const u32 bytes = b.count * 4;
	u64 diff = 0;
	u32 i = 0;
	for (; i + 8 <= bytes; i += 8)
	{
		u64 x, y;
		std::memcpy(&x, s + i, 8);
		std::memcpy(&y, k + i, 8);
		diff |= x ^ y;
	}
	if (i < bytes)
	{
		u32 x, y;
		std::memcpy(&x, s + i, 4);
		std::memcpy(&y, k + i, 4);
		diff |= x ^ y;
	}
	if (diff)
		return false;
	const_cast<Block&>(b).verified = s_epoch;
	return true;
}

static __fi const u8* Source(u32 pc)
{
	const u32 physical = pc & 0x1fffffffu;
	if ((pc & 3) || physical >= 0x800000u || pc == 0x1630)
		return nullptr;
	const u8* page = reinterpret_cast<const u8*>(psxMemRLUT[physical >> 16]);
	return page ? page + (physical & 0xffffu) : nullptr;
}

static const Block* Lookup(u32 pc)
{
	const u8* source = Source(pc);
	if (!source)
		return nullptr;
	for (u32 h = Slot(pc);; h = (h + 1) & (kSlots - 1))
	{
		Block* b = s_cache->slots[h];
		if (!b)
			return Build(nullptr, pc, source);
		if (b->pc == pc)
			return b->count && b->source == source && Same(*b) ? b : Build(b, pc, source);
	}
}

static __fi const Block* Next(const Context& c, u32 pc)
{
	const Record* x = c.exit;
	if (x)
	{
		const Block* nb = x->next.block;
		if (nb && x->next.pc == pc && nb->pc == pc && nb->count && Same(*nb))
			return nb;
	}
	const u32 flushes = s_cache->flushes;
	const Block* nb = Lookup(pc);
	if (x && flushes == s_cache->flushes)
		x->next = {nb, pc};
	return nb;
}

static bool Run(u64& lastIOPCycle)
{
#if defined(PCSX2_DEVBUILD) || defined(EXTRA_DEBUG)
	return false;
#else
	if (IopThread::GetMode() != IopThreadMode::Off || psxCpu != &psxInt || !psxMemRLUT || !psxMemWLUT ||
		EmuConfig.Trace.Enabled || Arcade::IsActive() || !AdmitBlock())
		return false;
	if (!s_cache) [[unlikely]]
	{
		s_cache = static_cast<Cache*>(std::calloc(1, sizeof(Cache)));
		if (!s_cache)
			return false;
	}
	++s_epoch;
	const Block* b = Lookup(psxRegs.pc);
	if (!b)
		return false;
	Context c;
	c.ram = iopMem->Main;
	c.ramMask = Ps2MemSize::ExposedIopRam - 1;
	c.last = &lastIOPCycle;
	for (;;)
	{
		if (b)
		{
			Enter(&c, b);
			b->records->run(b->records, &c);
		}
		else
		{
			c.exit = nullptr;
			c.status = Mid;
			++s_epoch;
			execI();
		}
		if (c.status == RunEnded)
			return false;
		if (c.status == SliceDone)
			return true;
		if (c.status == Mid)
		{
			if (!branch2)
			{
				b = AdmitBlock() ? Next(c, psxRegs.pc) : nullptr;
				continue;
			}
			if (psxHu32(HW_ICFG) & 8)
				return false;
			psxRegs.iopCycleEE -= (psxRegs.cycle - lastIOPCycle) * 8;
			IdleSkip(&c);
			if (psxRegs.iopCycleEE <= 0)
				return true;
			lastIOPCycle = psxRegs.cycle;
			if (!AdmitBlock())
				return true;
			branch2 = 0;
#if defined(NW_NOJIT_IOP_IDLE_FUSED) && NW_NOJIT_IOP_IDLE_FUSED
			s_nw_idle_words_pc = ~0u;
#endif
		}
		b = Next(c, psxRegs.pc);
		if (!b)
			return true;
#if defined(NW_NOJIT_IOP_IDLE_FAST) && NW_NOJIT_IOP_IDLE_FAST
		if (b->idle)
			return true;
#endif
	}
#endif
}
}
