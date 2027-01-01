
#include "Common/precompiled.h"
#include "Cafe/HW/Espresso/Interpreter/PPCInterpreterInternal.h"
#include "Cafe/HW/Espresso/Interpreter/PPCInterpreterHelper.h"
#include <sys/mman.h>
#include <mach/mach.h>

#ifdef NWCI_NOCOUNT
#define NWCI_COUNT(x)
#else
#define NWCI_COUNT(x) x
#endif

#ifndef NWCI_MUTATIONS
#define NWCI_MUTATIONS 0
#endif
#ifndef NWCI_PROFILE
#define NWCI_PROFILE 0
#endif
#if NWCI_PROFILE
#define NWCI_PROF_EXEC(b) ((b)->execs++)
#else
#define NWCI_PROF_EXEC(b) ((void)0)
#endif

extern bool g_nwHleChain;
extern bool g_nwSideExits;
extern bool g_nwSuperInstr;
extern bool g_nwFusedRecords;
extern uint32 g_nwFusedTable;
extern std::atomic<uint32> g_nwDCFlushGeneration;
void LatteBufferCache_notifyDCFlush(MPTR address, uint32 size);
extern bool g_nwHleInline;
bool NWLab_HleInlineable(uint32 id);

namespace NWCI_NS
{
	int g_mutation = 0;
#if NWCI_MUTATIONS
#define MUT(n) (g_mutation == (n))
#else
#define MUT(n) false
#endif

	struct Rec;
	struct Block;
	using Handler = void (*)(Rec* r, PPCInterpreter_t* h, uint8* mem);

	struct Rec
	{
		Handler fn;
		uint16 d, a, b, c;
		uint32 imm;
		uint32 pc;
#if NWCI_PROFILE
		uint32 raw;
#endif
		void* p0;
		void* p1;
	};
	static_assert(offsetof(Rec, fn) == 0);
	static_assert(sizeof(Rec) == (NWCI_PROFILE ? 48 : 40));

	static_assert(sizeof(PPCInterpreter_t) <= UINT16_MAX);
	constexpr uint16 GprOffset(uint32 i) { return offsetof(PPCInterpreter_t, gpr) + i * sizeof(uint32); }
	constexpr uint16 FprOffset(uint32 i) { return offsetof(PPCInterpreter_t, fpr) + i * sizeof(FPR_t); }
	constexpr uint16 CrOffset(uint32 i)  { return offsetof(PPCInterpreter_t, cr) + i; }
	constexpr uint16 GqrOffset(uint32 i) { return offsetof(PPCInterpreter_t, spr.UGQR) + i * sizeof(uint32); }
	static_assert(CrOffset(0) % 4 == 0);

	template<typename T>
	static inline T& Reg(PPCInterpreter_t* h, uint16 offset)
	{
		return *reinterpret_cast<T*>(reinterpret_cast<uint8*>(h) + offset);
	}

	static_assert(GprOffset(0) != 0);
	constexpr uint16 BaseOffset(uint32 a) { return a ? GprOffset(a) : 0; }

	struct Block
	{
		uint32 start;
		uint32 end;
		uint32 count;
		uint32 recCount;
		uint32 dead;
		uint64 execs;
		Rec recs[1];
	};

#define HANDLER(name) static void name(Rec* r, PPCInterpreter_t* h, uint8* mem)
#define NEXT() [[clang::musttail]] return r[1].fn(r + 1, h, mem)
#define BODY(name) static inline __attribute__((always_inline)) void name##_b(Rec* r, PPCInterpreter_t* h, uint8* mem)

	template<Handler B>
	HANDLER(Single)
	{
		B(r, h, mem);
		NEXT();
	}

	template<Handler... Bs>
	HANDLER(Fused)
	{
		if (MUT(24))
		{
			const Handler bs[] = {Bs...};
			for (size_t k = 0; k + 1 < sizeof...(Bs); k++)
				bs[k](r + k, h, mem);
			r += sizeof...(Bs);
			[[clang::musttail]] return r->fn(r, h, mem);
		}
		((Bs(r, h, mem), r++), ...);
		[[clang::musttail]] return r->fn(r, h, mem);
	}

	template<Handler X, Handler... Bs>
	HANDLER(FusedExit)
	{
		((Bs(r, h, mem), r++), ...);
		[[clang::musttail]] return X(r, h, mem);
	}
#define GPR(i) Reg<uint32>(h, i)
#define F(i) Reg<FPR_t>(h, i)
#define CR(i) Reg<uint8>(h, i)

	static inline uint32 ld32(uint8* mem, uint32 ea) { uint32 v; memcpy(&v, mem + ea, 4); return __builtin_bswap32(v); }
	static inline uint16 ld16(uint8* mem, uint32 ea) { uint16 v; memcpy(&v, mem + ea, 2); return __builtin_bswap16(v); }
	static inline uint64 ld64(uint8* mem, uint32 ea) { uint64 v; memcpy(&v, mem + ea, 8); return __builtin_bswap64(v); }
	static inline void st32(uint8* mem, uint32 ea, uint32 v) { v = __builtin_bswap32(v); memcpy(mem + ea, &v, 4); }
	static inline void st16(uint8* mem, uint32 ea, uint16 v) { v = __builtin_bswap16(v); memcpy(mem + ea, &v, 2); }
	static inline void st64(uint8* mem, uint32 ea, uint64 v) { v = __builtin_bswap64(v); memcpy(mem + ea, &v, 8); }

	static inline void setCrField(PPCInterpreter_t* h, uint16 offset, uint32 lt, uint32 gt, uint32 eq)
	{
		uint32 w = lt | (gt << 8) | (eq << 16) | ((uint32)h->xer_so << 24);
		memcpy(&CR(offset), &w, 4);
	}

	static inline void setCr0(PPCInterpreter_t* h, uint32 v)
	{
		uint32 lt = v >> 31;
		uint32 eq = v == 0;
		setCrField(h, CrOffset(0), lt, (lt | eq) ^ 1, eq);
	}

	static inline uint32 carry3(uint32 a, uint32 b, uint32 c)
	{
		return (uint32)(((uint64)a + b + c) >> 32);
	}

	constexpr uint32 kPageShift = 16;
	constexpr uint32 kPageEntries = 1u << (kPageShift - 2);
	std::atomic<Block**> s_pages[1u << (32 - kPageShift)];
	std::mutex s_lock;
	std::vector<Block*> s_blocks;
	uint8* s_arenaCur = nullptr;
	uint8* s_arenaEnd = nullptr;
	std::vector<std::pair<void*, size_t>> s_arenaChunks;

	static void* ArenaAlloc(size_t size)
	{
		size = (size + 15) & ~(size_t)15;
		if (s_arenaCur + size > s_arenaEnd)
		{
			size_t chunk = std::max<size_t>(size, 8u << 20);
			void* p = mmap(nullptr, chunk, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
			cemu_assert(p != MAP_FAILED);
			s_arenaCur = (uint8*)p;
			s_arenaEnd = s_arenaCur + chunk;
			s_arenaChunks.emplace_back(p, chunk);
		}
		void* r = s_arenaCur;
		s_arenaCur += size;
		return r;
	}

	static inline Block* Lookup(uint32 pc)
	{
		Block** page = s_pages[pc >> kPageShift].load(std::memory_order_acquire);
		if (!page)
			return nullptr;
		return __atomic_load_n(&page[(pc >> 2) & (kPageEntries - 1)], __ATOMIC_ACQUIRE);
	}

	Block* Compile(uint32 pc);

#define GO_DIRECT(target_, slot_)                                       \
	do                                                                  \
	{                                                                   \
		void** slot = (slot_);                                          \
		Block* nb = (Block*)*slot;                                      \
		if (nb && h->remainingCycles > 0)                               \
		{                                                               \
			h->remainingCycles -= nb->count;                            \
			NWCI_COUNT(h->guestInstructionCount += nb->count);           \
			NWCI_PROF_EXEC(nb);                                         \
			[[clang::musttail]] return nb->recs[0].fn(nb->recs, h, mem); \
		}                                                               \
		h->instructionPointer = (target_);                              \
		if (!nb)                                                        \
			h->cachedBlockState = slot;                                   \
		return;                                                         \
	} while (0)

#define GO_INDIRECT(target_)                                            \
	do                                                                  \
	{                                                                   \
		uint32 t_ = (target_);                                          \
		Block* nb = Lookup(t_);                                         \
		if (nb && h->remainingCycles > 0)                               \
		{                                                               \
			h->remainingCycles -= nb->count;                            \
			NWCI_COUNT(h->guestInstructionCount += nb->count);           \
			NWCI_PROF_EXEC(nb);                                         \
			[[clang::musttail]] return nb->recs[0].fn(nb->recs, h, mem); \
		}                                                               \
		h->instructionPointer = t_;                                     \
		return;                                                         \
	} while (0)

	BODY(h_general)
	{
		h->instructionPointer = r->pc;
		PPCInterpreterSlim_executeInstruction(h);
		return;
	}
	constexpr Handler h_general = Single<h_general_b>;

	BODY(h_call)
	{
		((void (*)(PPCInterpreter_t*, uint32))r->p0)(h, r->imm);
		return;
	}
	constexpr Handler h_call = Single<h_call_b>;

	HANDLER(x_general)
	{
		h->instructionPointer = r->pc;
		PPCInterpreterSlim_executeInstruction(h);
	}

	HANDLER(x_hle)
	{
		h->instructionPointer = r->pc;
		PPCInterpreter_virtualHLE(h, r->imm);
		if (g_nwHleChain)
			GO_INDIRECT(h->instructionPointer);
	}

	HANDLER(h_hle_inline)
	{
		if (!MUT(14))
			h->spr.LR = r->pc + 4;
		if (r->c)
		{
			GPR(r->b) = r->imm;
			h->spr.CTR = r->imm;
		}
		h->instructionPointer = r->imm;
		((HLECALL)r->p0)(h);
		if (h->instructionPointer != r->pc + 4) [[unlikely]]
			GO_INDIRECT(h->instructionPointer);
		NEXT();
	}

	HANDLER(x_hle_tail)
	{
		if (r->c)
		{
			GPR(r->b) = r->imm;
			h->spr.CTR = r->imm;
		}
		h->instructionPointer = r->imm;
		((HLECALL)r->p0)(h);
		GO_INDIRECT(h->instructionPointer);
	}

	void InvalidateRange(uint32 start, uint32 end);

	HANDLER(x_icbi)
	{
		uint32 ea = (r->a ? GPR(r->a) : 0) + GPR(r->b);
		h->instructionPointer = r->pc;
		PPCInterpreterSlim_executeInstruction(h);
		InvalidateRange(ea & ~31u, (ea & ~31u) + 32);
	}

	HANDLER(x_fall)
	{
		GO_DIRECT(r->pc, &r->p0);
	}

	HANDLER(x_b)
	{
		GO_DIRECT(r->imm, &r->p0);
	}

	HANDLER(x_bl)
	{
		h->spr.LR = r->pc + 4;
		GO_DIRECT(r->imm, &r->p0);
	}

	HANDLER(x_bc)
	{
		uint32 bo = r->d;
		if (!(bo & 4))
			h->spr.CTR--;
		bool ctrOk = (bo & 4) || ((h->spr.CTR != 0) ^ ((bo & 2) != 0));
		bool condOk = (bo & 16) || (CR(r->a) == ((bo >> 3) & 1));
		if (ctrOk && condOk)
		{
			if (r->c && !MUT(5))
				h->spr.LR = r->pc + 4;
			GO_DIRECT(r->imm, &r->p0);
		}
		if (MUT(5) && r->c)
			h->spr.LR = r->pc + 4;
		GO_DIRECT(r->pc + 4, &r->p1);
	}

	HANDLER(x_bc_cr)
	{
		if (CR(r->a) == r->b)
			GO_DIRECT(r->imm, &r->p0);
		GO_DIRECT(MUT(8) ? r->pc + 8 : r->pc + 4, &r->p1);
	}

	template<int K>
	HANDLER(x_cmp_bc)
	{
		uint32 lt, gt, eq;
		if constexpr (K == 0) { sint32 x = (sint32)GPR(r->a), y = (sint32)r->imm; lt = x < y; gt = x > y; eq = x == y; }
		else if constexpr (K == 1) { uint32 x = GPR(r->a), y = r->imm; lt = x < y; gt = x > y; eq = x == y; }
		else if constexpr (K == 2) { sint32 x = (sint32)GPR(r->a), y = (sint32)GPR(r->b); lt = x < y; gt = x > y; eq = x == y; }
		else { uint32 x = GPR(r->a), y = GPR(r->b); lt = x < y; gt = x > y; eq = x == y; }
		if (!MUT(13))
			setCrField(h, r->d, lt, gt, eq);
		uint32 bit = r->c == 0 ? lt : r->c == 1 ? gt : r->c == 2 ? eq : h->xer_so;
		Rec* br = r + 1;
		if (bit == br->b)
			GO_DIRECT(br->imm, &br->p0);
		GO_DIRECT(br->pc + 4, &br->p1);
	}

	HANDLER(x_bdnz)
	{
		if ((MUT(9) ? h->spr.CTR-- : --h->spr.CTR) != 0)
			GO_DIRECT(r->imm, &r->p0);
		GO_DIRECT(r->pc + 4, &r->p1);
	}

	HANDLER(x_blr)
	{
		GO_INDIRECT(h->spr.LR & ~3u);
	}

#define SIDE_REFUND(n_)                                                  \
	do                                                                  \
	{                                                                   \
		h->remainingCycles += (sint32)(n_);                             \
		NWCI_COUNT(h->guestInstructionCount -= (n_));                    \
	} while (0)
#define SIDE_STAY(n_, pc_, next_)                                        \
	do                                                                  \
	{                                                                   \
		Rec* nr_ = (next_);                                             \
		if (h->remainingCycles + (sint32)(n_) > 0) [[likely]]           \
			[[clang::musttail]] return nr_->fn(nr_, h, mem);            \
		SIDE_REFUND(MUT(22) ? (n_) + 1 : (n_));                         \
		h->instructionPointer = (pc_);                                  \
		return;                                                         \
	} while (0)

	HANDLER(s_bc_cr)
	{
		if (CR(r->a) == r->b)
		{
			SIDE_REFUND(MUT(21) ? r->d + 1 : r->d);
			GO_DIRECT(r->imm, &r->p0);
		}
		SIDE_STAY(r->d, r->pc + 4, MUT(8) ? r + 2 : r + 1);
	}

	HANDLER(s_bc)
	{
		uint32 bo = r->d;
		if (!(bo & 4))
			h->spr.CTR--;
		bool ctrOk = (bo & 4) || ((h->spr.CTR != 0) ^ ((bo & 2) != 0));
		bool condOk = (bo & 16) || (CR(r->a) == ((bo >> 3) & 1));
		if (ctrOk && condOk)
		{
			if (r->c && !MUT(5))
				h->spr.LR = r->pc + 4;
			SIDE_REFUND(r->b);
			GO_DIRECT(r->imm, &r->p0);
		}
		if (MUT(5) && r->c)
			h->spr.LR = r->pc + 4;
		SIDE_STAY(r->b, r->pc + 4, r + 1);
	}

	HANDLER(s_bdnz)
	{
		if ((MUT(9) ? h->spr.CTR-- : --h->spr.CTR) != 0)
		{
			SIDE_REFUND(r->d);
			GO_DIRECT(r->imm, &r->p0);
		}
		SIDE_STAY(r->d, r->pc + 4, r + 1);
	}

	template<int K>
	HANDLER(s_cmp_bc)
	{
		uint32 lt, gt, eq;
		if constexpr (K == 0) { sint32 x = (sint32)GPR(r->a), y = (sint32)r->imm; lt = x < y; gt = x > y; eq = x == y; }
		else if constexpr (K == 1) { uint32 x = GPR(r->a), y = r->imm; lt = x < y; gt = x > y; eq = x == y; }
		else if constexpr (K == 2) { sint32 x = (sint32)GPR(r->a), y = (sint32)GPR(r->b); lt = x < y; gt = x > y; eq = x == y; }
		else { uint32 x = GPR(r->a), y = GPR(r->b); lt = x < y; gt = x > y; eq = x == y; }
		if (!MUT(13))
			setCrField(h, r->d, lt, gt, eq);
		uint32 bit = r->c == 0 ? lt : r->c == 1 ? gt : r->c == 2 ? eq : h->xer_so;
		Rec* br = r + 1;
		if (bit == br->b)
		{
			SIDE_REFUND(br->d);
			GO_DIRECT(br->imm, &br->p0);
		}
		SIDE_STAY(br->d, br->pc + 4, MUT(23) ? r + 3 : r + 2);
	}
#undef SIDE_STAY

	HANDLER(x_blrl)
	{
		uint32 t = h->spr.LR & ~3u;
		h->spr.LR = r->pc + 4;
		GO_INDIRECT(t);
	}

	HANDLER(x_bctr)
	{
		GO_INDIRECT(h->spr.CTR & ~3u);
	}

	HANDLER(x_bctrl)
	{
		h->spr.LR = r->pc + 4;
		GO_INDIRECT(h->spr.CTR & ~3u);
	}

	HANDLER(x_bclr)
	{
		uint32 bo = r->d;
		if (!(bo & 4))
			h->spr.CTR--;
		bool ctrOk = (bo & 4) || ((h->spr.CTR != 0) ^ ((bo & 2) != 0));
		bool condOk = (bo & 16) || (CR(r->a) == ((bo >> 3) & 1));
		if (ctrOk && condOk)
		{
			uint32 t = h->spr.LR & ~3u;
			if (r->c)
				h->spr.LR = r->pc + 4;
			GO_INDIRECT(t);
		}
		GO_DIRECT(r->pc + 4, &r->p1);
	}

	HANDLER(x_bcctr)
	{
		uint32 bo = r->d;
		bool condOk = (bo & 16) || (CR(r->a) == ((bo >> 3) & 1));
		if (condOk)
		{
			if (r->c)
				h->spr.LR = r->pc + 4;
			GO_INDIRECT(h->spr.CTR & ~3u);
		}
		GO_DIRECT(r->pc + 4, &r->p1);
	}

	BODY(h_li) { GPR(r->d) = r->imm; return; }
	constexpr Handler h_li = Single<h_li_b>;
	BODY(h_addi) { GPR(r->d) = GPR(r->a) + (MUT(1) ? (uint32)(uint16)r->imm : r->imm); return; }
	constexpr Handler h_addi = Single<h_addi_b>;
	BODY(h_nop) { return; }
	constexpr Handler h_nop = Single<h_nop_b>;

	template<bool RC>
	BODY(h_addic)
	{
		uint32 a = GPR(r->a);
		uint32 v = a + r->imm;
		GPR(r->d) = v;
		h->xer_ca = v < a;
		if (RC)
			setCr0(h, v);
		return;
	}
	template<bool RC>
	constexpr Handler h_addic = Single<h_addic_b<RC>>;

	BODY(h_subfic)
	{
		uint32 a = ~GPR(r->a);
		GPR(r->d) = a + r->imm + 1;
		h->xer_ca = carry3(a, r->imm, 1);
		return;
	}
	constexpr Handler h_subfic = Single<h_subfic_b>;

	BODY(h_mulli) { GPR(r->d) = GPR(r->a) * r->imm; return; }
	constexpr Handler h_mulli = Single<h_mulli_b>;

	BODY(h_cmpwi)
	{
		sint32 a = (sint32)GPR(r->a), b = (sint32)r->imm;
		if (MUT(2))
		{
			uint32 w = (a < b) | ((a > b) << 8) | ((a == b) << 16);
			memcpy(&CR(r->d), &w, 4);
			return;
		}
		setCrField(h, r->d, a < b, a > b, a == b);
		return;
	}
	constexpr Handler h_cmpwi = Single<h_cmpwi_b>;

	BODY(h_cmplwi)
	{
		uint32 a = GPR(r->a), b = r->imm;
		setCrField(h, r->d, a < b, a > b, a == b);
		return;
	}
	constexpr Handler h_cmplwi = Single<h_cmplwi_b>;

	BODY(h_cmpw)
	{
		sint32 a = (sint32)GPR(r->a), b = (sint32)GPR(r->b);
		setCrField(h, r->d, a < b, a > b, a == b);
		return;
	}
	constexpr Handler h_cmpw = Single<h_cmpw_b>;

	BODY(h_cmplw)
	{
		uint32 a = GPR(r->a), b = GPR(r->b);
		setCrField(h, r->d, a < b, a > b, a == b);
		return;
	}
	constexpr Handler h_cmplw = Single<h_cmplw_b>;

	BODY(h_ori) { GPR(r->a) = GPR(r->d) | r->imm; return; }
	constexpr Handler h_ori = Single<h_ori_b>;
	BODY(h_xori) { GPR(r->a) = GPR(r->d) ^ r->imm; return; }
	constexpr Handler h_xori = Single<h_xori_b>;
	BODY(h_andi_) { uint32 v = GPR(r->d) & r->imm; GPR(r->a) = v; setCr0(h, v); return; }
	constexpr Handler h_andi_ = Single<h_andi__b>;

	template<bool RC>
	BODY(h_rlwinm)
	{
		uint32 v = std::rotl<uint32>(GPR(r->d), r->b) & (MUT(3) ? (r->imm << 1) : r->imm);
		GPR(r->a) = v;
		if (RC)
			setCr0(h, v);
		return;
	}
	template<bool RC>
	constexpr Handler h_rlwinm = Single<h_rlwinm_b<RC>>;

	template<bool RC>
	BODY(h_rlwimi)
	{
		uint32 v = std::rotl<uint32>(GPR(r->d), r->b);
		v = (v & r->imm) | (GPR(r->a) & ~r->imm);
		GPR(r->a) = v;
		if (RC)
			setCr0(h, v);
		return;
	}
	template<bool RC>
	constexpr Handler h_rlwimi = Single<h_rlwimi_b<RC>>;

	template<bool RC>
	BODY(h_rlwnm)
	{
		uint32 v = std::rotl<uint32>(GPR(r->d), GPR(r->b) & 31) & r->imm;
		GPR(r->a) = v;
		if (RC)
			setCr0(h, v);
		return;
	}
	template<bool RC>
	constexpr Handler h_rlwnm = Single<h_rlwnm_b<RC>>;

	enum class Op
	{
		ADD, SUBF, MULLW, MULHW, MULHWU, DIVW, DIVWU, NEG, ADDC, SUBFC, ADDE, SUBFE, ADDZE, SUBFZE, ADDME, SUBFME,
		AND, ANDC, OR, ORC, XOR, NOR, NAND, EQV, SLW, SRW, SRAW, SRAWI, EXTSB, EXTSH, CNTLZW,
	};

	template<Op OP, bool RC>
	BODY(h_arith)
	{
		uint32 a = GPR(r->a), b = GPR(r->b), v;
		if constexpr (OP == Op::ADD) v = a + b;
		else if constexpr (OP == Op::SUBF) v = ~a + b + 1;
		else if constexpr (OP == Op::MULLW) v = a * b;
		else if constexpr (OP == Op::MULHW) v = (uint32)((uint64)((sint64)(sint32)a * (sint64)(sint32)b) >> 32);
		else if constexpr (OP == Op::MULHWU) v = (uint32)(((uint64)a * (uint64)b) >> 32);
		else if constexpr (OP == Op::DIVW)
		{
			sint32 sa = (sint32)a, sb = (sint32)b;
			if (sb == 0) v = sa < 0 ? 0xFFFFFFFF : 0;
			else if (a == 0x80000000 && b == 0xFFFFFFFF) v = 0xFFFFFFFF;
			else v = (uint32)(sa / sb);
		}
		else if constexpr (OP == Op::DIVWU)
		{
			if (b == 0) v = 0;
			else v = a / b;
		}
		else if constexpr (OP == Op::NEG) v = (uint32)-(sint32)a;
		else if constexpr (OP == Op::ADDC) { v = a + b; h->xer_ca = v < a; }
		else if constexpr (OP == Op::SUBFC) { v = ~a + b + 1; h->xer_ca = carry3(~a, b, 1); }
		else if constexpr (OP == Op::ADDE) { uint32 ca = h->xer_ca; v = a + b + ca; h->xer_ca = carry3(a, b, ca); }
		else if constexpr (OP == Op::SUBFE) { uint32 ca = h->xer_ca; v = ~a + b + ca; h->xer_ca = carry3(~a, b, ca); }
		else if constexpr (OP == Op::ADDZE) { uint32 ca = h->xer_ca; v = a + ca; h->xer_ca = (a == 0xFFFFFFFF) && ca; }
		else if constexpr (OP == Op::SUBFZE) { uint32 ca = h->xer_ca; v = ~a + ca; h->xer_ca = (a == 0) && ca; }
		else if constexpr (OP == Op::ADDME) { uint32 ca = h->xer_ca; v = a + ca + 0xFFFFFFFF; h->xer_ca = (a || ca) ? 1 : 0; }
		else if constexpr (OP == Op::SUBFME) { uint32 ca = h->xer_ca; v = ~a + 0xFFFFFFFF + ca; h->xer_ca = carry3(~a, 0xFFFFFFFF, ca); }
		GPR(r->d) = v;
		if (RC)
			setCr0(h, v);
		return;
	}
	template<Op OP, bool RC>
	constexpr Handler h_arith = Single<h_arith_b<OP, RC>>;

	template<Op OP, bool RC>
	BODY(h_logic)
	{
		uint32 s = GPR(r->d), v;
		uint32 b = OP == Op::SRAWI ? r->b : GPR(r->b);
		if constexpr (OP == Op::AND) v = s & b;
		else if constexpr (OP == Op::ANDC) v = s & ~b;
		else if constexpr (OP == Op::OR) v = s | b;
		else if constexpr (OP == Op::ORC) v = s | ~b;
		else if constexpr (OP == Op::XOR) v = s ^ b;
		else if constexpr (OP == Op::NOR) v = ~(s | b);
		else if constexpr (OP == Op::NAND) v = ~(s & b);
		else if constexpr (OP == Op::EQV) v = ~(s ^ b);
		else if constexpr (OP == Op::SLW) { uint32 n = b & 0x3F; v = n > 31 ? 0 : s << n; }
		else if constexpr (OP == Op::SRW) { uint32 n = b & 0x3F; v = n > 31 ? 0 : s >> n; }
		else if constexpr (OP == Op::SRAW)
		{
			uint32 n = b & 0x3F;
			if (n > 31)
			{
				h->xer_ca = s >> 31;
				v = (uint32)((sint32)s >> 31);
			}
			else
			{
				h->xer_ca = (s >> 31) & ((s & ~(0xFFFFFFFFu << n)) != 0);
				v = (uint32)((sint32)s >> n);
			}
		}
		else if constexpr (OP == Op::SRAWI)
		{
			uint32 n = b;
			h->xer_ca = MUT(7) ? 0 : ((s >> 31) & ((s & ~(0xFFFFFFFFu << n)) != 0));
			v = (uint32)((sint32)s >> n);
		}
		else if constexpr (OP == Op::EXTSB) v = (uint32)(sint32)(sint8)s;
		else if constexpr (OP == Op::EXTSH) v = (uint32)(sint32)(sint16)s;
		else if constexpr (OP == Op::CNTLZW) v = s ? (uint32)__builtin_clz(s) : 32;
		GPR(r->a) = v;
		if (RC)
			setCr0(h, v);
		return;
	}
	template<Op OP, bool RC>
	constexpr Handler h_logic = Single<h_logic_b<OP, RC>>;

	BODY(h_mr) { GPR(r->a) = GPR(r->d); return; }
	constexpr Handler h_mr = Single<h_mr_b>;

	BODY(h_mflr) { GPR(r->d) = h->spr.LR; return; }
	constexpr Handler h_mflr = Single<h_mflr_b>;
	BODY(h_mfgqr) { GPR(r->d) = Reg<uint32>(h, r->c); return; }
	constexpr Handler h_mfgqr = Single<h_mfgqr_b>;
	BODY(h_mtgqr) { Reg<uint32>(h, r->c) = GPR(r->d); return; }
	constexpr Handler h_mtgqr = Single<h_mtgqr_b>;
	BODY(h_mfxer) { GPR(r->d) = PPCInterpreter_getXER(h); return; }
	constexpr Handler h_mfxer = Single<h_mfxer_b>;
	BODY(h_mtxer) { PPCInterpreter_setXER(h, GPR(r->d)); return; }
	constexpr Handler h_mtxer = Single<h_mtxer_b>;
	BODY(h_fcmpu)
	{
		uint64 ia = F(r->a).fp0int, ib = F(r->b).fp0int;
		double a = F(r->a).fp0, b = F(r->b).fp0;
		uint8* cr = &CR(r->d);
		uint32 c;
		if (IS_NAN(ia) || IS_NAN(ib))
			c = 1;
		else if (a < b)
			c = 8;
		else if (a > b)
			c = 4;
		else
			c = MUT(16) ? 4 : 2;
		cr[0] = (c >> 3) & 1;
		cr[1] = (c >> 2) & 1;
		cr[2] = (c >> 1) & 1;
		cr[3] = c & 1;
		if (IS_SNAN(ia) || IS_SNAN(ib))
			h->fpscr |= FPSCR_VXSNAN;
		h->fpscr = (h->fpscr & 0xffff0fff) | (c << 12);
		return;
	}
	constexpr Handler h_fcmpu = Single<h_fcmpu_b>;

	BODY(h_mfcr)
	{
		uint32 v = 0;
		for (int i = 0; i < 32; i++)
			v = (v << 1) | (h->cr[i] != 0);
		GPR(r->d) = MUT(17) ? v >> 1 : v;
		return;
	}
	constexpr Handler h_mfcr = Single<h_mfcr_b>;

	BODY(h_fctiwz)
	{
		double b = F(r->b).fpr;
		uint64 v;
		if (b > (double)0x7FFFFFFF)
			v = 0x7FFFFFFF;
		else if (b < -(double)0x80000000)
			v = 0x80000000;
		else
			v = (uint64)(uint32)(sint32)b;
		uint64 out = 0xFFF8000000000000ULL | v;
		if (v == 0 && (F(r->b).guint >> 63))
			out |= 0x100000000ull;
		F(r->d).guint = out;
		return;
	}
	constexpr Handler h_fctiwz = Single<h_fctiwz_b>;
	BODY(h_mfctr) { GPR(r->d) = h->spr.CTR; return; }
	constexpr Handler h_mfctr = Single<h_mfctr_b>;
	BODY(h_mtlr) { h->spr.LR = GPR(r->d); return; }
	constexpr Handler h_mtlr = Single<h_mtlr_b>;
	BODY(h_mtctr) { h->spr.CTR = GPR(r->d); return; }
	constexpr Handler h_mtctr = Single<h_mtctr_b>;

	BODY(h_crop)
	{
		uint8 x = CR(r->a), y = CR(r->b), v;
		switch (r->c)
		{
		case 0: v = (x | y) ^ 1; break;
		case 1: v = x & (y ^ 1); break;
		case 2: v = x ^ y; break;
		case 3: v = (x & y) ^ 1; break;
		case 4: v = x & y; break;
		case 5: v = x ^ y ^ 1; break;
		case 6: v = x | (y ^ 1); break;
		default: v = x | y; break;
		}
		CR(r->d) = v;
		return;
	}
	constexpr Handler h_crop = Single<h_crop_b>;

	BODY(h_lwz) { GPR(r->d) = ld32(mem, GPR(r->a) + r->imm); return; }
	constexpr Handler h_lwz = Single<h_lwz_b>;
	BODY(h_lbz) { GPR(r->d) = mem[(uint32)(GPR(r->a) + r->imm)]; return; }
	constexpr Handler h_lbz = Single<h_lbz_b>;
	BODY(h_lhz) { uint32 v = ld16(mem, GPR(r->a) + r->imm); GPR(r->d) = MUT(10) ? (uint32)(sint32)(sint16)v : v; return; }
	constexpr Handler h_lhz = Single<h_lhz_b>;
	BODY(h_lha) { GPR(r->d) = (uint32)(sint32)(sint16)ld16(mem, GPR(r->a) + r->imm); return; }
	constexpr Handler h_lha = Single<h_lha_b>;
	BODY(h_stw) { st32(mem, GPR(r->a) + r->imm, GPR(r->d)); return; }
	constexpr Handler h_stw = Single<h_stw_b>;
	BODY(h_stb) { mem[(uint32)(GPR(r->a) + r->imm)] = (uint8)GPR(r->d); return; }
	constexpr Handler h_stb = Single<h_stb_b>;
	BODY(h_sth) { st16(mem, GPR(r->a) + r->imm, (uint16)GPR(r->d)); return; }
	constexpr Handler h_sth = Single<h_sth_b>;

	BODY(h_lwzu)
	{
		uint32 ea = GPR(r->a) + r->imm;
		GPR(r->a) = ea;
		GPR(r->d) = ld32(mem, ea);
		return;
	}
	constexpr Handler h_lwzu = Single<h_lwzu_b>;

	BODY(h_stwu)
	{
		uint32 ea = GPR(r->a) + r->imm;
		st32(mem, ea, GPR(r->d));
		GPR(r->a) = ea;
		return;
	}
	constexpr Handler h_stwu = Single<h_stwu_b>;

	BODY(h_stbu)
	{
		uint32 ea = GPR(r->a) + r->imm;
		mem[ea] = (uint8)GPR(r->d);
		GPR(r->a) = ea;
		return;
	}
	constexpr Handler h_stbu = Single<h_stbu_b>;

	BODY(h_lbzu)
	{
		uint32 ea = GPR(r->a) + r->imm;
		GPR(r->a) = ea;
		GPR(r->d) = mem[ea];
		return;
	}
	constexpr Handler h_lbzu = Single<h_lbzu_b>;

	BODY(h_lhzu)
	{
		GPR(r->d) = ld16(mem, GPR(r->a) + r->imm);
		GPR(r->a) += r->imm;
		return;
	}
	constexpr Handler h_lhzu = Single<h_lhzu_b>;

	BODY(h_lhau)
	{
		uint32 v = ld16(mem, GPR(r->a) + r->imm);
		GPR(r->d) = v;
		if (r->a != r->d)
			GPR(r->a) += r->imm;
		GPR(r->d) = (uint32)(sint32)(sint16)GPR(r->d);
		return;
	}
	constexpr Handler h_lhau = Single<h_lhau_b>;

	BODY(h_sthu)
	{
		st16(mem, GPR(r->a) + r->imm, (uint16)GPR(r->d));
		GPR(r->a) += r->imm;
		return;
	}
	constexpr Handler h_sthu = Single<h_sthu_b>;

#define EA_X() ((r->a ? GPR(r->a) : 0) + GPR(r->b))
	BODY(h_lwzx) { GPR(r->d) = ld32(mem, EA_X()); return; }
	constexpr Handler h_lwzx = Single<h_lwzx_b>;
	BODY(h_lbzx) { GPR(r->d) = mem[(uint32)EA_X()]; return; }
	constexpr Handler h_lbzx = Single<h_lbzx_b>;
	BODY(h_lhzx) { GPR(r->d) = ld16(mem, EA_X()); return; }
	constexpr Handler h_lhzx = Single<h_lhzx_b>;
	BODY(h_lhax) { GPR(r->d) = (uint32)(sint32)(sint16)ld16(mem, EA_X()); return; }
	constexpr Handler h_lhax = Single<h_lhax_b>;
	BODY(h_stwx) { st32(mem, EA_X(), GPR(r->d)); return; }
	constexpr Handler h_stwx = Single<h_stwx_b>;
	BODY(h_stbx) { mem[(uint32)EA_X()] = (uint8)GPR(r->d); return; }
	constexpr Handler h_stbx = Single<h_stbx_b>;
	BODY(h_sthx) { st16(mem, EA_X(), (uint16)GPR(r->d)); return; }
	constexpr Handler h_sthx = Single<h_sthx_b>;
	BODY(h_stwbrx) { uint32 v = GPR(r->d); std::memcpy(mem + (uint32)EA_X(), &v, 4); return; }
	constexpr Handler h_stwbrx = Single<h_stwbrx_b>;
	BODY(h_stfiwx) { st32(mem, EA_X(), MUT(18) ? (uint32)(F(r->d).fp0int >> 32) : (uint32)F(r->d).fp0int); return; }
	constexpr Handler h_stfiwx = Single<h_stfiwx_b>;

	BODY(h_stwux)
	{
		uint32 ea = EA_X();
		st32(mem, ea, GPR(r->d));
		if (r->a)
			GPR(r->a) += GPR(r->b);
		return;
	}
	constexpr Handler h_stwux = Single<h_stwux_b>;

	BODY(h_dcbflush)
	{
		uint32 ea = EA_X();
		uint32 first = ea >> 10, last = (ea + 31) >> 10;
		uint32 gen = g_nwDCFlushGeneration.load(std::memory_order_acquire);
		thread_local uint32 t_first = ~0u, t_last = ~0u, t_gen = ~0u;
		if (ea == 0 || first != t_first || last != t_last || gen != t_gen)
		{
			LatteBufferCache_notifyDCFlush(ea, 32);
			if (ea != 0)
			{
				t_first = first;
				t_last = last;
				t_gen = gen;
			}
		}
		return;
	}
	constexpr Handler h_dcbflush = Single<h_dcbflush_b>;


	BODY(h_lmw)
	{
		uint32 ea = (r->a ? GPR(r->a) : 0) + r->imm;
		for (uint32 i = r->d; i <= GprOffset(31); i += sizeof(uint32), ea += 4)
			GPR(i) = ld32(mem, ea);
		return;
	}
	constexpr Handler h_lmw = Single<h_lmw_b>;

	BODY(h_stmw)
	{
		uint32 ea = (r->a ? GPR(r->a) : 0) + r->imm;
		for (uint32 i = r->d; i <= GprOffset(31); i += sizeof(uint32), ea += 4)
			st32(mem, ea, GPR(i));
		return;
	}
	constexpr Handler h_stmw = Single<h_stmw_b>;

	static inline uint64 SingleToDouble(uint32 v)
	{
		if (MUT(6))
		{
			float f;
			memcpy(&f, &v, 4);
			double d = f;
			uint64 u;
			memcpy(&u, &d, 8);
			return u;
		}
		return ConvertToDoubleNoFTZ(v);
	}

	BODY(h_lfs) { uint64 v = SingleToDouble(ld32(mem, GPR(r->a) + r->imm)); F(r->d).fp0int = v; F(r->d).fp1int = v; return; }
	constexpr Handler h_lfs = Single<h_lfs_b>;
	BODY(h_lfsx) { uint64 v = SingleToDouble(ld32(mem, EA_X())); F(r->d).fp0int = v; F(r->d).fp1int = v; return; }
	constexpr Handler h_lfsx = Single<h_lfsx_b>;
	BODY(h_lfd) { F(r->d).fp0int = ld64(mem, GPR(r->a) + r->imm); return; }
	constexpr Handler h_lfd = Single<h_lfd_b>;
	BODY(h_lfdx) { F(r->d).fp0int = ld64(mem, EA_X()); return; }
	constexpr Handler h_lfdx = Single<h_lfdx_b>;
	BODY(h_stfs) { st32(mem, GPR(r->a) + r->imm, ConvertToSingleNoFTZ(F(r->d).fp0int)); return; }
	constexpr Handler h_stfs = Single<h_stfs_b>;
	BODY(h_stfsx) { st32(mem, EA_X(), ConvertToSingleNoFTZ(F(r->d).fp0int)); return; }
	constexpr Handler h_stfsx = Single<h_stfsx_b>;
	BODY(h_lfsu) { uint64 v = SingleToDouble(ld32(mem, GPR(r->a) + r->imm)); F(r->d).fp0int = v; F(r->d).fp1int = v; GPR(r->a) += r->imm; return; }
	constexpr Handler h_lfsu = Single<h_lfsu_b>;
	BODY(h_lfdu) { F(r->d).fp0int = ld64(mem, GPR(r->a) + r->imm); GPR(r->a) += r->imm; return; }
	constexpr Handler h_lfdu = Single<h_lfdu_b>;
	BODY(h_stfsu) { st32(mem, GPR(r->a) + r->imm, ConvertToSingleNoFTZ(F(r->d).fp0int)); GPR(r->a) += r->imm; return; }
	constexpr Handler h_stfsu = Single<h_stfsu_b>;
	BODY(h_stfdu) { GPR(r->a) += r->imm; st64(mem, GPR(r->a), F(r->d).fp0int); return; }
	constexpr Handler h_stfdu = Single<h_stfdu_b>;
	BODY(h_stfd) { st64(mem, GPR(r->a) + r->imm, F(r->d).fp0int); return; }
	constexpr Handler h_stfd = Single<h_stfd_b>;
	BODY(h_stfdx) { st64(mem, EA_X(), F(r->d).fp0int); return; }
	constexpr Handler h_stfdx = Single<h_stfdx_b>;
#undef EA_X

	static inline uint32 PsqRead(uint8* mem, uint32 ea, sint32 type)
	{
		if (type == 4 || type == 6)
		{
			uint32 v = mem[ea];
			if (type == 6 && (v & 0x80))
				v |= 0xFFFFFF00;
			return v;
		}
		if (type == 5 || type == 7)
		{
			uint32 v = ld16(mem, ea);
			if (type == 7 && (v & 0x8000))
				v |= 0xFFFF0000;
			return v;
		}
		return ld32(mem, ea);
	}

	static inline void PsqWrite(uint8* mem, uint32 ea, sint32 type, uint32 v)
	{
		if (type == 4 || type == 6)
			mem[ea] = (uint8)v;
		else if (type == 5 || type == 7)
			st16(mem, ea, (uint16)v);
		else
			st32(mem, ea, v);
	}

	static inline uint32 PsqStep(sint32 type)
	{
		return (type == 4 || type == 6) ? 1 : (type == 5 || type == 7) ? 2 : 4;
	}

	BODY(h_psq_l)
	{
		uint32 ea = (r->a ? GPR(r->a) : 0) + r->imm;
		uint32 gqr = Reg<uint32>(h, r->b);
		sint32 type = (gqr >> 16) & 7;
		uint8 scale = (gqr >> 24) & 0x3F;
		if (type == 0 && !MUT(12))
		{
			uint32 v0 = ld32(mem, ea);
			float f0, f1;
			memcpy(&f0, &v0, 4);
			F(r->d).fp0 = (double)f0;
			if (r->c)
				F(r->d).fp1 = 1.0f;
			else
			{
				uint32 v1 = ld32(mem, ea + 4);
				memcpy(&f1, &v1, 4);
				F(r->d).fp1 = (double)f1;
			}
			return;
		}
		if (MUT(12) && type == 0)
		{
			F(r->d).fp0int = ConvertToDoubleNoFTZ(ld32(mem, ea));
			F(r->d).fp1int = r->c ? 0x3FF0000000000000ull : ConvertToDoubleNoFTZ(ld32(mem, ea + 4));
			return;
		}
		uint32 data0 = PsqRead(mem, ea, type);
		if (r->c)
		{
			F(r->d).fp0 = (double)dequantize(data0, type, scale);
			F(r->d).fp1 = 1.0f;
		}
		else
		{
			uint32 data1 = PsqRead(mem, ea + PsqStep(type), type);
			F(r->d).fp0 = (double)dequantize(data0, type, scale);
			F(r->d).fp1 = (double)dequantize(data1, type, scale);
		}
		return;
	}
	constexpr Handler h_psq_l = Single<h_psq_l_b>;

	BODY(h_psq_st)
	{
		uint32 ea = (r->a ? GPR(r->a) : 0) + r->imm;
		uint32 gqr = Reg<uint32>(h, r->b);
		sint32 type = gqr & 7;
		uint8 scale = (gqr >> 8) & 0x3F;
		if (type == 0)
		{
			float f0 = (float)F(r->d).fp0;
			uint32 v0;
			memcpy(&v0, &f0, 4);
			st32(mem, ea, v0);
			if (!r->c)
			{
				float f1 = (float)F(r->d).fp1;
				uint32 v1;
				memcpy(&v1, &f1, 4);
				st32(mem, ea + 4, v1);
			}
			return;
		}
		PsqWrite(mem, ea, type, quantize((float)F(r->d).fp0, type, scale));
		if (!r->c)
			PsqWrite(mem, ea + PsqStep(type), type, quantize((float)F(r->d).fp1, type, scale));
		return;
	}
	constexpr Handler h_psq_st = Single<h_psq_st_b>;

	BODY(h_fadd) { F(r->d).fpr = F(r->a).fpr + F(r->b).fpr; return; }
	constexpr Handler h_fadd = Single<h_fadd_b>;
	BODY(h_fsub) { F(r->d).fpr = F(r->a).fpr - F(r->b).fpr; return; }
	constexpr Handler h_fsub = Single<h_fsub_b>;
	BODY(h_fmul) { F(r->d).fpr = F(r->a).fpr * F(r->c).fpr; return; }
	constexpr Handler h_fmul = Single<h_fmul_b>;
	BODY(h_fdiv) { F(r->d).fpr = F(r->a).fpr / F(r->b).fpr; return; }
	constexpr Handler h_fdiv = Single<h_fdiv_b>;
	BODY(h_fmadd) { F(r->d).fpr = F(r->a).fpr * F(r->c).fpr + F(r->b).fpr; return; }
	constexpr Handler h_fmadd = Single<h_fmadd_b>;
	BODY(h_fmsub) { F(r->d).fpr = (F(r->a).fpr * F(r->c).fpr - F(r->b).fpr); return; }
	constexpr Handler h_fmsub = Single<h_fmsub_b>;
	BODY(h_fnmadd) { F(r->d).fpr = -(F(r->a).fpr * F(r->c).fpr + F(r->b).fpr); return; }
	constexpr Handler h_fnmadd = Single<h_fnmadd_b>;
	BODY(h_fnmsub) { F(r->d).fpr = -(F(r->a).fpr * F(r->c).fpr - F(r->b).fpr); return; }
	constexpr Handler h_fnmsub = Single<h_fnmsub_b>;
	BODY(h_fmr)
	{
		if (MUT(20))
		{
			uint32 index = (r->b - FprOffset(0)) / sizeof(FPR_t);
			double value;
			memcpy(&value, reinterpret_cast<uint8*>(h->fpr) + index, sizeof(value));
			F(r->d).fpr = value;
		}
		else
			F(r->d).fpr = F(r->b).fpr;
		return;
	}
	constexpr Handler h_fmr = Single<h_fmr_b>;
	BODY(h_fneg) { F(r->d).guint = F(r->b).guint ^ (1ULL << 63); return; }
	constexpr Handler h_fneg = Single<h_fneg_b>;
	BODY(h_fabs) { F(r->d).guint = F(r->b).guint & ~0x8000000000000000ULL; return; }
	constexpr Handler h_fabs = Single<h_fabs_b>;
	BODY(h_fnabs) { F(r->d).guint = F(r->b).guint | 0x8000000000000000ULL; return; }
	constexpr Handler h_fnabs = Single<h_fnabs_b>;
	BODY(h_frsp) { F(r->d).fp0 = (float)F(r->b).fpr; F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_frsp = Single<h_frsp_b>;
	BODY(h_fadds) { F(r->d).fpr = (float)(F(r->a).fpr + F(r->b).fpr); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fadds = Single<h_fadds_b>;
	BODY(h_fsubs) { F(r->d).fpr = (float)(F(r->a).fpr - F(r->b).fpr); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fsubs = Single<h_fsubs_b>;
	BODY(h_fdivs) { F(r->d).fpr = (float)(F(r->a).fpr / F(r->b).fpr); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fdivs = Single<h_fdivs_b>;
	BODY(h_fmuls) { F(r->d).fpr = (float)(F(r->a).fpr * roundTo25BitAccuracy(F(r->c).fpr)); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fmuls = Single<h_fmuls_b>;
	BODY(h_fmadds)
	{
		F(r->d).fpr = (float)(F(r->a).fpr * (MUT(11) ? F(r->c).fpr : roundTo25BitAccuracy(F(r->c).fpr)) + F(r->b).fpr);
		F(r->d).fp1 = F(r->d).fp0;
		return;
	}
	constexpr Handler h_fmadds = Single<h_fmadds_b>;
	BODY(h_fnmadds) { F(r->d).fpr = (float)-(F(r->a).fpr * roundTo25BitAccuracy(F(r->c).fpr) + F(r->b).fpr); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fnmadds = Single<h_fnmadds_b>;
	BODY(h_fmsubs) { F(r->d).fp0 = (float)(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0) - F(r->b).fp0); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fmsubs = Single<h_fmsubs_b>;
	BODY(h_fnmsubs) { F(r->d).fp0 = (float)-(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0) - F(r->b).fp0); F(r->d).fp1 = F(r->d).fp0; return; }
	constexpr Handler h_fnmsubs = Single<h_fnmsubs_b>;

	BODY(h_ps_add)
	{
		F(r->d).fp0 = (float)(F(r->a).fp0 + F(r->b).fp0);
		F(r->d).fp1 = (float)(F(r->a).fp1 + F(r->b).fp1);
		return;
	}
	constexpr Handler h_ps_add = Single<h_ps_add_b>;
	BODY(h_ps_sub)
	{
		F(r->d).fp0 = (float)(F(r->a).fp0 - F(r->b).fp0);
		F(r->d).fp1 = (float)(F(r->a).fp1 - F(r->b).fp1);
		return;
	}
	constexpr Handler h_ps_sub = Single<h_ps_sub_b>;
	BODY(h_ps_mul)
	{
		F(r->d).fp0 = flushDenormalToZero((float)(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0)));
		F(r->d).fp1 = flushDenormalToZero((float)(F(r->a).fp1 * roundTo25BitAccuracy(F(r->c).fp1)));
		return;
	}
	constexpr Handler h_ps_mul = Single<h_ps_mul_b>;
	BODY(h_ps_madd)
	{
		float s0 = (float)((float)(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0)) + F(r->b).fp0);
		float s1 = (float)((float)(F(r->a).fp1 * roundTo25BitAccuracy(F(r->c).fp1)) + F(r->b).fp1);
		F(r->d).fp0 = flushDenormalToZero(s0);
		F(r->d).fp1 = flushDenormalToZero(s1);
		return;
	}
	constexpr Handler h_ps_madd = Single<h_ps_madd_b>;
	BODY(h_ps_msub)
	{
		float s0 = (float)(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0) - F(r->b).fp0);
		float s1 = (float)(F(r->a).fp1 * roundTo25BitAccuracy(F(r->c).fp1) - F(r->b).fp1);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_msub = Single<h_ps_msub_b>;
	BODY(h_ps_nmadd)
	{
		float s0 = (float)-(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0) + F(r->b).fp0);
		float s1 = (float)-(F(r->a).fp1 * roundTo25BitAccuracy(F(r->c).fp1) + F(r->b).fp1);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_nmadd = Single<h_ps_nmadd_b>;
	BODY(h_ps_nmsub)
	{
		float s0 = (float)-(F(r->a).fp0 * roundTo25BitAccuracy(F(r->c).fp0) - F(r->b).fp0);
		float s1 = (float)-(F(r->a).fp1 * roundTo25BitAccuracy(F(r->c).fp1) - F(r->b).fp1);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_nmsub = Single<h_ps_nmsub_b>;
	BODY(h_ps_madds0)
	{
		double c = roundTo25BitAccuracy(F(r->c).fp0);
		float s0 = (float)(F(r->a).fp0 * c + F(r->b).fp0);
		float s1 = (float)(F(r->a).fp1 * c + F(r->b).fp1);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_madds0 = Single<h_ps_madds0_b>;
	BODY(h_ps_madds1)
	{
		double c = roundTo25BitAccuracy(F(r->c).fp1);
		float s0 = (float)(F(r->a).fp0 * c + F(r->b).fp0);
		float s1 = (float)(F(r->a).fp1 * c + F(r->b).fp1);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_madds1 = Single<h_ps_madds1_b>;
	BODY(h_ps_muls0)
	{
		double c = roundTo25BitAccuracy(F(r->c).fp0);
		float s0 = (float)(F(r->a).fp0 * c);
		float s1 = (float)(F(r->a).fp1 * c);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_muls0 = Single<h_ps_muls0_b>;
	BODY(h_ps_muls1)
	{
		double c = roundTo25BitAccuracy(F(r->c).fp1);
		float s0 = (float)(F(r->a).fp0 * c);
		float s1 = (float)(F(r->a).fp1 * c);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_muls1 = Single<h_ps_muls1_b>;
	BODY(h_ps_sum0)
	{
		float s0 = (float)(F(r->a).fp0 + F(r->b).fp1);
		float s1 = (float)F(r->c).fp1;
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_sum0 = Single<h_ps_sum0_b>;
	BODY(h_ps_sum1)
	{
		float s0 = (float)F(r->c).fp0;
		float s1 = (float)(F(r->a).fp0 + F(r->b).fp1);
		F(r->d).fp0 = s0;
		F(r->d).fp1 = s1;
		return;
	}
	constexpr Handler h_ps_sum1 = Single<h_ps_sum1_b>;
	BODY(h_ps_mr) { F(r->d).fp0 = F(r->b).fp0; F(r->d).fp1 = F(r->b).fp1; return; }
	constexpr Handler h_ps_mr = Single<h_ps_mr_b>;
	BODY(h_ps_neg) { F(r->d).fp0 = -F(r->b).fp0; F(r->d).fp1 = -F(r->b).fp1; return; }
	constexpr Handler h_ps_neg = Single<h_ps_neg_b>;
	BODY(h_ps_abs) { F(r->d).fp0int = F(r->b).fp0int & ~(1ULL << 63); F(r->d).fp1int = F(r->b).fp1int & ~(1ULL << 63); return; }
	constexpr Handler h_ps_abs = Single<h_ps_abs_b>;
	BODY(h_ps_merge00) { double s0 = F(r->a).fp0, s1 = F(r->b).fp0; F(r->d).fp0 = s0; F(r->d).fp1 = s1; return; }
	constexpr Handler h_ps_merge00 = Single<h_ps_merge00_b>;
	BODY(h_ps_merge01) { double s0 = F(r->a).fp0, s1 = F(r->b).fp1; F(r->d).fp0 = s0; F(r->d).fp1 = s1; return; }
	constexpr Handler h_ps_merge01 = Single<h_ps_merge01_b>;
	BODY(h_ps_merge10) { double s0 = F(r->a).fp1, s1 = F(r->b).fp0; F(r->d).fp0 = s0; F(r->d).fp1 = s1; return; }
	constexpr Handler h_ps_merge10 = Single<h_ps_merge10_b>;
	BODY(h_ps_merge11) { double s0 = F(r->a).fp1, s1 = F(r->b).fp1; F(r->d).fp0 = s0; F(r->d).fp1 = s1; return; }
	constexpr Handler h_ps_merge11 = Single<h_ps_merge11_b>;


#define PAIR(name, first, second)                              \
	HANDLER(name)                                              \
	{                                                          \
		{ first }                                              \
		r = r + 1;                                             \
		{ second }                                             \
		[[clang::musttail]] return r[1].fn(r + 1, h, mem);     \
	}
#define OP_LWZ GPR(r->d) = ld32(mem, GPR(r->a) + r->imm);
#define OP_STW st32(mem, GPR(r->a) + r->imm, GPR(r->d));
#define OP_ADDI GPR(r->d) = GPR(r->a) + r->imm;
#define OP_MR GPR(r->a) = GPR(r->d);
#define OP_LFS { uint64 v = SingleToDouble(ld32(mem, GPR(r->a) + r->imm)); F(r->d).fp0int = v; F(r->d).fp1int = v; }
	PAIR(s_lwz_lwz, OP_LWZ, OP_LWZ)
	PAIR(s_stw_stw, OP_STW, OP_STW)
	PAIR(s_addi_addi, OP_ADDI, OP_ADDI)
	PAIR(s_mr_mr, OP_MR, OP_MR)
	PAIR(s_lfs_lfs, OP_LFS, OP_LFS)
	PAIR(s_lwz_addi, OP_LWZ, OP_ADDI)
	PAIR(s_stw_lwz, OP_STW, OP_LWZ)
	PAIR(s_mr_stw, OP_MR, OP_STW)
	PAIR(s_stw_mr, OP_STW, OP_MR)
#undef OP_LWZ
#undef OP_STW
#undef OP_ADDI
#undef OP_MR
#undef OP_LFS
#undef PAIR

	static Handler PairHandler(Handler a, Handler b)
	{
		if (a == h_lwz && b == h_lwz) return s_lwz_lwz;
		if (a == h_stw && b == h_stw) return s_stw_stw;
		if (a == h_addi && b == h_addi) return s_addi_addi;
		if (a == h_mr && b == h_mr) return s_mr_mr;
		if (a == h_lfs && b == h_lfs) return s_lfs_lfs;
		if (a == h_lwz && b == h_addi) return MUT(15) ? s_lwz_lwz : s_lwz_addi;
		if (a == h_stw && b == h_lwz) return s_stw_lwz;
		if (a == h_mr && b == h_stw) return s_mr_stw;
		if (a == h_stw && b == h_mr) return s_stw_mr;
		return nullptr;
	}

	enum class Kind
	{
		Normal,
		Exit,
	};

	struct Decoded
	{
		Handler fn;
		Kind kind;
		uint16 d = 0, a = 0, b = 0, c = 0;
		uint32 imm = 0;
		void* p0 = nullptr;
	};

	struct FusedForm
	{
		Handler seq[6];
		uint32 len;
		Handler fn;
	};

	template<Handler... Bs>
	constexpr FusedForm Form()
	{
		return {{Single<Bs>...}, sizeof...(Bs), Fused<Bs...>};
	}

	template<Handler X, Handler... Bs>
	constexpr FusedForm FormExit()
	{
		return {{Single<Bs>..., X}, sizeof...(Bs) + 1, FusedExit<X, Bs...>};
	}

	extern const FusedForm kFusedForms[];
	extern const uint32 kFusedFormCount;
	extern const FusedForm kFusedForms2[];
	extern const uint32 kFusedFormCount2;

	static Rec MakeRec(const Decoded& d, uint32 pc, uint32 ins)
	{
		Rec r{};
		r.fn = d.fn;
		r.d = d.d; r.a = d.a; r.b = d.b; r.c = d.c;
		r.imm = (d.fn == h_call || d.fn == x_hle) ? ins : d.imm;
		r.pc = pc;
		r.p0 = d.p0;
#if NWCI_PROFILE
		r.raw = ins;
#endif
		return r;
	}

	using StockFn = void (*)(PPCInterpreter_t*, uint32);

	static Decoded General() { return {h_general, Kind::Normal}; }
	static Decoded Ending() { return {x_general, Kind::Exit}; }
	static Decoded Call(StockFn f) { Decoded x{h_call, Kind::Normal}; x.p0 = (void*)f; return x; }

	template<Op OP>
	static Decoded Arith(uint32 ins, uint8 d, uint8 a, uint8 b)
	{
		Decoded x{(ins & 1) ? h_arith<OP, true> : h_arith<OP, false>, Kind::Normal};
		x.d = GprOffset(d); x.a = GprOffset(a); x.b = GprOffset(b);
		return x;
	}

	template<Op OP>
	static Decoded Logic(uint32 ins, uint8 s, uint8 a, uint8 b)
	{
		Decoded x{(ins & 1) ? h_logic<OP, true> : h_logic<OP, false>, Kind::Normal};
		x.d = GprOffset(s); x.a = GprOffset(a); x.b = OP == Op::SRAWI ? b : GprOffset(b);
		return x;
	}

	static Decoded Mem(Handler fn, uint8 d, uint8 a, uint32 imm, uint8 b = 0)
	{
		Decoded x{fn, Kind::Normal};
		x.d = GprOffset(d); x.a = GprOffset(a); x.b = GprOffset(b); x.imm = imm;
		return x;
	}

	static Decoded FpMem(Handler fn, uint8 d, uint8 a, uint32 imm)
	{
		Decoded x = Mem(fn, d, a, imm);
		x.d = FprOffset(d);
		return x;
	}

	static Decoded Indexed(Handler fn, uint16 dataOffset, uint8 a, uint8 b)
	{
		Decoded x{fn, Kind::Normal};
		x.d = dataOffset; x.a = BaseOffset(a); x.b = GprOffset(b);
		return x;
	}

	static Decoded Fp(Handler fn, uint32 ins)
	{
		Decoded x{fn, Kind::Normal};
		uint32 d = (ins >> 21) & 31;
		x.d = fn == h_fcmpu ? CrOffset(d) : FprOffset(d);
		x.a = FprOffset((ins >> 16) & 31);
		x.b = FprOffset((ins >> 11) & 31);
		x.c = FprOffset((ins >> 6) & 31);
		return x;
	}

	static Decoded DecodeOp31(uint32 ins, uint8 d, uint8 a, uint8 b)
	{
		uint32 xo = (ins >> 1) & 0x3FF;
		switch (xo)
		{
		case 0: { Decoded x{h_cmpw, Kind::Normal}; x.d = CrOffset(d & ~3u); x.a = GprOffset(a); x.b = GprOffset(b); return x; }
		case 32: { Decoded x{h_cmplw, Kind::Normal}; x.d = CrOffset(d & ~3u); x.a = GprOffset(a); x.b = GprOffset(b); return x; }
		case 266: return Arith<Op::ADD>(ins, d, a, b);
		case 40: return Arith<Op::SUBF>(ins, d, a, b);
		case 235: return Arith<Op::MULLW>(ins, d, a, b);
		case 75: case 587: return Arith<Op::MULHW>(ins, d, a, b);
		case 11: case 523: return Arith<Op::MULHWU>(ins, d, a, b);
		case 491: return Arith<Op::DIVW>(ins, d, a, b);
		case 459: return Arith<Op::DIVWU>(ins, d, a, b);
		case 104: return Arith<Op::NEG>(ins, d, a, b);
		case 10: return Arith<Op::ADDC>(ins, d, a, b);
		case 8: return Arith<Op::SUBFC>(ins, d, a, b);
		case 138: return Arith<Op::ADDE>(ins, d, a, b);
		case 136: return Arith<Op::SUBFE>(ins, d, a, b);
		case 202: return Arith<Op::ADDZE>(ins, d, a, b);
		case 200: return Arith<Op::SUBFZE>(ins, d, a, b);
		case 234: return Arith<Op::ADDME>(ins, d, a, b);
		case 232: return Arith<Op::SUBFME>(ins, d, a, b);
		case 28: return Logic<Op::AND>(ins, d, a, b);
		case 60: return Logic<Op::ANDC>(ins, d, a, b);
		case 444:
			if (d == b && !(ins & 1))
			{
				Decoded x{h_mr, Kind::Normal};
				x.d = GprOffset(d); x.a = GprOffset(a);
				return x;
			}
			return Logic<Op::OR>(ins, d, a, b);
		case 412: return Logic<Op::ORC>(ins, d, a, b);
		case 316: return Logic<Op::XOR>(ins, d, a, b);
		case 124: return Logic<Op::NOR>(ins, d, a, b);
		case 476: return Logic<Op::NAND>(ins, d, a, b);
		case 284: return Logic<Op::EQV>(ins, d, a, b);
		case 24: return Logic<Op::SLW>(ins, d, a, b);
		case 536: return Logic<Op::SRW>(ins, d, a, b);
		case 792: return Logic<Op::SRAW>(ins, d, a, b);
		case 824: return Logic<Op::SRAWI>(ins, d, a, b);
		case 954: return Logic<Op::EXTSB>(ins, d, a, b);
		case 922: return Logic<Op::EXTSH>(ins, d, a, b);
		case 26: return Logic<Op::CNTLZW>(ins, d, a, b);
		case 23: return Indexed(h_lwzx, GprOffset(d), a, b);
		case 87: return Indexed(h_lbzx, GprOffset(d), a, b);
		case 279: return Indexed(h_lhzx, GprOffset(d), a, b);
		case 343: return Indexed(h_lhax, GprOffset(d), a, b);
		case 151: return Indexed(h_stwx, GprOffset(d), a, b);
		case 215: return Indexed(h_stbx, GprOffset(d), a, b);
		case 407: return Indexed(h_sthx, GprOffset(d), a, b);
		case 535: return Indexed(h_lfsx, FprOffset(d), a, b);
		case 599: return Indexed(h_lfdx, FprOffset(d), a, b);
		case 663: return Indexed(h_stfsx, FprOffset(d), a, b);
		case 727: return Indexed(h_stfdx, FprOffset(d), a, b);
		case 339:
		{
			uint32 spr = a | (b << 5);
			if (spr == SPR_LR) { Decoded x{h_mflr, Kind::Normal}; x.d = GprOffset(d); return x; }
			if (spr == SPR_CTR) { Decoded x{h_mfctr, Kind::Normal}; x.d = GprOffset(d); return x; }
			if (spr >= SPR_UGQR0 && spr <= SPR_UGQR7) { Decoded x{h_mfgqr, Kind::Normal}; x.d = GprOffset(d); x.c = GqrOffset(spr - SPR_UGQR0); return x; }
			if (spr == SPR_XER) { Decoded x{h_mfxer, Kind::Normal}; x.d = GprOffset(d); return x; }
			return General();
		}
		case 467:
		{
			uint32 spr = a | (b << 5);
			if (spr == SPR_LR) { Decoded x{h_mtlr, Kind::Normal}; x.d = GprOffset(d); return x; }
			if (spr == SPR_CTR) { Decoded x{h_mtctr, Kind::Normal}; x.d = GprOffset(d); return x; }
			if (spr >= SPR_UGQR0 && spr <= SPR_UGQR7) { Decoded x{h_mtgqr, Kind::Normal}; x.d = GprOffset(d); x.c = GqrOffset(spr - SPR_UGQR0); return x; }
			if (spr == SPR_XER) { Decoded x{h_mtxer, Kind::Normal}; x.d = GprOffset(d); return x; }
			return General();
		}
		case 19: { Decoded x{h_mfcr, Kind::Normal}; x.d = GprOffset(d); return x; }
		case 144: return Call(PPCInterpreter_MTCRF);
		case 512: return Call(PPCInterpreter_MCRXR);
		case 278: return Call(PPCInterpreter_DCBT);
		case 54: case 86: return Indexed(h_dcbflush, 0, a, b);
		case 183: return Indexed(h_stwux, GprOffset(d), a, b);
		case 662: return Indexed(h_stwbrx, GprOffset(d), a, b);
		case 983: return Indexed(h_stfiwx, FprOffset(d), a, b);
		case 470: return Call(PPCInterpreter_DCBI);
		case 1014: return General();
		case 854: return Call(PPCInterpreter_EIEIO);
		case 598: return Call(PPCInterpreter_SYNC);
		case 4: case 146: return Ending();
		case 982: { Decoded x{x_icbi, Kind::Exit}; x.a = BaseOffset(a); x.b = GprOffset(b); return x; }
		case 20: case 150: case 55: case 83: case 119: case 210: case 247: case 306: case 311: case 371:
		case 375: case 439: case 520: case 522: case 533: case 534: case 552: case 566: case 567: case 595: case 597:
		case 616: case 631: case 648: case 650: case 661: case 695: case 712: case 714: case 725: case 744:
		case 746: case 747: case 759: case 778: case 790: case 918: case 971: case 1003:
			return General();
		default:
			return Ending();
		}
	}

	static Decoded DecodeOp4(uint32 ins)
	{
		uint32 x5 = (ins >> 1) & 31, y = (ins >> 6) & 31;
		switch (x5)
		{
		case 0:
			if (y == 0) return Call(PPCInterpreter_PS_CMPU0);
			if (y == 1) return Call(PPCInterpreter_PS_CMPO0);
			if (y == 2) return Call(PPCInterpreter_PS_CMPU1);
			return Ending();
		case 6: case 7: return General();
		case 8:
			if (y == 1) return Fp(h_ps_neg, ins);
			if (y == 2) return Fp(h_ps_mr, ins);
			if (y == 4) return Call(PPCInterpreter_PS_NABS);
			if (y == 8) return Fp(h_ps_abs, ins);
			return Ending();
		case 10: return Fp(h_ps_sum0, ins);
		case 11: return Fp(h_ps_sum1, ins);
		case 12: return Fp(h_ps_muls0, ins);
		case 13: return Fp(h_ps_muls1, ins);
		case 14: return Fp(h_ps_madds0, ins);
		case 15: return Fp(h_ps_madds1, ins);
		case 16:
			if (y == 16) return Fp(h_ps_merge00, ins);
			if (y == 17) return Fp(h_ps_merge01, ins);
			if (y == 18) return Fp(h_ps_merge10, ins);
			if (y == 19) return Fp(h_ps_merge11, ins);
			return Ending();
		case 18: return Call(PPCInterpreter_PS_DIV);
		case 20: return Fp(h_ps_sub, ins);
		case 21: return Fp(h_ps_add, ins);
		case 22: return Call(PPCInterpreter_DCBZL);
		case 23: return Call(PPCInterpreter_PS_SEL);
		case 24: return Call(PPCInterpreter_PS_RES);
		case 25: return Fp(h_ps_mul, ins);
		case 26: return Call(PPCInterpreter_PS_RSQRTE);
		case 28: return Call(PPCInterpreter_PS_MSUB);
		case 29: return Fp(h_ps_madd, ins);
		case 30: return Call(PPCInterpreter_PS_NMSUB);
		case 31: return Call(PPCInterpreter_PS_NMADD);
		default: return Ending();
		}
	}

	static Decoded DecodeOp59(uint32 ins)
	{
		switch ((ins >> 1) & 31)
		{
		case 18: return Fp(h_fdivs, ins);
		case 20: return Fp(h_fsubs, ins);
		case 21: return Fp(h_fadds, ins);
		case 24: return Call(PPCInterpreter_FRES);
		case 25: return Fp(h_fmuls, ins);
		case 28: return Fp(h_fmsubs, ins);
		case 29: return Fp(h_fmadds, ins);
		case 30: return Fp(h_fnmsubs, ins);
		case 31: return Fp(h_fnmadds, ins);
		default: return Ending();
		}
	}

	static Decoded DecodeOp63(uint32 ins)
	{
		switch ((ins >> 1) & 31)
		{
		case 0: return Fp(h_fcmpu, ins);
		case 12: return Fp(h_frsp, ins);
		case 15: return Fp(h_fctiwz, ins);
		case 18: return Fp(h_fdiv, ins);
		case 20: return Fp(h_fsub, ins);
		case 21: return Fp(h_fadd, ins);
		case 23: return Call(PPCInterpreter_FSEL);
		case 25: return Fp(h_fmul, ins);
		case 26: return Call(PPCInterpreter_FRSQRTE);
		case 28: return Fp(h_fmsub, ins);
		case 29: return Fp(h_fmadd, ins);
		case 30: return Fp(h_fnmsub, ins);
		case 31: return Fp(h_fnmadd, ins);
		default:
			switch ((ins >> 1) & 0x3FF)
			{
			case 14: return Call(PPCInterpreter_FCTIW);
			case 32: return Call(PPCInterpreter_FCMPO);
			case 38: return Call(PPCInterpreter_MTFSB1X);
			case 40: return Fp(h_fneg, ins);
			case 72: return Fp(h_fmr, ins);
			case 136: return Fp(h_fnabs, ins);
			case 264: return Fp(h_fabs, ins);
			case 583: return Call(PPCInterpreter_MFFS);
			case 711: return Call(PPCInterpreter_MTFSF);
			default: return {h_nop, Kind::Normal};
			}
		}
	}

	static bool PeekWords(uint32 addr, uint32* out, uint32 count)
	{
		vm_size_t got = 0;
		if (vm_read_overwrite(mach_task_self(), (vm_address_t)(memory_base + addr), count * 4, (vm_address_t)out, &got) != KERN_SUCCESS ||
			got != count * 4)
			return false;
		for (uint32 i = 0; i < count; i++)
			out[i] = __builtin_bswap32(out[i]);
		return true;
	}

	static HLECALL ResolveHleGetter(uint32 callTarget, uint32& stubAddr, uint8& viaCtr, uint8& viaReg)
	{
		stubAddr = callTarget;
		uint32 w[4];
		if (!PeekWords(stubAddr, w, 4))
			return nullptr;
		uint32 stub = w[0];
		if ((stub >> 26) == 18 && !(stub & 1))
		{
			uint32 li2 = stub & 0x03FFFFFC;
			if (li2 & 0x02000000)
				li2 |= 0xFC000000;
			stubAddr = (stub & 2) ? li2 : stubAddr + li2;
			if (!PeekWords(stubAddr, w, 4))
				return nullptr;
			stub = w[0];
		}
		viaCtr = 0;
		viaReg = 0;
		{
			uint32 w0 = stub, w1 = w[1], w2 = w[2], w3 = w[3];
			uint32 rx = (w0 >> 21) & 31;
			auto firstOp = [&](uint32 w, uint32& v) {
				uint32 op = w >> 26, a = (w >> 16) & 31, imm = w & 0xFFFF;
				if (((w >> 21) & 31) != rx || a != 0)
					return false;
				if (op == 14) { v = (uint32)(sint32)(sint16)imm; return true; }
				if (op == 15) { v = imm << 16; return true; }
				return false;
			};
			auto secondOp = [&](uint32 w, uint32& v) {
				uint32 op = w >> 26, a = (w >> 16) & 31, imm = w & 0xFFFF;
				if (((w >> 21) & 31) != rx || a != rx)
					return false;
				if (op == 14) { v += (uint32)(sint32)(sint16)imm; return true; }
				if (op == 15) { v += imm << 16; return true; }
				if (op == 24) { v |= imm; return true; }
				return false;
			};
			uint32 target = 0;
			if (rx != 0 && firstOp(w0, target) && secondOp(w1, target) && w2 == (0x7C0903A6u | (rx << 21)) && w3 == 0x4E800420u)
			{
				if (!PeekWords(target, w, 1))
					return nullptr;
				stubAddr = target;
				stub = w[0];
				viaCtr = 1;
				viaReg = (uint8)rx;
			}
		}
		if ((stub >> 26) == 1 && NWLab_HleInlineable(stub & 0xFFFF))
			return PPCInterpreter_getHLECall(stub & 0xFFFF);
		return nullptr;
	}

	static Decoded Decode(uint32 ins, uint32 pc)
	{
		uint32 op = ins >> 26;
		uint8 d = (ins >> 21) & 31, a = (ins >> 16) & 31, b = (ins >> 11) & 31;
		uint32 simm = (uint32)(sint32)(sint16)(ins & 0xFFFF);
		uint32 uimm = ins & 0xFFFF;
		switch (op)
		{
		case 1: return {x_hle, Kind::Exit};
		case 4: return DecodeOp4(ins);
		case 7: return Mem(h_mulli, d, a, simm);
		case 8: return Mem(h_subfic, d, a, simm);
		case 10: { Decoded x{h_cmplwi, Kind::Normal}; x.d = CrOffset(d & ~3u); x.a = GprOffset(a); x.imm = uimm; return x; }
		case 11: { Decoded x{h_cmpwi, Kind::Normal}; x.d = CrOffset(d & ~3u); x.a = GprOffset(a); x.imm = simm; return x; }
		case 12: return Mem(h_addic<false>, d, a, simm);
		case 13: return Mem(h_addic<true>, d, a, simm);
		case 14: return a ? Mem(h_addi, d, a, simm) : Mem(h_li, d, 0, simm);
		case 15: return a ? Mem(h_addi, d, a, uimm << 16) : Mem(h_li, d, 0, uimm << 16);
		case 16:
		{
			uint32 bo = d, bi = a;
			uint32 target = (ins & 2) ? (uint32)(sint32)(sint16)(ins & 0xFFFC) : pc + (uint32)(sint32)(sint16)(ins & 0xFFFC);
			uint32 lk = ins & 1;
			Decoded x{x_bc, Kind::Exit};
			x.d = bo; x.a = CrOffset(bi); x.c = lk; x.imm = target;
			if (!lk)
			{
				uint32 n = bo & ~1u;
				if (n == 12 || n == 4)
				{
					x.fn = x_bc_cr;
					x.b = (n == 12) ? 1 : 0;
				}
				else if (n == 16)
					x.fn = x_bdnz;
				else if ((bo & 20) == 20)
					x.fn = x_b;
			}
			else if ((bo & 20) == 20)
				x.fn = x_bl;
			return x;
		}
		case 18:
		{
			uint32 li = ins & 0x03FFFFFC;
			if (li & 0x02000000)
				li |= 0xFC000000;
			Decoded x{(ins & 1) ? x_bl : x_b, Kind::Exit};
			x.imm = (ins & 2) ? li : pc + li;
			if (g_nwHleInline)
			{
				uint32 stubAddr;
				uint8 viaCtr, viaReg;
				if (HLECALL fn = ResolveHleGetter(x.imm, stubAddr, viaCtr, viaReg))
				{
					Decoded y{(ins & 1) ? h_hle_inline : x_hle_tail, (ins & 1) ? Kind::Normal : Kind::Exit};
					y.imm = stubAddr;
					y.c = viaCtr;
					y.b = GprOffset(viaReg);
					y.p0 = (void*)fn;
					return y;
				}
			}
			return x;
		}
		case 19:
		{
			uint32 xo = (ins >> 1) & 0x3FF;
			switch (xo)
			{
			case 0: return Call(PPCInterpreter_MCRF);
			case 16:
			{
				Decoded x{x_bclr, Kind::Exit};
				x.d = d; x.a = CrOffset(a); x.c = ins & 1;
				if ((d & 20) == 20)
					x.fn = (ins & 1) ? x_blrl : x_blr;
				return x;
			}
			case 528:
			{
				Decoded x{x_bcctr, Kind::Exit};
				x.d = d; x.a = CrOffset(a); x.c = ins & 1;
				if ((d & 16) == 16)
					x.fn = (ins & 1) ? x_bctrl : x_bctr;
				return x;
			}
			case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449:
			{
				Decoded x{h_crop, Kind::Normal};
				x.d = CrOffset(d); x.a = CrOffset(a); x.b = CrOffset(b);
				x.c = xo == 33 ? 0 : xo == 129 ? 1 : xo == 193 ? 2 : xo == 225 ? 3 : xo == 257 ? 4 : xo == 289 ? 5 : xo == 417 ? 6 : 7;
				return x;
			}
			default: return Ending();
			}
		}
		case 20: { Decoded x = Mem((ins & 1) ? h_rlwimi<true> : h_rlwimi<false>, d, a, ppc_mask((ins >> 6) & 31, (ins >> 1) & 31)); x.b = b; return x; }
		case 21: { Decoded x = Mem((ins & 1) ? h_rlwinm<true> : h_rlwinm<false>, d, a, ppc_mask((ins >> 6) & 31, (ins >> 1) & 31)); x.b = b; return x; }
		case 23: { Decoded x = Mem((ins & 1) ? h_rlwnm<true> : h_rlwnm<false>, d, a, ppc_mask((ins >> 6) & 31, (ins >> 1) & 31), b); return x; }
		case 24:
			if (ins == 0x60000000)
				return {h_nop, Kind::Normal};
			return Mem(h_ori, d, a, uimm);
		case 25: return Mem(h_ori, d, a, uimm << 16);
		case 26: return Mem(h_xori, d, a, uimm);
		case 27: return Mem(h_xori, d, a, uimm << 16);
		case 28: return Mem(h_andi_, d, a, uimm);
		case 29: return Mem(h_andi_, d, a, uimm << 16);
		case 31: return DecodeOp31(ins, d, a, b);
		case 32: return a ? Mem(h_lwz, MUT(19) ? (d ^ 1) : d, a, simm) : General();
		case 33: return a ? Mem(h_lwzu, d, a, simm) : General();
		case 34: return a ? Mem(h_lbz, d, a, simm) : General();
		case 35: return a ? Mem(h_lbzu, d, a, simm) : General();
		case 36: return (a || MUT(4)) ? Mem(h_stw, d, a, simm) : General();
		case 37: return a ? Mem(h_stwu, d, a, simm) : General();
		case 38: return a ? Mem(h_stb, d, a, simm) : General();
		case 39: return a ? Mem(h_stbu, d, a, simm) : General();
		case 40: return a ? Mem(h_lhz, d, a, simm) : General();
		case 41: return a ? Mem(h_lhzu, d, a, simm) : General();
		case 42: return a ? Mem(h_lha, d, a, simm) : General();
		case 43: return a ? Mem(h_lhau, d, a, simm) : General();
		case 44: return a ? Mem(h_sth, d, a, simm) : General();
		case 45: return a ? Mem(h_sthu, d, a, simm) : General();
		case 46: case 47:
		{
			Decoded x{op == 46 ? h_lmw : h_stmw, Kind::Normal};
			x.d = GprOffset(d); x.a = BaseOffset(a); x.imm = simm;
			return x;
		}
		case 48: return a ? FpMem(h_lfs, d, a, simm) : General();
		case 50: return a ? FpMem(h_lfd, d, a, simm) : General();
		case 52: return a ? FpMem(h_stfs, d, a, simm) : General();
		case 54: return a ? FpMem(h_stfd, d, a, simm) : General();
		case 56: case 60:
		{
			Decoded x{op == 56 ? h_psq_l : h_psq_st, Kind::Normal};
			x.d = FprOffset(d); x.a = BaseOffset(a); x.b = GqrOffset((ins >> 12) & 7); x.c = (ins >> 15) & 1;
			x.imm = (uint32)(((sint32)(ins << 20)) >> 20);
			return x;
		}
		case 49: return a ? FpMem(h_lfsu, d, a, simm) : General();
		case 51: return a ? FpMem(h_lfdu, d, a, simm) : General();
		case 53: return a ? FpMem(h_stfsu, d, a, simm) : General();
		case 55: return a ? FpMem(h_stfdu, d, a, simm) : General();
		case 57: case 61:
			return General();
		case 59: return DecodeOp59(ins);
		case 63: return DecodeOp63(ins);
		default:
			return Ending();
		}
	}

	constexpr uint32 kMaxBlock = 128;

	template<const FusedForm* kForms, const uint32* kCount>
	static void ChooseFused(const Decoded* ds, uint32 n, Handler* fused)
	{
		static std::vector<std::pair<Handler, uint32>> index;
		if (index.empty())
		{
			for (uint32 k = 0; k < *kCount; k++)
				index.push_back({kForms[k].seq[0], k});
			std::sort(index.begin(), index.end(), [](auto& x, auto& y) { return (uintptr_t)x.first < (uintptr_t)y.first; });
		}
		uint32 cost[kMaxBlock + 2];
		uint32 pick[kMaxBlock + 1];
		cost[n] = 0;
		for (uint32 i = n; i-- > 0;)
		{
			cost[i] = cost[i + 1] + 1;
			pick[i] = ~0u;
			auto lo = std::lower_bound(index.begin(), index.end(), ds[i].fn, [](auto& x, Handler f) { return (uintptr_t)x.first < (uintptr_t)f; });
			for (auto it = lo; it != index.end() && it->first == ds[i].fn; ++it)
			{
				const FusedForm& f = kForms[it->second];
				if (f.len > n - i)
					continue;
				bool match = true;
				for (uint32 k = 1; k < f.len && match; k++)
					match = (ds[i + k].fn == f.seq[k] || (MUT(25) && k + 1 == f.len)) && ds[i + k - 1].kind == Kind::Normal;
				if (!match)
					continue;
				uint32 c = cost[i + f.len] + 1;
				if (c < cost[i] || (c == cost[i] && pick[i] != ~0u && f.len > kForms[pick[i]].len))
				{
					cost[i] = c;
					pick[i] = it->second;
				}
			}
		}
		for (uint32 i = 0; i < n;)
		{
			if (pick[i] == ~0u)
			{
				fused[i++] = nullptr;
				continue;
			}
			const FusedForm& f = kForms[pick[i]];
			fused[i] = f.fn;
			for (uint32 k = 1; k < f.len; k++)
				fused[i + k] = nullptr;
			i += f.len;
		}
	}

#ifdef NW_WIIU_MEASURE
	struct FusedSite
	{
		Rec* rec;
		Handler plain;
		Handler fused;
	};
	std::vector<FusedSite> s_fusedSites;
	bool s_fusedLive = true;

	void SetFusedLive(bool on)
	{
		std::lock_guard _l(s_lock);
		s_fusedLive = on;
		for (FusedSite& f : s_fusedSites)
			__atomic_store_n(&f.rec->fn, on ? f.fused : f.plain, __ATOMIC_RELEASE);
	}
#endif

	static void ChooseFusedTable(uint32 table, const Decoded* ds, uint32 n, Handler* fused)
	{
		if (table == 1)
			ChooseFused<kFusedForms, &kFusedFormCount>(ds, n, fused);
		else
			ChooseFused<kFusedForms2, &kFusedFormCount2>(ds, n, fused);
	}

	Block* Compile(uint32 pc)
	{
		std::lock_guard _l(s_lock);
		if (Block* existing = Lookup(pc))
			return existing;
		uint8* mem = memory_base;
		Decoded ds[kMaxBlock + 1];
		uint32 n = 0;
		bool ended = false;
		bool hleInBlock = false;
		while (n < kMaxBlock)
		{
			uint32 at = pc + n * 4;
			if (n > 0 && (at & 0xFFF) == 0)
				break;
			uint32 ins = ld32(mem, at);
			ds[n] = Decode(ins, at);
			n++;
			hleInBlock |= ds[n - 1].fn == h_hle_inline;
			if (g_nwSideExits && !hleInBlock && n < kMaxBlock && ((at + 4) & 0xFFF) != 0)
			{
				Decoded& x = ds[n - 1];
				Handler side = x.fn == x_bc_cr ? s_bc_cr : x.fn == x_bdnz ? s_bdnz : x.fn == x_bc ? s_bc : nullptr;
				if (side)
				{
					x.fn = side;
					x.kind = Kind::Normal;
					continue;
				}
			}
			if (ds[n - 1].kind == Kind::Exit)
			{
				ended = true;
				break;
			}
		}
		if (ended && n >= 2 && ds[n - 1].fn == x_bc_cr)
		{
			Decoded& c = ds[n - 2];
			Decoded& br = ds[n - 1];
			int k = c.fn == h_cmpwi ? 0 : c.fn == h_cmplwi ? 1 : c.fn == h_cmpw ? 2 : c.fn == h_cmplw ? 3 : -1;
			if (k >= 0 && (uint32)(br.a & ~3) == c.d)
			{
				static const Handler fusedFns[4] = {x_cmp_bc<0>, x_cmp_bc<1>, x_cmp_bc<2>, x_cmp_bc<3>};
				c.fn = fusedFns[k];
				c.c = br.a & 3;
			}
		}
		if (g_nwSuperInstr)
		{
			for (uint32 i = 0; i + 1 < n; i++)
			{
				if (ds[i].kind != Kind::Normal || ds[i + 1].kind != Kind::Normal)
					continue;
				if (Handler f = PairHandler(ds[i].fn, ds[i + 1].fn))
				{
					ds[i].fn = f;
					i++;
				}
			}
		}
		if (g_nwSideExits)
		{
			for (uint32 i = 0; i < n; i++)
			{
				Decoded& x = ds[i];
				uint16 after = (uint16)(n - (i + 1));
				if (x.fn == s_bc_cr || x.fn == s_bdnz)
					x.d = after;
				else if (x.fn == s_bc)
					x.b = after;
				if (x.fn == s_bc_cr && i >= 1)
				{
					Decoded& c = ds[i - 1];
					int k = c.fn == h_cmpwi ? 0 : c.fn == h_cmplwi ? 1 : c.fn == h_cmpw ? 2 : c.fn == h_cmplw ? 3 : -1;
					if (k >= 0 && (uint32)(x.a & ~3) == c.d)
					{
						static const Handler sideFns[4] = {s_cmp_bc<0>, s_cmp_bc<1>, s_cmp_bc<2>, s_cmp_bc<3>};
						c.fn = sideFns[k];
						c.c = x.a & 3;
					}
				}
			}
		}
		Handler fused[kMaxBlock + 1];
		bool fuse = g_nwFusedRecords;
		if (fuse)
			ChooseFusedTable(g_nwFusedTable, ds, n, fused);
		uint32 recCount = ended ? n : n + 1;
		Block* b = (Block*)ArenaAlloc(offsetof(Block, recs) + sizeof(Rec) * recCount);
		b->start = pc;
		b->end = pc + n * 4;
		b->count = n;
		b->recCount = recCount;
		b->dead = 0;
		b->execs = 0;
		for (uint32 i = 0; i < n; i++)
		{
			uint32 at = pc + i * 4;
			b->recs[i] = MakeRec(ds[i], at, ld32(mem, at));
			if (fuse && fused[i])
				b->recs[i].fn = fused[i];
		}
		if (!ended)
		{
			Rec& r = b->recs[n];
			memset(&r, 0, sizeof(r));
			r.fn = x_fall;
			r.pc = pc + n * 4;
		}
		uint32 pageIndex = pc >> kPageShift;
		Block** page = s_pages[pageIndex].load(std::memory_order_relaxed);
		if (!page)
		{
			page = (Block**)calloc(kPageEntries, sizeof(Block*));
			s_pages[pageIndex].store(page, std::memory_order_release);
		}
		__atomic_store_n(&page[(pc >> 2) & (kPageEntries - 1)], b, __ATOMIC_RELEASE);
		s_blocks.push_back(b);
#ifdef NW_WIIU_MEASURE
		if (fuse)
			for (uint32 i = 0; i < n; i++)
				if (fused[i])
				{
					s_fusedSites.push_back({&b->recs[i], ds[i].fn, fused[i]});
					if (!s_fusedLive)
						b->recs[i].fn = ds[i].fn;
				}
#endif
		return b;
	}

	static bool IsExitLinkField(const Rec& r)
	{
		return r.fn == x_b || r.fn == x_bl || r.fn == x_bc || r.fn == x_bc_cr || r.fn == x_bdnz || r.fn == x_fall ||
			r.fn == s_bc || r.fn == s_bc_cr || r.fn == s_bdnz ||
			r.fn == x_bclr || r.fn == x_bcctr;
	}

	void InvalidateRange(uint32 start, uint32 end)
	{
		std::lock_guard _l(s_lock);
		bool any = false;
		for (uint32 p = start >> kPageShift; p <= ((end - 1) >> kPageShift) && p < (1u << (32 - kPageShift)); p++)
			if (s_pages[p].load(std::memory_order_relaxed))
				any = true;
		if (!any && start >= (1u << kPageShift) && s_pages[(start >> kPageShift) - 1].load(std::memory_order_relaxed))
			any = true;
		if (!any)
			return;
		std::vector<Block*> keep;
		keep.reserve(s_blocks.size());
		bool removed = false;
		for (Block* b : s_blocks)
		{
			if (b->start < end && b->end > start)
			{
				b->dead = 1;
				Block** page = s_pages[b->start >> kPageShift].load(std::memory_order_relaxed);
				Block** slot = &page[(b->start >> 2) & (kPageEntries - 1)];
				if (*slot == b)
					__atomic_store_n(slot, (Block*)nullptr, __ATOMIC_RELEASE);
				removed = true;
			}
			else
				keep.push_back(b);
		}
		if (!removed)
			return;
		s_blocks.swap(keep);
		for (Block* b : s_blocks)
		{
			for (uint32 i = 0; i < b->recCount; i++)
			{
				Rec* r = &b->recs[i];
				if (!IsExitLinkField(*r))
					continue;
				if (r->p0 && ((Block*)r->p0)->dead)
					__atomic_store_n(&r->p0, (void*)nullptr, __ATOMIC_RELEASE);
				if (r->p1 && ((Block*)r->p1)->dead)
					__atomic_store_n(&r->p1, (void*)nullptr, __ATOMIC_RELEASE);
			}
		}
	}

	void RunSlice(PPCInterpreter_t* h)
	{
		uint8* mem = memory_base;
		h->cachedBlockState = nullptr;
		while (h->remainingCycles > 0)
		{
			uint32 pc = h->instructionPointer;
			Block* b = Lookup(pc);
			if (!b)
				b = Compile(pc);
			if (void** slot = (void**)h->cachedBlockState)
			{
				h->cachedBlockState = nullptr;
				__atomic_store_n(slot, (void*)b, __ATOMIC_RELEASE);
			}
			h->remainingCycles -= b->count;
			NWCI_COUNT(h->guestInstructionCount += b->count);
			NWCI_PROF_EXEC(b);
			b->recs[0].fn(b->recs, h, mem);
		}
		h->cachedBlockState = nullptr;
		h->remainingCycles -= 1;
	}

	void ResetAll()
	{
		std::lock_guard _l(s_lock);
		for (auto& p : s_pages)
		{
			Block** page = p.load(std::memory_order_relaxed);
			if (page)
			{
				p.store(nullptr, std::memory_order_relaxed);
				free(page);
			}
		}
		s_blocks.clear();
		for (auto& c : s_arenaChunks)
			munmap(c.first, c.second);
		s_arenaChunks.clear();
		s_arenaCur = s_arenaEnd = nullptr;
	}

	void Reset()
	{
		std::lock_guard _l(s_lock);
		for (auto& p : s_pages)
		{
			Block** page = p.load(std::memory_order_relaxed);
			if (page)
			{
				p.store(nullptr, std::memory_order_relaxed);
				free(page);
			}
		}
		s_blocks.clear();
	}

	const FusedForm kFusedForms[] = {
		FormExit<x_blr, h_lwz_b, h_mtlr_b, h_addi_b>(),
		FormExit<x_cmp_bc<3>, h_lwz_b>(),
		FormExit<x_cmp_bc<0>, h_lwz_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_mr_b>(),
		FormExit<x_bc_cr, h_rlwinm_b<true>>(),
		FormExit<x_cmp_bc<3>, h_addi_b, h_rlwinm_b<false>, h_lwzx_b>(),
		FormExit<x_bl, h_mr_b, h_mr_b>(),
		FormExit<x_bc_cr, h_fcmpu_b>(),
		FormExit<x_bl, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_stw_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_psq_l_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_sub_b, h_psq_st_b>(),
		FormExit<x_blr, h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_logic_b<(Op)27, false>, h_rlwinm_b<false>, h_lwzx_b, h_subfic_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		FormExit<x_bl, h_addi_b, h_mr_b>(),
		Form<h_lwz_b, h_lfs_b, h_mtlr_b, h_lwz_b>(),
		FormExit<x_bc_cr, h_addic_b<true>, h_addi_b, h_addi_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b>(),
		FormExit<x_bl, h_mr_b>(),
		Form<h_logic_b<(Op)27, false>, h_lwz_b, h_rlwinm_b<false>, h_lwzx_b>(),
		Form<h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b>(),
		FormExit<x_cmp_bc<3>, h_lbzu_b, h_lbzu_b>(),
		FormExit<x_bc_cr, h_lfs_b, h_fcmpu_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b>(),
		Form<h_lwz_b, h_rlwinm_b<false>, h_lwz_b, h_lwzx_b>(),
		Form<h_psq_l_b, h_ps_muls0_b, h_psq_l_b>(),
		FormExit<x_bc_cr, h_lwz_b, h_rlwinm_b<true>>(),
		FormExit<x_bl, h_addi_b>(),
		FormExit<x_bdnz, h_addi_b, h_addi_b>(),
		FormExit<x_bclr, h_lwz_b, h_cmplw_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_li_b>(),
		FormExit<x_bdnz, h_addi_b, h_psq_st_b, h_addi_b>(),
		FormExit<x_bc_cr, h_stfsx_b, h_cmpwi_b, h_stfsx_b>(),
		FormExit<x_blr, h_addi_b>(),
		FormExit<x_bctr, h_li_b, h_addi_b, h_mtctr_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_arith_b<(Op)0, false>>(),
		FormExit<x_blr, h_addi_b, h_fadds_b>(),
		FormExit<x_cmp_bc<0>, h_lbz_b>(),
		Form<h_mulli_b, h_lwz_b, h_arith_b<(Op)0, false>>(),
		FormExit<x_bc_cr, h_cmplw_b, h_addi_b>(),
		FormExit<x_bc_cr, h_stw_b>(),
		Form<h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b>(),
		FormExit<x_bc_cr, h_li_b, h_lfs_b, h_fcmpu_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtctr_b, h_mr_b>(),
		Form<h_stwu_b, h_stmw_b, h_mflr_b>(),
		Form<h_lwz_b, h_lwz_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_addi_b>(),
		Form<h_lwz_b, h_li_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b, h_mtlr_b>(),
		Form<h_stw_b, h_lwz_b, h_stw_b, h_lwz_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_addi_b, h_addi_b>(),
		FormExit<x_bc_cr, h_addi_b, h_cmpw_b, h_addi_b>(),
		Form<h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_lwz_b, h_addi_b, h_mtlr_b, h_mr_b>(),
		FormExit<x_bc_cr, h_lfs_b>(),
		Form<h_lfs_b, h_fsubs_b, h_fsubs_b>(),
		Form<h_fmuls_b, h_fmuls_b, h_fsubs_b, h_fcmpu_b>(),
		Form<h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b>(),
		FormExit<x_cmp_bc<0>, h_lhz_b>(),
		Form<h_lfs_b, h_fsubs_b, h_lfs_b>(),
		FormExit<x_bc_cr, h_mr_b>(),
		Form<h_lwz_b, h_rlwinm_b<false>>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b, h_lfs_b>(),
		Form<h_lfs_b, h_li_b, h_lfs_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfs_b>(),
		Form<h_arith_b<(Op)0, false>, h_rlwinm_b<false>, h_rlwinm_b<false>, h_lfsx_b>(),
		Form<h_addi_b, h_addi_b, h_addi_b>(),
		Form<h_rlwinm_b<false>, h_rlwinm_b<false>>(),
		FormExit<x_blr, h_lwz_b, h_addi_b>(),
		Form<h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b>(),
		Form<h_rlwinm_b<false>, h_arith_b<(Op)0, false>>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_mr_b>(),
		FormExit<x_cmp_bc<3>, h_addi_b>(),
		FormExit<x_bc_cr, h_li_b>(),
		Form<h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		Form<h_lfd_b, h_fsub_b>(),
		Form<h_lwz_b, h_addi_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b>(),
		FormExit<x_bc_cr, h_addi_b>(),
		Form<h_lwz_b, h_arith_b<(Op)0, false>, h_lwz_b>(),
		Form<h_psq_st_b, h_psq_st_b>(),
		Form<h_li_b, h_lfs_b>(),
		Form<h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b>(),
		Form<h_stfs_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtctr_b>(),
		Form<h_li_b, h_li_b>(),
		Form<h_li_b, h_lwz_b>(),
		Form<h_lwz_b, h_stw_b, h_lwz_b, h_stw_b>(),
		Form<h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmuls_b, h_lfs_b>(),
		FormExit<x_bc_cr, h_lwz_b>(),
		FormExit<x_bc_cr, h_lwzx_b, h_subfic_b, h_rlwnm_b<true>>(),
		Form<h_rlwinm_b<false>, h_stw_b>(),
		Form<h_addi_b, h_stw_b>(),
		Form<h_stw_b, h_lfd_b>(),
		Form<h_rlwinm_b<false>, h_rlwinm_b<false>, h_lfsx_b>(),
		Form<h_stw_b, h_li_b>(),
		Form<h_stw_b, h_stw_b, h_stw_b, h_stw_b>(),
		FormExit<x_blr, h_li_b>(),
		Form<h_mr_b, h_mr_b>(),
		Form<h_lfs_b, h_lfs_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_lwz_b, h_mr_b>(),
		Form<h_stw_b, h_stw_b, h_mr_b>(),
		FormExit<x_bc_cr, h_rlwnm_b<true>>(),
		Form<h_lwz_b, h_rlwinm_b<false>, h_lwzx_b>(),
		Form<h_lfs_b, h_fmuls_b, h_lfs_b>(),
		FormExit<x_blr, h_arith_b<(Op)0, false>>(),
		Form<h_stfs_b, h_stfs_b, h_stfs_b>(),
		FormExit<x_bc_cr, h_logic_b<(Op)18, true>>(),
		FormExit<x_bl, h_li_b>(),
		Form<h_lfs_b, h_fadds_b>(),
		Form<h_mr_b, h_li_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_stw_b, h_mr_b, h_mr_b>(),
		FormExit<x_bc_cr, h_arith_b<(Op)0, false>>(),
		FormExit<x_bc_cr, h_subfic_b, h_rlwnm_b<true>>(),
		Form<h_lfs_b, h_fcmpu_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_stw_b, h_lwz_b>(),
		Form<h_fmuls_b, h_stfs_b>(),
		Form<h_stfd_b, h_ps_merge10_b>(),
		FormExit<x_bc_cr, h_stfs_b>(),
		FormExit<x_bdnz, h_addi_b>(),
		Form<h_stfs_b, h_stfs_b>(),
		Form<h_fsubs_b, h_call_b>(),
		Form<h_stw_b, h_addi_b>(),
		FormExit<x_bclr, h_cmpwi_b>(),
		Form<h_stw_b, h_stw_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b>(),
		Form<h_stfs_b, h_fmr_b>(),
		Form<h_stw_b, h_lfs_b>(),
		Form<h_li_b, h_addi_b>(),
		Form<h_stw_b, h_lbz_b>(),
		Form<h_li_b, h_stw_b>(),
		Form<h_addi_b, h_rlwinm_b<false>>(),
		Form<h_ps_muls0_b, h_psq_st_b>(),
		Form<h_mulli_b, h_arith_b<(Op)0, false>>(),
		Form<h_rlwinm_b<false>, h_xori_b>(),
		Form<h_stw_b, h_lwzu_b>(),
		FormExit<x_bl, h_stw_b>(),
		Form<h_lfs_b, h_rlwinm_b<false>>(),
		Form<h_mr_b, h_lwz_b>(),
		Form<h_lwz_b, h_arith_b<(Op)0, false>>(),
		Form<h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_stfs_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_lfs_b, h_fsubs_b>(),
		Form<h_lfd_b, h_frsp_b>(),
		Form<h_lfs_b, h_lfd_b>(),
		Form<h_mr_b, h_arith_b<(Op)0, false>>(),
		Form<h_lfs_b, h_stfs_b>(),
		Form<h_arith_b<(Op)0, false>, h_stw_b>(),
		Form<h_stw_b, h_rlwinm_b<false>>(),
		Form<h_addi_b, h_lwz_b>(),
		Form<h_lfs_b, h_fmuls_b>(),
		Form<h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_arith_b<(Op)0, false>, h_lfsx_b>(),
		FormExit<x_blr, h_mtlr_b, h_lwz_b, h_addi_b>(),
		FormExit<x_bc_cr, h_fcmpu_b, h_call_b>(),
		Form<h_mr_b, h_addi_b>(),
		Form<h_lfs_b, h_li_b>(),
		Form<h_addi_b, h_arith_b<(Op)0, false>>(),
		Form<h_arith_b<(Op)2, false>, h_stw_b>(),
		Form<h_addi_b, h_mr_b>(),
		Form<h_lwz_b, h_stw_b, h_lwz_b>(),
		Form<h_rlwinm_b<false>, h_addi_b>(),
		Form<h_stw_b, h_mr_b>(),
		FormExit<x_bc_cr, h_fmr_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_st_b>(),
		Form<h_lwz_b, h_rlwinm_b<true>>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_stfd_b>(),
		FormExit<x_bc_cr, h_rlwinm_b<false>>(),
		Form<h_arith_b<(Op)0, false>, h_lwz_b>(),
		Form<h_rlwinm_b<false>, h_lfsx_b>(),
		Form<h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_lwz_b, h_mtlr_b, h_addi_b>(),
		FormExit<x_cmp_bc<0>, h_lbzu_b>(),
		Form<h_lfs_b, h_addi_b>(),
		Form<h_stfs_b, h_fsub_b>(),
		FormExit<x_bdnz, h_stwu_b>(),
		FormExit<x_blr, h_mr_b>(),
		FormExit<x_bl, h_lwz_b>(),
		Form<h_stfs_b, h_lwz_b>(),
		FormExit<x_bctrl, h_mr_b>(),
		Form<h_psq_l_b, h_ps_sub_b>(),
		Form<h_mr_b, h_stwu_b>(),
		Form<h_rlwinm_b<false>, h_lhzx_b>(),
		Form<h_mr_b, h_stw_b>(),
		FormExit<x_blr, h_stw_b>(),
		FormExit<x_cmp_bc<0>, h_lha_b>(),
		FormExit<x_blr, h_lwz_b>(),
		FormExit<x_bl, h_stwu_b>(),
		FormExit<x_cmp_bc<1>, h_addi_b>(),
		Form<h_lwz_b, h_stw_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b>(),
		Form<h_mr_b, h_stfs_b>(),
		Form<h_li_b, h_lwzu_b>(),
		FormExit<x_b, h_lwz_b>(),
		Form<h_mr_b, h_rlwinm_b<false>>(),
		Form<h_stfs_b, h_lwz_b, h_addi_b>(),
		Form<h_fsubs_b, h_fmuls_b, h_fmuls_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b>(),
		Form<h_lwzx_b, h_addi_b>(),
		Form<h_fmuls_b, h_fmuls_b>(),
		Form<h_lfd_b, h_lwz_b>(),
		Form<h_lfd_b, h_lfd_b>(),
		Form<h_mflr_b, h_mr_b>(),
		Form<h_psq_l_b, h_ps_muls0_b>(),
		Form<h_arith_b<(Op)0, false>, h_arith_b<(Op)0, false>, h_rlwinm_b<false>, h_rlwinm_b<false>>(),
		Form<h_ps_madds1_b, h_psq_l_b>(),
		Form<h_lwz_b, h_mulli_b>(),
		Form<h_ps_madd_b, h_psq_st_b>(),
		Form<h_lfs_b, h_fmadds_b>(),
		Form<h_stfd_b, h_stfd_b, h_ps_merge10_b>(),
		FormExit<x_bc_cr, h_call_b>(),
		Form<h_stw_b, h_mr_b, h_stw_b>(),
		Form<h_lfs_b, h_stfs_b, h_lfs_b>(),
		Form<h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		Form<h_arith_b<(Op)0, false>, h_addi_b>(),
		Form<h_lwz_b, h_rlwinm_b<false>, h_lwz_b>(),
		Form<h_mflr_b, h_stw_b>(),
		Form<h_addi_b, h_stfs_b>(),
		Form<h_arith_b<(Op)0, false>, h_li_b>(),
		Form<h_psq_l_b, h_ps_merge00_b>(),
		Form<h_rlwinm_b<false>, h_lwzx_b>(),
		FormExit<x_blr, h_stfs_b>(),
		Form<h_psq_st_b, h_lfs_b>(),
		Form<h_arith_b<(Op)0, false>, h_arith_b<(Op)0, false>>(),
		Form<h_stfs_b, h_lfs_b>(),
		Form<h_arith_b<(Op)0, false>, h_lhz_b>(),
		Form<h_stfs_b, h_lfs_b, h_stfs_b>(),
		Form<h_lwz_b, h_lfs_b>(),
		Form<h_stw_b, h_stfs_b>(),
		FormExit<x_bl, h_mr_b, h_stw_b>(),
		Form<h_lwz_b, h_lwzx_b>(),
		Form<h_mulli_b, h_lwz_b>(),
		Form<h_addi_b, h_li_b>(),
		Form<h_li_b, h_lfs_b, h_fcmpu_b>(),
		Form<h_li_b, h_mr_b>(),
		Form<h_mr_b, h_cmpwi_b>(),
		Form<h_stw_b, h_logic_b<(Op)18, true>>(),
		Form<h_lwz_b, h_cmpwi_b>(),
		Form<h_fcmpu_b, h_lfs_b>(),
		Form<h_rlwinm_b<false>, h_stfs_b>(),
		Form<h_stwu_b, h_stmw_b>(),
		FormExit<x_cmp_bc<3>, h_rlwinm_b<false>, h_lwzx_b>(),
		Form<h_stwu_b, h_stw_b, h_mr_b, h_mr_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b>(),
		Form<h_psq_st_b, h_psq_l_b>(),
		Form<h_lbz_b, h_rlwinm_b<false>>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_l_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b>(),
		Form<h_ps_madd_b, h_ps_madd_b>(),
		Form<h_ps_merge00_b, h_psq_l_b>(),
		Form<h_frsp_b, h_stw_b>(),
		Form<h_fmr_b, h_lfs_b>(),
		Form<h_stfs_b, h_fmuls_b>(),
		Form<h_stfs_b, h_addi_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfs_b, h_lfd_b>(),
		Form<h_psq_l_b, h_psq_st_b>(),
		Form<h_psq_l_b, h_ps_madd_b>(),
		Form<h_li_b, h_cmpwi_b>(),
		Form<h_psq_l_b, h_psq_l_b>(),
		Form<h_lfd_b, h_arith_b<(Op)2, false>>(),
		Form<h_fmuls_b, h_lfs_b>(),
		Form<h_logic_b<(Op)27, false>, h_lwz_b, h_rlwinm_b<false>>(),
		Form<h_stwu_b, h_stfd_b>(),
		Form<h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_xori_b, h_stw_b>(),
		Form<h_stfs_b, h_mr_b>(),
		Form<h_ps_add_b, h_psq_st_b>(),
		Form<h_fmadds_b, h_stfs_b>(),
		FormExit<x_blr, h_psq_st_b>(),
		Form<h_addi_b, h_lbz_b>(),
		Form<h_psq_l_b, h_ps_mul_b>(),
		Form<h_logic_b<(Op)27, false>, h_rlwinm_b<false>, h_lwzx_b>(),
		Form<h_fsubs_b, h_lfs_b>(),
		Form<h_lwz_b, h_lfd_b>(),
		Form<h_mtctr_b, h_addi_b>(),
		Form<h_psq_l_b, h_ps_madds1_b>(),
		Form<h_psq_l_b, h_ps_add_b>(),
		Form<h_ps_merge10_b, h_stfd_b>(),
		Form<h_cmpwi_b, h_mr_b>(),
		Form<h_psq_l_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_stwu_b, h_stw_b>(),
		Form<h_stfd_b, h_stfd_b>(),
		FormExit<x_blr, h_fmr_b>(),
		Form<h_stfs_b, h_ps_merge10_b>(),
		Form<h_psq_l_b, h_addi_b>(),
		Form<h_addi_b, h_rlwinm_b<false>, h_lwzx_b>(),
		Form<h_rlwinm_b<false>, h_lwz_b>(),
		Form<h_ps_madd_b, h_psq_l_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_lwz_b, h_mtctr_b>(),
		Form<h_lmw_b, h_lwz_b, h_mtlr_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b, h_ps_mul_b>(),
		Form<h_addi_b, h_psq_st_b>(),
		Form<h_addi_b, h_lwzx_b>(),
		Form<h_addi_b, h_mtctr_b>(),
		Form<h_lfsx_b, h_arith_b<(Op)0, false>>(),
		Form<h_addi_b, h_cmpwi_b>(),
		Form<h_lfs_b, h_fmadds_b, h_lfs_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_sub_b>(),
		Form<h_arith_b<(Op)0, false>, h_rlwinm_b<false>>(),
		Form<h_mflr_b, h_stwu_b>(),
		Form<h_fmr_b, h_mr_b>(),
		FormExit<x_bctr, h_mtctr_b>(),
		Form<h_cmpwi_b, h_addi_b>(),
		Form<h_logic_b<(Op)27, false>, h_rlwinm_b<false>>(),
		Form<h_arith_b<(Op)0, false>, h_lfs_b>(),
		Form<h_psq_st_b, h_lwz_b>(),
		Form<h_psq_st_b, h_addi_b>(),
		Form<h_ps_merge10_b, h_stw_b>(),
		Form<h_addic_b<true>, h_addi_b, h_addi_b>(),
		Form<h_stw_b, h_mr_b, h_mr_b, h_mr_b>(),
		FormExit<x_bc_cr, h_addi_b, h_addi_b>(),
		FormExit<x_bclr, h_cmplw_b>(),
		Form<h_ps_merge10_b, h_stfs_b>(),
		Form<h_lfsx_b, h_rlwinm_b<false>>(),
		Form<h_stw_b, h_lwz_b, h_stw_b>(),
		Form<h_ps_sub_b, h_psq_st_b>(),
		Form<h_lwzx_b, h_rlwnm_b<false>>(),
		Form<h_lmw_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b>(),
		Form<h_stfd_b, h_stfs_b>(),
		Form<h_fsubs_b, h_fmuls_b>(),
		Form<h_lbz_b, h_addi_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_call_b, h_lfs_b>(),
		Form<h_stfs_b, h_stfd_b>(),
		Form<h_stfs_b, h_stw_b>(),
		Form<h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_fmuls_b, h_fcmpu_b>(),
		Form<h_cmpwi_b, h_li_b>(),
		Form<h_fmadds_b, h_lfs_b>(),
		Form<h_stmw_b, h_mflr_b>(),
		FormExit<x_blr, h_mtlr_b, h_addi_b>(),
		Form<h_logic_b<(Op)27, false>, h_lwz_b>(),
		Form<h_mflr_b, h_stfd_b>(),
		Form<h_ps_muls0_b, h_psq_l_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtlr_b>(),
		Form<h_psq_l_b, h_ps_sub_b, h_psq_st_b>(),
		Form<h_fmuls_b, h_fsubs_b, h_fcmpu_b, h_call_b>(),
		Form<h_arith_b<(Op)7, false>, h_stw_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_psq_l_b>(),
		Form<h_mtctr_b, h_mr_b>(),
		Form<h_lwz_b, h_mtlr_b>(),
		Form<h_addi_b, h_cmpw_b>(),
		Form<h_ps_mul_b, h_psq_l_b, h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_ps_sum0_b, h_fmr_b>(),
		Form<h_ps_mul_b, h_psq_l_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfs_b, h_lfd_b>(),
		Form<h_ps_mul_b, h_ps_madd_b>(),
		FormExit<x_cmp_bc<3>, h_lbzu_b>(),
		Form<h_addi_b, h_cmplw_b>(),
		Form<h_psq_l_b, h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_lfs_b, h_mtlr_b>(),
		Form<h_lwz_b, h_cmplw_b>(),
		Form<h_addi_b, h_stwbrx_b>(),
		Form<h_fmuls_b, h_fsubs_b>(),
		Form<h_addic_b<true>, h_addi_b>(),
		Form<h_ps_mul_b, h_psq_l_b, h_ps_madd_b>(),
		Form<h_lwzx_b, h_subfic_b>(),
		Form<h_lfd_b, h_lfd_b, h_lfs_b>(),
		Form<h_stwu_b, h_stw_b, h_stw_b>(),
		Form<h_lwzx_b, h_arith_b<(Op)0, false>>(),
		Form<h_cmpwi_b, h_arith_b<(Op)0, false>>(),
		Form<h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_fsubs_b, h_fsubs_b>(),
		Form<h_stwu_b, h_stw_b, h_mr_b>(),
		Form<h_lwz_b, h_mtlr_b, h_lwz_b>(),
		Form<h_addi_b, h_fadds_b>(),
		Form<h_rlwinm_b<false>, h_lwz_b, h_lwzx_b, h_arith_b<(Op)0, false>>(),
		Form<h_psq_l_b, h_addi_b, h_psq_st_b, h_addi_b>(),
		Form<h_fcmpu_b, h_call_b>(),
		Form<h_lmw_b, h_lwz_b>(),
		Form<h_lbzu_b, h_lbzu_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfs_b>(),
		Form<h_rlwinm_b<false>, h_lwzx_b, h_subfic_b, h_rlwnm_b<true>>(),
		Form<h_cmpw_b, h_addi_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b>(),
		Form<h_lhz_b, h_logic_b<(Op)27, false>>(),
		Form<h_fsubs_b, h_fcmpu_b>(),
		Form<h_lfd_b, h_lfs_b>(),
		Form<h_lmw_b, h_lfs_b>(),
		Form<h_cmplw_b, h_addi_b>(),
		Form<h_lwzx_b, h_subfic_b, h_rlwnm_b<true>>(),
		FormExit<x_cmp_bc<3>, h_lwzx_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_lwz_b, h_lfs_b, h_mtlr_b>(),
		Form<h_mtlr_b, h_mr_b>(),
		Form<h_psq_l_b, h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_mtlr_b, h_addi_b>(),
		Form<h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_mtlr_b, h_lwz_b>(),
		FormExit<x_blr, h_fadds_b>(),
	};
	const uint32 kFusedFormCount = sizeof(kFusedForms) / sizeof(kFusedForms[0]);

	const FusedForm kFusedForms2[] = {
		FormExit<x_cmp_bc<3>, h_lwz_b>(),
		FormExit<x_blr, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b>(),
		FormExit<x_blr, h_lfs_b, h_mtlr_b, h_lwz_b, h_addi_b, h_fadds_b>(),
		FormExit<x_cmp_bc<0>, h_lwz_b>(),
		FormExit<x_blr, h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		FormExit<x_bc_cr, h_fcmpu_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_lwz_b>(),
		FormExit<x_bl, h_mr_b, h_mr_b>(),
		FormExit<x_bl, h_addi_b, h_mr_b>(),
		FormExit<x_bl, h_mr_b>(),
		Form<h_lbz_b, h_mulli_b>(),
		Form<h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_mr_b, h_stw_b>(),
		Form<h_lfsx_b, h_lfsx_b, h_fnmsubs_b, h_addi_b, h_fnmsubs_b, h_stfsx_b>(),
		FormExit<x_bctr, h_li_b, h_addi_b, h_mtctr_b>(),
		FormExit<x_blr, h_lmw_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		FormExit<x_cmp_bc<3>, h_lbzu_b, h_lbzu_b>(),
		FormExit<x_bclr, h_lwz_b, h_cmplw_b>(),
		Form<h_lwz_b, h_stw_b, h_lwz_b, h_stw_b, h_lwz_b>(),
		FormExit<x_blr, h_ps_sum0_b, h_fmr_b>(),
		FormExit<x_bc_cr, h_lfs_b, h_fcmpu_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_stw_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_li_b>(),
		FormExit<x_bdnz, h_addi_b, h_addi_b>(),
		FormExit<x_bc_cr, h_li_b, h_lwzu_b, h_cmpwi_b, h_li_b>(),
		FormExit<x_bc_cr, h_addi_b, h_addi_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_sub_b, h_psq_st_b, h_psq_l_b>(),
		FormExit<x_blr, h_lwz_b, h_addi_b, h_mtlr_b, h_mr_b>(),
		FormExit<x_bc_cr, h_general_b, h_dcbflush_b, h_addi_b, h_general_b>(),
		FormExit<x_cmp_bc<0>, h_stmw_b, h_mflr_b, h_stw_b, h_mr_b, h_lwz_b>(),
		Form<h_stw_b, h_lwz_b, h_mr_b, h_lwz_b, h_mtlr_b, h_lwz_b>(),
		Form<h_lwzx_b, h_subfic_b>(),
		FormExit<x_bc_cr, h_li_b, h_lfs_b, h_fcmpu_b>(),
		FormExit<x_cmp_bc<0>, h_lhz_b>(),
		FormExit<x_blr, h_lwz_b, h_mr_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b>(),
		Form<h_lwz_b, h_li_b>(),
		FormExit<x_cmp_bc<3>, h_lwzx_b>(),
		FormExit<x_cmp_bc<0>, h_lbz_b>(),
		FormExit<x_bc_cr, h_lfs_b>(),
		Form<h_lwz_b, h_lwz_b>(),
		FormExit<x_cmp_bc<3>, h_lwz_b, h_lwz_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		FormExit<x_blr, h_lwz_b, h_lwz_b, h_lwz_b, h_addi_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_addi_b>(),
		FormExit<x_bdnz, h_psq_l_b, h_addi_b, h_psq_st_b, h_addi_b>(),
		FormExit<x_blr, h_stw_b, h_lmw_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		FormExit<x_blr, h_addi_b>(),
		FormExit<x_blr, h_psq_l_b, h_ps_sub_b, h_psq_st_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_mr_b>(),
		FormExit<x_b, h_fsubs_b, h_fsubs_b, h_call_b, h_call_b>(),
		FormExit<x_bl, h_addi_b, h_addi_b>(),
		FormExit<x_bc_cr, h_general_b, h_dcbflush_b, h_general_b>(),
		Form<h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b>(),
		Form<h_stw_b, h_lfd_b, h_fsub_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		FormExit<x_bc_cr, h_stw_b, h_mr_b, h_mr_b, h_stw_b>(),
		FormExit<x_bdnz, h_stw_b, h_lwzu_b, h_stwu_b>(),
		FormExit<x_blr, h_lwz_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_mflr_b, h_stfd_b, h_ps_merge10_b, h_stw_b, h_stw_b, h_mr_b>(),
		FormExit<x_bl, h_stfs_b, h_fmr_b, h_mr_b, h_addi_b, h_stw_b>(),
		FormExit<x_bl, h_mr_b, h_addi_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtctr_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b>(),
		FormExit<x_bclr, h_lwz_b, h_cmpwi_b>(),
		FormExit<x_bc_cr, h_addi_b, h_cmpw_b, h_addi_b>(),
		FormExit<x_bl, h_stw_b>(),
		FormExit<x_bc_cr, h_addi_b, h_cmplw_b, h_addi_b>(),
		Form<h_addi_b, h_lwzx_b, h_addi_b, h_cmpwi_b>(),
		FormExit<x_cmp_bc<3>, h_addi_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_stw_b, h_mr_b, h_stw_b>(),
		Form<h_mflr_b, h_mr_b, h_stwu_b>(),
		FormExit<x_bc_cr, h_stw_b>(),
		Form<h_lfs_b, h_lfs_b, h_stfsx_b, h_stfs_b, h_stfs_b, h_lwz_b>(),
		Form<h_lwz_b, h_addi_b, h_stw_b>(),
		FormExit<x_bctrl, h_lwz_b, h_lwz_b, h_mtctr_b, h_mr_b>(),
		FormExit<x_bl, h_addi_b>(),
		Form<h_psq_l_b, h_ps_muls0_b, h_psq_l_b, h_ps_madds1_b, h_psq_l_b, h_ps_muls0_b>(),
		Form<h_mulli_b, h_lwz_b>(),
		FormExit<x_blr, h_li_b>(),
		FormExit<x_blr, h_stfd_b, h_ps_merge10_b, h_stfs_b, h_stw_b>(),
		FormExit<x_bc_cr, h_fsubs_b, h_fmuls_b, h_fmuls_b, h_fcmpu_b, h_call_b>(),
		FormExit<x_bc_cr, h_mr_b, h_general_b, h_cmpwi_b, h_mr_b>(),
		Form<h_lwz_b, h_mr_b, h_li_b, h_mr_b>(),
		Form<h_lfs_b, h_li_b, h_lwz_b, h_lfd_b, h_lwz_b>(),
		FormExit<x_bc_cr, h_li_b>(),
		Form<h_li_b, h_stw_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_lwz_b, h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_li_b, h_lwz_b>(),
		FormExit<x_bc_cr, h_lwz_b, h_addi_b, h_cmpwi_b, h_addi_b>(),
		FormExit<x_blr, h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b>(),
		FormExit<x_bc_cr, h_addi_b>(),
		Form<h_lmw_b, h_lfs_b, h_lfs_b, h_lfd_b, h_lfs_b, h_lfd_b>(),
		FormExit<x_bc_cr, h_cmpwi_b, h_stfsx_b>(),
		Form<h_lfs_b, h_fmuls_b, h_lfs_b, h_fmuls_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfs_b>(),
		Form<h_addi_b, h_addi_b, h_stw_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		FormExit<x_bl, h_addi_b, h_li_b>(),
		FormExit<x_bc_cr, h_fmuls_b, h_fmuls_b, h_fsubs_b, h_fcmpu_b, h_call_b>(),
		Form<h_addi_b, h_lwz_b, h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b>(),
		Form<h_mr_b, h_mr_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b>(),
		Form<h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		FormExit<x_bc_cr, h_mr_b, h_stw_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_li_b, h_li_b, h_lfs_b>(),
		FormExit<x_bdnz, h_addi_b>(),
		Form<h_addi_b, h_addi_b>(),
		Form<h_lfs_b, h_fsubs_b, h_fsubs_b>(),
		FormExit<x_bl, h_mr_b, h_stw_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfs_b, h_fmuls_b, h_lfs_b, h_lfs_b>(),
		FormExit<x_bl, h_lwz_b>(),
		FormExit<x_bc_cr, h_cmplw_b, h_addi_b>(),
		Form<h_stfs_b, h_lwz_b>(),
		Form<h_addi_b, h_addi_b, h_addi_b, h_addi_b>(),
		Form<h_stw_b, h_li_b, h_stw_b>(),
		Form<h_stw_b, h_stw_b, h_stw_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_lfs_b, h_fsubs_b, h_lfs_b, h_fsubs_b>(),
		Form<h_psq_st_b, h_psq_st_b>(),
		FormExit<x_bl, h_li_b>(),
		Form<h_stwu_b, h_stmw_b, h_mflr_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b>(),
		FormExit<x_blr, h_lwz_b>(),
		Form<h_stfs_b, h_stfs_b, h_stfs_b>(),
		FormExit<x_b, h_lwz_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_stwbrx_b, h_lwz_b, h_addi_b, h_stwbrx_b, h_lwz_b, h_addi_b>(),
		Form<h_stwu_b, h_stmw_b, h_mflr_b, h_stw_b, h_mr_b>(),
		Form<h_li_b, h_li_b>(),
		FormExit<x_bc_cr, h_stfsx_b, h_cmpwi_b, h_stfsx_b>(),
		FormExit<x_bc_cr, h_stfs_b>(),
		FormExit<x_bc_cr, h_stwu_b>(),
		Form<h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b, h_lwz_b>(),
		Form<h_lfs_b, h_lfd_b>(),
		Form<h_stw_b, h_lfd_b>(),
		Form<h_stfd_b, h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_addi_b, h_addi_b, h_addi_b>(),
		Form<h_stw_b, h_addi_b>(),
		Form<h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b, h_stfs_b, h_stfs_b>(),
		Form<h_lfs_b, h_fsubs_b, h_fmuls_b, h_fmuls_b, h_fsubs_b, h_fcmpu_b>(),
		FormExit<x_bc_cr, h_fmr_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfs_b, h_fmuls_b, h_lfs_b>(),
		Form<h_addi_b, h_lwz_b>(),
		Form<h_lfs_b, h_lfs_b, h_fcmpu_b>(),
		Form<h_lfs_b, h_fsubs_b, h_lfs_b>(),
		Form<h_li_b, h_lfs_b, h_li_b, h_lfs_b>(),
		Form<h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_psq_l_b, h_ps_muls0_b, h_psq_l_b>(),
		Form<h_lfs_b, h_li_b, h_lfs_b>(),
		Form<h_stw_b, h_lwz_b>(),
		Form<h_addi_b, h_stw_b, h_lfs_b>(),
		FormExit<x_cmp_bc<3>, h_lbz_b>(),
		Form<h_lwz_b, h_addi_b>(),
		FormExit<x_cmp_bc<0>, h_lbzu_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtctr_b, h_mr_b>(),
		Form<h_lfs_b, h_stfs_b, h_lfs_b>(),
		Form<h_lfs_b, h_fsubs_b, h_fsubs_b, h_fmuls_b, h_fmuls_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b>(),
		FormExit<x_bclr, h_cmpwi_b>(),
		FormExit<x_bc_cr, h_lwz_b>(),
		Form<h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b, h_lfs_b, h_stfs_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_stw_b, h_mr_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b>(),
		Form<h_lwz_b, h_stw_b, h_lwz_b, h_stw_b>(),
		Form<h_lwz_b, h_mr_b>(),
		Form<h_li_b, h_addi_b>(),
		Form<h_psq_l_b, h_ps_madds1_b, h_psq_l_b, h_ps_muls0_b, h_psq_l_b, h_ps_madds1_b>(),
		Form<h_lfs_b, h_fadds_b>(),
		Form<h_mflr_b, h_stw_b>(),
		Form<h_stwu_b, h_stw_b>(),
		FormExit<x_bc_cr, h_mr_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_mr_b>(),
		FormExit<x_blr, h_mr_b>(),
		Form<h_lfs_b, h_lfs_b>(),
		FormExit<x_bc_cr, h_fsubs_b, h_fcmpu_b, h_call_b>(),
		Form<h_lwz_b, h_mulli_b>(),
		Form<h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_lfs_b, h_fcmpu_b>(),
		FormExit<x_cmp_bc<0>, h_lha_b>(),
		Form<h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stw_b>(),
		Form<h_stfs_b, h_ps_merge10_b, h_stfs_b, h_stfs_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b>(),
		Form<h_mr_b, h_li_b>(),
		FormExit<x_b, h_li_b>(),
		Form<h_fmuls_b, h_stfs_b>(),
		FormExit<x_bl, h_addi_b, h_stw_b>(),
		FormExit<x_bctrl, h_mr_b>(),
		FormExit<x_cmp_bc<2>, h_addi_b>(),
		FormExit<x_bl, h_stfs_b>(),
		FormExit<x_bc_cr, h_fmuls_b, h_fmuls_b, h_fcmpu_b, h_call_b>(),
		FormExit<x_b, h_stw_b>(),
		Form<h_lfs_b, h_fmuls_b>(),
		Form<h_psq_l_b, h_ps_merge00_b>(),
		Form<h_fsub_b, h_stfs_b>(),
		Form<h_stw_b, h_lfs_b>(),
		Form<h_stfd_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_psq_l_b, h_ps_madds1_b, h_psq_l_b>(),
		Form<h_ps_madds1_b, h_psq_l_b, h_ps_muls0_b>(),
		Form<h_stfs_b, h_mr_b>(),
		Form<h_stfs_b, h_fmuls_b>(),
		Form<h_lwz_b, h_lbz_b>(),
		Form<h_stfs_b, h_addi_b>(),
		Form<h_stfs_b, h_stfd_b, h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b>(),
		Form<h_stwu_b, h_stmw_b, h_mflr_b, h_stw_b, h_mr_b, h_lwz_b>(),
		Form<h_stw_b, h_li_b>(),
		Form<h_mr_b, h_stw_b>(),
		Form<h_lwz_b, h_cmpwi_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b, h_lfs_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_ps_muls0_b, h_psq_st_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_addi_b, h_li_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		FormExit<x_blr, h_lwz_b, h_addi_b>(),
		Form<h_stw_b, h_stw_b>(),
		Form<h_lwz_b, h_stw_b>(),
		Form<h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		Form<h_stfs_b, h_stfs_b>(),
		Form<h_addi_b, h_mr_b>(),
		Form<h_lfs_b, h_li_b>(),
		Form<h_li_b, h_lfs_b>(),
		Form<h_lwzx_b, h_addi_b>(),
		Form<h_lfd_b, h_frsp_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_st_b>(),
		FormExit<x_cmp_bc<0>, h_addi_b>(),
		Form<h_lfs_b, h_fsubs_b, h_fsubs_b, h_fmuls_b>(),
		Form<h_stw_b, h_lwz_b, h_lwz_b>(),
		FormExit<x_cmp_bc<1>, h_lhz_b>(),
		Form<h_lwz_b, h_stw_b, h_lwz_b, h_stw_b, h_lwz_b, h_stw_b>(),
		Form<h_mulli_b, h_mulli_b>(),
		Form<h_lfs_b, h_lfs_b, h_fsubs_b>(),
		Form<h_stwbrx_b, h_lfs_b, h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_addi_b, h_lfs_b>(),
		Form<h_fcmpu_b, h_mfcr_b>(),
		Form<h_li_b, h_lfs_b, h_li_b, h_lfs_b, h_li_b, h_lfs_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_l_b>(),
		Form<h_lwz_b, h_lwzx_b>(),
		FormExit<x_cmp_bc<3>, h_lhz_b>(),
		Form<h_stfs_b, h_lfs_b, h_stfs_b>(),
		Form<h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b>(),
		FormExit<x_blr, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_addi_b, h_fmuls_b>(),
		Form<h_frsp_b, h_stw_b>(),
		Form<h_stw_b, h_mr_b>(),
		Form<h_sthx_b, h_lfs_b>(),
		Form<h_xori_b, h_stbx_b, h_lhz_b, h_lbzx_b, h_xori_b>(),
		Form<h_lbzx_b, h_xori_b, h_stbx_b, h_lhz_b, h_lbzx_b>(),
		Form<h_lhz_b, h_lbzx_b, h_xori_b, h_stbx_b, h_lhz_b>(),
		Form<h_fmr_b, h_lwz_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_stfs_b, h_ps_merge10_b, h_stfs_b>(),
		FormExit<x_cmp_bc<0>, h_general_b>(),
		Form<h_xori_b, h_stw_b>(),
		Form<h_lfs_b, h_addi_b>(),
		FormExit<x_bl, h_fmr_b>(),
		FormExit<x_b, h_addi_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b, h_psq_l_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b>(),
		Form<h_stw_b, h_lbz_b>(),
		Form<h_mr_b, h_lwz_b>(),
		Form<h_lwz_b, h_lfs_b>(),
		Form<h_lwz_b, h_addi_b, h_stwbrx_b, h_lfs_b, h_stfs_b, h_lwz_b>(),
		Form<h_addi_b, h_stwbrx_b, h_lfs_b, h_stfs_b, h_lwz_b, h_addi_b>(),
		Form<h_fmadds_b, h_stw_b>(),
		Form<h_lbz_b, h_lbz_b>(),
		Form<h_lfs_b, h_fmr_b>(),
		Form<h_stw_b, h_cmpwi_b>(),
		Form<h_ps_merge10_b, h_stw_b, h_stw_b, h_mr_b, h_stfs_b, h_fmr_b>(),
		Form<h_mr_b, h_cmpwi_b>(),
		FormExit<x_blr, h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_stwu_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_stfd_b, h_stfs_b, h_ps_merge10_b>(),
		FormExit<x_blr, h_ori_b>(),
		Form<h_psq_l_b, h_psq_l_b>(),
		Form<h_lwz_b, h_stb_b>(),
		Form<h_fsubs_b, h_lfs_b, h_fsubs_b>(),
		Form<h_frsp_b, h_xori_b>(),
		Form<h_stfs_b, h_lfs_b>(),
		FormExit<x_cmp_bc<1>, h_addi_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b>(),
		Form<h_psq_st_b, h_ps_muls0_b>(),
		Form<h_mflr_b, h_stw_b, h_mr_b>(),
		Form<h_psq_l_b, h_ps_sub_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfs_b, h_lfd_b>(),
		Form<h_stw_b, h_stfs_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmuls_b>(),
		Form<h_ps_merge00_b, h_psq_st_b>(),
		FormExit<x_blr, h_mr_b, h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_lfd_b, h_fsub_b>(),
		Form<h_fmuls_b, h_fnmsubs_b>(),
		Form<h_lfd_b, h_li_b>(),
		FormExit<x_bl, h_stwu_b>(),
		Form<h_fmuls_b, h_fmuls_b>(),
		FormExit<x_blr, h_stfs_b>(),
		Form<h_psq_l_b, h_ps_madd_b>(),
		FormExit<x_cmp_bc<1>, h_lbz_b>(),
		Form<h_ps_madd_b, h_psq_st_b>(),
		Form<h_lfs_b, h_lfs_b, h_fsubs_b, h_lfs_b>(),
		Form<h_mr_b, h_addi_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_fmadds_b, h_lfd_b>(),
		Form<h_lwz_b, h_stw_b, h_lwz_b>(),
		Form<h_fcmpu_b, h_lfs_b>(),
		Form<h_li_b, h_mr_b>(),
		Form<h_frsp_b, h_lfs_b>(),
		FormExit<x_bc_cr, h_cmpw_b, h_addi_b>(),
		Form<h_mulli_b, h_addi_b>(),
		Form<h_lwz_b, h_lhz_b>(),
		Form<h_lhz_b, h_lwz_b>(),
		FormExit<x_cmp_bc<0>, h_lwzu_b>(),
		FormExit<x_bc_cr, h_general_b>(),
		Form<h_dcbflush_b, h_li_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_li_b, h_fcmpu_b>(),
		Form<h_lfs_b, h_fmadds_b>(),
		Form<h_lfs_b, h_stfs_b, h_lwz_b>(),
		Form<h_addi_b, h_stw_b>(),
		Form<h_lwz_b, h_lwz_b, h_addi_b>(),
		Form<h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b, h_stfs_b>(),
		Form<h_lfs_b, h_cmpwi_b>(),
		Form<h_mr_b, h_stwu_b>(),
		Form<h_lfs_b, h_call_b>(),
		Form<h_stfs_b, h_lwz_b, h_addi_b>(),
		FormExit<x_blr, h_fmr_b>(),
		Form<h_lwz_b, h_lfd_b>(),
		Form<h_stfs_b, h_fmadds_b>(),
		Form<h_psq_st_b, h_lfs_b>(),
		Form<h_cmpwi_b, h_mr_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		Form<h_li_b, h_lfs_b, h_fcmpu_b>(),
		Form<h_addi_b, h_lbz_b>(),
		Form<h_mr_b, h_stwux_b>(),
		Form<h_frsp_b, h_psq_st_b>(),
		Form<h_stw_b, h_lwz_b, h_stw_b, h_lwz_b, h_stw_b>(),
		Form<h_ps_muls0_b, h_lfs_b>(),
		Form<h_psq_st_b, h_addi_b>(),
		Form<h_stw_b, h_mr_b, h_stw_b>(),
		Form<h_fadds_b, h_li_b>(),
		FormExit<x_bc_cr, h_lhz_b>(),
		FormExit<x_blr, h_psq_st_b>(),
		Form<h_psq_l_b, h_ps_add_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b>(),
		FormExit<x_b, h_fmr_b>(),
		Form<h_li_b, h_lwzx_b>(),
		Form<h_sthx_b, h_lwz_b>(),
		Form<h_lfs_b, h_fsub_b>(),
		Form<h_lfs_b, h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b, h_lfs_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stw_b, h_stw_b, h_mr_b>(),
		Form<h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b, h_lfs_b>(),
		FormExit<x_blr, h_stw_b>(),
		Form<h_psq_st_b, h_psq_st_b, h_psq_st_b, h_psq_st_b, h_psq_st_b, h_psq_st_b>(),
		Form<h_ps_madd_b, h_ps_madd_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b>(),
		Form<h_fmr_b, h_mr_b>(),
		Form<h_psq_st_b, h_psq_l_b>(),
		FormExit<x_bc_cr, h_mtctr_b>(),
		Form<h_lfd_b, h_xori_b>(),
		FormExit<x_bctrl, h_stw_b>(),
		Form<h_psq_l_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_lwz_b, h_mr_b, h_lwz_b>(),
		Form<h_fnmsubs_b, h_lfd_b>(),
		Form<h_lfs_b, h_fsubs_b>(),
		FormExit<x_bc_cr, h_stb_b>(),
		Form<h_fadds_b, h_lfs_b>(),
		Form<h_stwu_b, h_stfd_b>(),
		Form<h_fsub_b, h_stw_b>(),
		Form<h_li_b, h_cmpwi_b>(),
		Form<h_lhz_b, h_li_b>(),
		Form<h_mr_b, h_stfs_b>(),
		FormExit<x_cmp_bc<0>, h_lhzx_b>(),
		Form<h_mr_b, h_lfs_b>(),
		Form<h_fmuls_b, h_lfs_b>(),
		Form<h_stfs_b, h_fmr_b>(),
		Form<h_li_b, h_stb_b>(),
		Form<h_ps_merge10_b, h_stfs_b, h_stfd_b>(),
		Form<h_mtctr_b, h_addi_b>(),
		Form<h_psq_st_b, h_ps_madd_b>(),
		FormExit<x_blr, h_mr_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_stw_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_addi_b, h_stwux_b>(),
		Form<h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_ps_madds1_b, h_ps_madds1_b>(),
		Form<h_psq_st_b, h_ps_madds1_b>(),
		Form<h_ps_madds0_b, h_psq_st_b>(),
		Form<h_lfs_b, h_fdivs_b>(),
		Form<h_fmadds_b, h_lfs_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b, h_lfd_b>(),
		Form<h_fsubs_b, h_stfs_b>(),
		Form<h_li_b, h_lbz_b>(),
		Form<h_lmw_b, h_lwz_b, h_mtlr_b>(),
		Form<h_addi_b, h_lwzx_b>(),
		Form<h_fsub_b, h_psq_st_b>(),
		Form<h_fsub_b, h_xori_b>(),
		Form<h_fmr_b, h_fmr_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_lfs_b, h_fnmsubs_b>(),
		Form<h_lfs_b, h_stfs_b, h_lwz_b, h_addi_b>(),
		Form<h_lfs_b, h_mr_b>(),
		FormExit<x_bc_cr, h_sth_b>(),
		Form<h_fmuls_b, h_fctiwz_b>(),
		Form<h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b>(),
		Form<h_stfs_b, h_xori_b>(),
		Form<h_frsp_b, h_stfs_b>(),
		Form<h_li_b, h_lfs_b, h_li_b, h_lfs_b, h_li_b>(),
		Form<h_lfs_b, h_xori_b>(),
		FormExit<x_b, h_fmadds_b>(),
		Form<h_lwzu_b, h_mr_b>(),
		Form<h_li_b, h_stwu_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b>(),
		Form<h_lhz_b, h_lbzx_b>(),
		Form<h_fsub_b, h_lfs_b>(),
		Form<h_lwz_b, h_psq_l_b>(),
		Form<h_li_b, h_fmuls_b>(),
		Form<h_fdivs_b, h_lfs_b>(),
		Form<h_li_b, h_addi_b, h_mtctr_b>(),
		Form<h_stb_b, h_lwz_b>(),
		FormExit<x_cmp_bc<0>, h_lwzx_b>(),
		Form<h_lwz_b, h_mtctr_b, h_mr_b>(),
		Form<h_cmplwi_b, h_addi_b>(),
		Form<h_lfs_b, h_lwz_b>(),
		Form<h_lmw_b, h_lfs_b, h_lfs_b, h_lfd_b>(),
		Form<h_lwzu_b, h_li_b>(),
		Form<h_lfd_b, h_lwz_b>(),
		Form<h_lfs_b, h_li_b, h_lfs_b, h_li_b>(),
		Form<h_lha_b, h_cmpwi_b>(),
		Form<h_mflr_b, h_mr_b>(),
		Form<h_fmr_b, h_call_b>(),
		Form<h_li_b, h_lfs_b, h_li_b>(),
		Form<h_stwu_b, h_mflr_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_stw_b, h_fsub_b>(),
		Form<h_psq_l_b, h_ps_muls0_b>(),
		Form<h_stwx_b, h_lwz_b>(),
		Form<h_stwu_b, h_stmw_b>(),
		FormExit<x_blr, h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b, h_mr_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		FormExit<x_cmp_bc<2>, h_lbz_b>(),
		Form<h_fsub_b, h_lfd_b>(),
		Form<h_fabs_b, h_stwu_b>(),
		Form<h_fsubs_b, h_lfs_b, h_fsubs_b, h_fmuls_b, h_fmuls_b>(),
		FormExit<x_bctrl, h_lwz_b, h_mtctr_b, h_mr_b>(),
		Form<h_ps_merge10_b, h_stfs_b>(),
		FormExit<x_blr, h_fabs_b>(),
		Form<h_stfd_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_cmpwi_b, h_addi_b>(),
		Form<h_addi_b, h_sth_b>(),
		Form<h_addi_b, h_lmw_b>(),
		Form<h_lfs_b, h_fmuls_b, h_lfs_b>(),
		Form<h_addi_b, h_stfs_b>(),
		Form<h_fmadds_b, h_stfs_b>(),
		Form<h_stfd_b, h_stfd_b>(),
		Form<h_stfs_b, h_cmpwi_b>(),
		Form<h_psq_st_b, h_stw_b>(),
		Form<h_xori_b, h_lfd_b>(),
		Form<h_stfs_b, h_li_b>(),
		FormExit<x_bctr, h_addi_b, h_mtctr_b>(),
		Form<h_stw_b, h_stw_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_ps_muls0_b, h_ps_madd_b>(),
		Form<h_fcmpu_b, h_xori_b>(),
		Form<h_fmr_b, h_lfs_b>(),
		Form<h_stw_b, h_xori_b>(),
		Form<h_fsubs_b, h_fmr_b>(),
		Form<h_stwu_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_psq_l_b>(),
		Form<h_lfsx_b, h_fmuls_b>(),
		Form<h_li_b, h_sth_b>(),
		Form<h_stfs_b, h_fnmsubs_b>(),
		Form<h_frsp_b, h_fmuls_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_fsubs_b, h_call_b>(),
		Form<h_frsp_b, h_psq_l_b>(),
		Form<h_mulli_b, h_lbz_b>(),
		Form<h_call_b, h_fmr_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_stfs_b, h_ps_merge10_b>(),
		FormExit<x_bl, h_lfs_b>(),
		Form<h_ps_merge00_b, h_psq_l_b>(),
		Form<h_ps_add_b, h_psq_st_b>(),
		Form<h_ps_merge10_b, h_mflr_b>(),
		Form<h_psq_l_b, h_lwz_b>(),
		FormExit<x_bclr, h_cmplw_b>(),
		Form<h_xori_b, h_lfs_b>(),
		Form<h_psq_l_b, h_addi_b>(),
		Form<h_stw_b, h_lwz_b, h_stw_b, h_lwz_b>(),
		Form<h_lfs_b, h_stfs_b, h_stfs_b>(),
		Form<h_stw_b, h_psq_st_b>(),
		Form<h_xori_b, h_xori_b>(),
		Form<h_fmr_b, h_li_b>(),
		FormExit<x_bdnz, h_stwu_b>(),
		Form<h_fnmsubs_b, h_lfs_b>(),
		Form<h_stfs_b, h_frsp_b>(),
		Form<h_lhz_b, h_addi_b>(),
		Form<h_stwu_b, h_lwz_b>(),
		Form<h_ps_sub_b, h_stw_b>(),
		Form<h_ps_muls0_b, h_ps_sub_b>(),
		FormExit<x_bdnz, h_sthx_b>(),
		Form<h_stw_b, h_lwz_b, h_mr_b>(),
		Form<h_lbz_b, h_lfd_b>(),
		Form<h_frsp_b, h_lfd_b>(),
		Form<h_stfs_b, h_fsub_b>(),
		Form<h_lbz_b, h_ps_muls0_b>(),
		FormExit<x_cmp_bc<1>, h_stbu_b>(),
		Form<h_lwzx_b, h_lhz_b>(),
		Form<h_stfs_b, h_fcmpu_b>(),
		Form<h_lfs_b, h_ps_muls0_b>(),
		Form<h_lfs_b, h_fmadds_b, h_lfs_b>(),
		Form<h_lfs_b, h_ps_merge00_b>(),
		Form<h_ps_merge10_b, h_stfs_b, h_stfs_b>(),
		Form<h_fmuls_b, h_fmadds_b>(),
		Form<h_lhz_b, h_lfd_b>(),
		Form<h_fmadds_b, h_psq_st_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_lfsx_b, h_addi_b>(),
		FormExit<x_bc_cr, h_lbz_b>(),
		Form<h_ps_neg_b, h_ps_merge10_b>(),
		Form<h_fsubs_b, h_psq_st_b>(),
		Form<h_lbz_b, h_li_b>(),
		FormExit<x_cmp_bc<3>, h_li_b>(),
		Form<h_li_b, h_lwzu_b>(),
		Form<h_lhz_b, h_mr_b>(),
		Form<h_lhz_b, h_lhz_b>(),
		Form<h_psq_st_b, h_ps_add_b>(),
		Form<h_psq_st_b, h_fnmsubs_b>(),
		Form<h_lfs_b, h_stfs_b>(),
		Form<h_lwz_b, h_fmr_b>(),
		Form<h_mr_b, h_stfd_b>(),
		Form<h_stfiwx_b, h_cmplw_b>(),
		Form<h_lmw_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		FormExit<x_cmp_bc<1>, h_lwz_b>(),
		Form<h_psq_st_b, h_frsp_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b>(),
		Form<h_lfd_b, h_fmadds_b>(),
		FormExit<x_bc_cr, h_stbx_b>(),
		Form<h_addi_b, h_lwzu_b>(),
		FormExit<x_cmp_bc<0>, h_lhax_b>(),
		Form<h_xori_b, h_psq_st_b>(),
		Form<h_fmadds_b, h_fmadds_b>(),
		FormExit<x_bc_cr, h_call_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmuls_b, h_lfs_b>(),
		Form<h_stfs_b, h_fsubs_b>(),
		Form<h_ps_merge00_b, h_ps_muls0_b>(),
		Form<h_sth_b, h_lwz_b>(),
		Form<h_addi_b, h_mtctr_b>(),
		FormExit<x_bdnz, h_stwx_b>(),
		Form<h_addi_b, h_fmadds_b>(),
		Form<h_lwz_b, h_lha_b>(),
		FormExit<x_bctrl, h_addi_b>(),
		Form<h_call_b, h_lfs_b>(),
		Form<h_lha_b, h_li_b>(),
		FormExit<x_blr, h_fmuls_b>(),
		Form<h_lhz_b, h_cmpwi_b>(),
		Form<h_fmr_b, h_fsubs_b>(),
		Form<h_stw_b, h_mr_b, h_mr_b>(),
		Form<h_stwu_b, h_stmw_b, h_mflr_b, h_stw_b>(),
		Form<h_stw_b, h_lhax_b>(),
		Form<h_addi_b, h_sthx_b>(),
		Form<h_psq_st_b, h_ps_merge00_b>(),
		Form<h_stfd_b, h_ps_merge10_b>(),
		Form<h_lbz_b, h_addi_b>(),
		Form<h_fsubs_b, h_lfs_b>(),
		Form<h_sth_b, h_li_b>(),
		FormExit<x_bdnz, h_stfsu_b>(),
		Form<h_ps_merge11_b, h_ps_sub_b>(),
		Form<h_cmpwi_b, h_lfs_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_lfs_b, h_psq_st_b>(),
		Form<h_stwux_b, h_li_b>(),
		Form<h_addi_b, h_stfiwx_b>(),
		Form<h_psq_l_b, h_fmuls_b>(),
		Form<h_lbzu_b, h_li_b>(),
		Form<h_mr_b, h_lbz_b>(),
		Form<h_lfs_b, h_psq_l_b>(),
		FormExit<x_cmp_bc<2>, h_lhz_b>(),
		Form<h_frsp_b, h_frsp_b>(),
		Form<h_lfs_b, h_fctiwz_b>(),
		Form<h_fmr_b, h_cmpwi_b>(),
		FormExit<x_b, h_mr_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_lwz_b, h_fmuls_b>(),
		Form<h_stw_b, h_mulli_b>(),
		FormExit<x_bctr, h_mtctr_b>(),
		Form<h_lfs_b, h_frsp_b>(),
		Form<h_psq_st_b, h_ps_sub_b>(),
		Form<h_lhzu_b, h_lwz_b>(),
		Form<h_psq_st_b, h_fsub_b>(),
		Form<h_lwzu_b, h_lwz_b>(),
		Form<h_stfd_b, h_stfd_b, h_ps_merge10_b, h_stfs_b, h_ps_merge10_b>(),
		Form<h_stb_b, h_stb_b>(),
		FormExit<x_bl, h_psq_st_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_sub_b>(),
		Form<h_li_b, h_stfiwx_b>(),
		Form<h_stw_b, h_fmadds_b>(),
		FormExit<x_b, h_stfs_b>(),
		Form<h_lfs_b, h_fneg_b>(),
		Form<h_psq_l_b, h_ps_madds0_b>(),
		Form<h_ps_madds1_b, h_ps_madds0_b>(),
		Form<h_ps_madds0_b, h_psq_l_b>(),
		Form<h_psq_st_b, h_ps_madds0_b>(),
		Form<h_ps_madds1_b, h_psq_l_b>(),
		FormExit<x_cmp_bc<0>, h_mr_b>(),
		Form<h_psq_l_b, h_mulli_b>(),
		Form<h_mfcr_b, h_fmuls_b>(),
		Form<h_stmw_b, h_stfd_b>(),
		Form<h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_ps_muls0_b, h_psq_l_b>(),
		Form<h_stfiwx_b, h_lwz_b>(),
		Form<h_stw_b, h_lwzu_b>(),
		Form<h_fmr_b, h_stfs_b>(),
		Form<h_mflr_b, h_stwu_b>(),
		Form<h_psq_st_b, h_psq_st_b, h_psq_st_b, h_psq_st_b, h_psq_st_b>(),
		Form<h_lha_b, h_fmuls_b>(),
		Form<h_stw_b, h_lwz_b, h_stw_b>(),
		Form<h_addi_b, h_mulli_b>(),
		Form<h_xori_b, h_lbz_b>(),
		Form<h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_ps_muls0_b, h_ps_add_b>(),
		Form<h_psq_l_b, h_psq_st_b>(),
		Form<h_lwz_b, h_lbzx_b>(),
		Form<h_stb_b, h_addi_b>(),
		Form<h_psq_st_b, h_fmadds_b>(),
		Form<h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_lwz_b, h_cmpw_b>(),
		Form<h_ps_merge10_b, h_ps_mul_b>(),
		Form<h_lfsx_b, h_fmsubs_b>(),
		Form<h_lfsx_b, h_frsp_b>(),
		FormExit<x_b, h_stfsx_b>(),
		Form<h_xori_b, h_frsp_b>(),
		Form<h_lfsx_b, h_fabs_b>(),
		Form<h_stmw_b, h_mflr_b>(),
		Form<h_fadds_b, h_fadds_b>(),
		Form<h_li_b, h_lfd_b>(),
		FormExit<x_bctrl, h_fmr_b>(),
		Form<h_addi_b, h_lhz_b>(),
		Form<h_stfd_b, h_stmw_b>(),
		FormExit<x_bc_cr, h_lwzu_b, h_cmpwi_b, h_li_b>(),
		Form<h_lfs_b, h_ps_madd_b>(),
		FormExit<x_bdnz, h_stw_b>(),
		Form<h_fmuls_b, h_fadds_b>(),
		Form<h_stfd_b, h_stw_b>(),
		Form<h_fmuls_b, h_li_b>(),
		Form<h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_psq_l_b, h_ps_merge10_b>(),
		Form<h_ps_sub_b, h_psq_l_b>(),
		Form<h_xori_b, h_fnmsubs_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_stmw_b, h_mr_b>(),
		Form<h_stwx_b, h_lhz_b>(),
		Form<h_fdivs_b, h_li_b>(),
		Form<h_psq_l_b, h_ps_mul_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_stfd_b>(),
		Form<h_stfs_b, h_fadds_b>(),
		Form<h_lfs_b, h_stw_b>(),
		Form<h_addi_b, h_stb_b>(),
		Form<h_fmadds_b, h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		Form<h_fnmsubs_b, h_stw_b>(),
		Form<h_li_b, h_fdivs_b>(),
		Form<h_li_b, h_psq_st_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_fnmsubs_b, h_stfs_b>(),
		Form<h_li_b, h_cmplwi_b>(),
		Form<h_psq_l_b, h_li_b>(),
		FormExit<x_blr, h_mtlr_b, h_addi_b>(),
		Form<h_fnmsubs_b, h_fmuls_b>(),
		Form<h_lfd_b, h_lfd_b>(),
		Form<h_stwbrx_b, h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_ps_madd_b, h_psq_l_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_ps_madd_b, h_ps_sum0_b, h_fmr_b>(),
		Form<h_stw_b, h_fnmsubs_b>(),
		Form<h_fsubs_b, h_fadds_b>(),
		Form<h_mulli_b, h_li_b>(),
		Form<h_fcmpu_b, h_stfs_b>(),
		Form<h_lha_b, h_lha_b>(),
		Form<h_call_b, h_fsubs_b>(),
		Form<h_lfd_b, h_stfs_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_mflr_b, h_stfs_b>(),
		Form<h_li_b, h_fadds_b>(),
		Form<h_stw_b, h_stw_b, h_mr_b>(),
		Form<h_lhz_b, h_sth_b>(),
		Form<h_stw_b, h_stwu_b>(),
		Form<h_ps_merge10_b, h_stfs_b, h_ps_merge10_b, h_stfs_b, h_stfs_b>(),
		Form<h_ps_merge01_b, h_psq_st_b>(),
		Form<h_lhzx_b, h_addi_b>(),
		Form<h_lwz_b, h_lhzx_b>(),
		Form<h_cmpwi_b, h_stfs_b>(),
		Form<h_stw_b, h_mr_b, h_stw_b, h_lwz_b>(),
		Form<h_li_b, h_stfs_b>(),
		Form<h_stwux_b, h_mr_b>(),
		FormExit<x_bctrl, h_mtctr_b>(),
		Form<h_addi_b, h_psq_l_b>(),
		Form<h_mtctr_b, h_lwz_b>(),
		Form<h_cmpwi_b, h_li_b>(),
		Form<h_ps_sub_b, h_psq_st_b>(),
		Form<h_lbz_b, h_mr_b>(),
		Form<h_lfd_b, h_stfd_b>(),
		Form<h_stw_b, h_ps_merge10_b>(),
		Form<h_addi_b, h_fmr_b>(),
		Form<h_sth_b, h_sth_b>(),
		Form<h_lfs_b, h_fmuls_b, h_lfs_b, h_lfs_b>(),
		Form<h_stfs_b, h_psq_l_b>(),
		Form<h_psq_l_b, h_psq_st_b, h_psq_l_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_psq_st_b, h_xori_b>(),
		Form<h_psq_st_b, h_lwz_b>(),
		Form<h_stfs_b, h_lbz_b>(),
		Form<h_psq_l_b, h_ps_merge11_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtlr_b>(),
		Form<h_lbz_b, h_ps_merge00_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfs_b, h_stw_b>(),
		Form<h_fsub_b, h_frsp_b>(),
		Form<h_lwz_b, h_mtlr_b>(),
		Form<h_cmpwi_b, h_lwz_b>(),
		Form<h_stwu_b, h_mflr_b, h_stfd_b, h_ps_merge10_b, h_stw_b>(),
		Form<h_fsubs_b, h_fmuls_b>(),
		Form<h_xori_b, h_fsub_b>(),
		Form<h_li_b, h_fmr_b>(),
		Form<h_stw_b, h_frsp_b>(),
		Form<h_ps_mul_b, h_psq_st_b>(),
		Form<h_fadds_b, h_fsubs_b>(),
		Form<h_stfs_b, h_stw_b>(),
		Form<h_fmuls_b, h_fcmpu_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_psq_l_b>(),
		Form<h_psq_l_b, h_frsp_b>(),
		Form<h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b>(),
		Form<h_lwz_b, h_addi_b, h_stwbrx_b, h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_addi_b, h_cmpwi_b>(),
		Form<h_ps_merge10_b, h_stfd_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmadds_b, h_lfs_b>(),
		Form<h_stfs_b, h_stfd_b, h_ps_merge10_b, h_stfs_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_fmr_b, h_stfd_b>(),
		Form<h_addi_b, h_cmpw_b>(),
		Form<h_lwzx_b, h_li_b>(),
		Form<h_lhz_b, h_fmuls_b>(),
		Form<h_stwux_b, h_lwz_b>(),
		Form<h_mr_b, h_lha_b>(),
		Form<h_fmuls_b, h_fmuls_b, h_fsubs_b, h_fcmpu_b, h_call_b>(),
		Form<h_stw_b, h_mr_b, h_lwz_b>(),
		Form<h_fmr_b, h_addi_b>(),
		Form<h_stb_b, h_li_b>(),
		Form<h_stw_b, h_stw_b, h_mr_b, h_stw_b>(),
		Form<h_fctiwz_b, h_addi_b>(),
		Form<h_lwz_b, h_stfs_b>(),
		Form<h_fsub_b, h_psq_l_b>(),
		Form<h_xori_b, h_stfs_b>(),
		FormExit<x_cmp_bc<3>, h_lbzu_b>(),
		Form<h_addi_b, h_cmplw_b>(),
		FormExit<x_b, h_call_b>(),
		Form<h_stwux_b, h_addi_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b, h_ps_sum0_b>(),
		FormExit<x_bl, h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_lfs_b, h_mtlr_b>(),
		Form<h_ps_merge10_b, h_stw_b>(),
		Form<h_li_b, h_lhz_b>(),
		Form<h_mtlr_b, h_lwz_b>(),
		Form<h_mflr_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_ps_sub_b, h_ps_neg_b>(),
		Form<h_stfiwx_b, h_lhz_b>(),
		Form<h_fadds_b, h_stfs_b>(),
		Form<h_stwu_b, h_mflr_b>(),
		Form<h_lfd_b, h_fnmsubs_b>(),
		Form<h_fmuls_b, h_addi_b>(),
		Form<h_stfs_b, h_lhz_b>(),
		Form<h_mr_b, h_mflr_b>(),
		Form<h_addi_b, h_psq_st_b>(),
		Form<h_cmplwi_b, h_li_b>(),
		Form<h_li_b, h_xori_b>(),
		Form<h_fmadds_b, h_fmuls_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_psq_l_b>(),
		Form<h_lfs_b, h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b>(),
		Form<h_ps_mul_b, h_ps_madd_b>(),
		Form<h_psq_l_b, h_lfs_b>(),
		Form<h_stfd_b, h_lfd_b>(),
		Form<h_stw_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_mr_b, h_lhz_b>(),
		Form<h_ps_sub_b, h_ps_muls0_b>(),
		Form<h_stfs_b, h_ps_muls0_b>(),
		Form<h_li_b, h_cmplw_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b, h_mr_b>(),
		Form<h_addi_b, h_stwbrx_b>(),
		Form<h_ps_muls0_b, h_ps_muls0_b>(),
		Form<h_ps_mul_b, h_psq_l_b>(),
		Form<h_lwz_b, h_cmplw_b>(),
		Form<h_lwzx_b, h_lwz_b>(),
		Form<h_stfs_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_li_b, h_fmadds_b>(),
		Form<h_fsubs_b, h_stw_b>(),
		Form<h_fmuls_b, h_psq_l_b>(),
		Form<h_li_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_psq_l_b, h_ps_sub_b, h_psq_st_b>(),
		Form<h_stw_b, h_psq_l_b>(),
		Form<h_stw_b, h_stmw_b>(),
		Form<h_fsubs_b, h_fmuls_b, h_fmuls_b>(),
		Form<h_li_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_lbz_b, h_cmpwi_b>(),
		FormExit<x_bdnz, h_lwz_b, h_stw_b, h_lwzu_b, h_stwu_b>(),
		Form<h_fsubs_b, h_lwz_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b>(),
		Form<h_mulli_b, h_psq_l_b>(),
		Form<h_lwz_b, h_mtctr_b>(),
		Form<h_lha_b, h_lwz_b>(),
		Form<h_stw_b, h_lhz_b>(),
		Form<h_ps_merge10_b, h_stfs_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_addi_b, h_general_b>(),
		Form<h_stfs_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_fsubs_b, h_fsubs_b>(),
		Form<h_lfs_b, h_ps_add_b>(),
		Form<h_cmpwi_b, h_stw_b>(),
		FormExit<x_bl, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_stfs_b, h_ps_merge10_b>(),
		Form<h_lwz_b, h_ps_sub_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b, h_addi_b>(),
		Form<h_stw_b, h_lwz_b, h_stw_b, h_lwz_b, h_stw_b, h_lwzu_b>(),
		Form<h_ps_mul_b, h_psq_l_b, h_ps_madd_b>(),
		Form<h_ps_mul_b, h_psq_l_b, h_ps_madd_b, h_ps_sum0_b>(),
		Form<h_fneg_b, h_lfs_b>(),
		Form<h_stwu_b, h_li_b>(),
		Form<h_fmr_b, h_fcmpu_b>(),
		Form<h_lfsx_b, h_lfsx_b>(),
		Form<h_addi_b, h_stfsx_b>(),
		Form<h_lwzx_b, h_mr_b>(),
		Form<h_stfs_b, h_stfd_b>(),
		FormExit<x_cmp_bc<0>, h_stw_b, h_mr_b, h_lwz_b>(),
		Form<h_fcmpu_b, h_li_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b>(),
		Form<h_lwz_b, h_psq_st_b>(),
		Form<h_mr_b, h_fmr_b>(),
		Form<h_fmuls_b, h_fsubs_b>(),
		Form<h_ps_merge10_b, h_stfs_b, h_stfd_b, h_ps_merge10_b, h_stfs_b>(),
		Form<h_lwz_b, h_lwz_b, h_mtlr_b, h_lwz_b>(),
		Form<h_ps_merge10_b, h_ps_merge10_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stw_b, h_stw_b>(),
		Form<h_fsubs_b, h_fsubs_b, h_call_b, h_call_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_mflr_b, h_stw_b, h_mr_b, h_lwz_b>(),
		Form<h_xori_b, h_fmadds_b>(),
		Form<h_lwz_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_psq_l_b, h_ps_sub_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_mflr_b, h_li_b>(),
		Form<h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_lfs_b, h_fsubs_b, h_fmuls_b, h_fmuls_b>(),
		Form<h_lmw_b, h_lfs_b>(),
		FormExit<x_blr, h_lwz_b, h_lwz_b, h_addi_b>(),
		Form<h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b>(),
		Form<h_psq_l_b, h_stw_b>(),
		Form<h_mtctr_b, h_mr_b>(),
		FormExit<x_bdnz, h_stw_b, h_lwz_b, h_stw_b, h_lwzu_b, h_stwu_b>(),
		Form<h_stwu_b, h_lfs_b>(),
		Form<h_lwz_b, h_mtlr_b, h_lwz_b>(),
		Form<h_addi_b, h_fadds_b>(),
		Form<h_mflr_b, h_stfd_b, h_ps_merge10_b, h_stw_b>(),
		Form<h_fsubs_b, h_fcmpu_b, h_call_b>(),
		Form<h_ps_sub_b, h_psq_st_b, h_psq_l_b>(),
		Form<h_call_b, h_call_b>(),
		Form<h_mflr_b, h_stfd_b>(),
		Form<h_xori_b, h_li_b>(),
		Form<h_ps_merge11_b, h_psq_l_b>(),
		Form<h_fmadds_b, h_lfs_b, h_fmadds_b, h_lfs_b>(),
		Form<h_li_b, h_lwzu_b, h_cmpwi_b>(),
		Form<h_xori_b, h_stbx_b>(),
		Form<h_ps_sum0_b, h_fmr_b>(),
		Form<h_lmw_b, h_lwz_b>(),
		Form<h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b, h_lfs_b>(),
		FormExit<x_blr, h_mtlr_b, h_mr_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b>(),
		Form<h_fmuls_b, h_stfsx_b>(),
		Form<h_mulli_b, h_mr_b>(),
		Form<h_psq_l_b, h_addi_b, h_psq_st_b, h_addi_b>(),
		Form<h_fsubs_b, h_fmuls_b, h_fmuls_b, h_fcmpu_b, h_call_b>(),
		Form<h_addi_b, h_lbzu_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfs_b, h_fmuls_b>(),
		Form<h_stw_b, h_lmw_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_l_b, h_ps_sub_b, h_psq_st_b>(),
		Form<h_cmpw_b, h_addi_b>(),
		Form<h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_mflr_b, h_stwu_b, h_stw_b, h_mr_b, h_mr_b>(),
		Form<h_lbzu_b, h_lbzu_b>(),
		Form<h_lfs_b, h_lfs_b, h_fmuls_b, h_lfs_b, h_lfs_b>(),
		Form<h_ps_mul_b, h_ps_merge11_b>(),
		Form<h_fcmpu_b, h_call_b>(),
		Form<h_ps_add_b, h_ps_muls0_b>(),
		Form<h_ps_merge10_b, h_stfs_b, h_ps_merge10_b>(),
		Form<h_lwz_b, h_lhax_b>(),
		Form<h_lwz_b, h_lwz_b, h_lwz_b, h_mtlr_b>(),
		Form<h_fnmsubs_b, h_addi_b>(),
		Form<h_stwu_b, h_stw_b, h_mr_b, h_stw_b>(),
		Form<h_lfs_b, h_lfs_b, h_lfd_b>(),
		Form<h_cmpwi_b, h_fmr_b>(),
		Form<h_lwz_b, h_addi_b, h_stwbrx_b, h_lfs_b, h_stfs_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b>(),
		Form<h_lfs_b, h_fmadds_b, h_lfs_b, h_fmadds_b>(),
		Form<h_lmw_b, h_lfs_b, h_lfs_b, h_lfd_b, h_lfs_b>(),
		Form<h_lfd_b, h_lfd_b, h_lfs_b>(),
		Form<h_fcmpu_b, h_addi_b>(),
		Form<h_mflr_b, h_ps_merge10_b>(),
		Form<h_fmuls_b, h_fmuls_b, h_fsubs_b, h_fcmpu_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_psq_l_b, h_ps_mul_b>(),
		Form<h_stfs_b, h_mflr_b>(),
		Form<h_stfs_b, h_stfd_b, h_ps_merge10_b>(),
		Form<h_stfd_b, h_stfs_b>(),
		Form<h_fcmpu_b, h_fmr_b>(),
		Form<h_lwz_b, h_addi_b, h_stwbrx_b, h_lfs_b>(),
		Form<h_fmuls_b, h_stfsu_b>(),
		Form<h_stw_b, h_mr_b, h_mr_b, h_mr_b>(),
		Form<h_fsubs_b, h_fcmpu_b>(),
		Form<h_psq_st_b, h_psq_l_b, h_psq_l_b, h_ps_sub_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_sub_b, h_psq_st_b>(),
		Form<h_cmplw_b, h_addi_b>(),
		Form<h_fsubs_b, h_fmuls_b, h_fmuls_b, h_fsubs_b, h_fcmpu_b, h_call_b>(),
		Form<h_stwu_b, h_stw_b, h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_lwzx_b, h_fmr_b>(),
		Form<h_psq_st_b, h_psq_st_b, h_psq_st_b, h_psq_st_b>(),
		Form<h_fdivs_b, h_fadds_b>(),
		Form<h_frsp_b, h_lfsx_b>(),
		Form<h_fmsubs_b, h_stfsx_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b>(),
		Form<h_stfs_b, h_lfs_b, h_stfs_b, h_lfs_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfd_b, h_lfd_b, h_lfs_b, h_lfs_b>(),
		Form<h_psq_l_b, h_psq_l_b, h_ps_sub_b, h_psq_st_b, h_psq_l_b, h_psq_l_b>(),
		Form<h_stwu_b, h_stw_b, h_stw_b>(),
		Form<h_cmpwi_b, h_stwu_b>(),
		Form<h_lfd_b, h_lfs_b>(),
		Form<h_stw_b, h_lmw_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_lfs_b, h_lfd_b, h_lfs_b>(),
		Form<h_ps_sub_b, h_psq_st_b, h_psq_l_b, h_psq_l_b, h_ps_sub_b>(),
		Form<h_ps_merge10_b, h_stw_b, h_stw_b, h_mr_b, h_stfs_b>(),
		Form<h_lfs_b, h_stfs_b, h_lwz_b, h_addi_b, h_stwbrx_b>(),
		Form<h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b, h_ps_merge10_b, h_stfd_b>(),
		Form<h_psq_l_b, h_ps_mul_b, h_psq_l_b, h_ps_madd_b>(),
		Form<h_stw_b, h_lwz_b, h_mr_b, h_lwz_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfd_b>(),
		Form<h_cmplw_b, h_stw_b>(),
		Form<h_lfs_b, h_lha_b>(),
		Form<h_stwbrx_b, h_lfs_b>(),
		Form<h_lwz_b, h_lfs_b, h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfs_b, h_lfd_b>(),
		Form<h_lwzu_b, h_cmpwi_b>(),
		Form<h_ps_sum0_b, h_fcmpu_b>(),
		Form<h_mtlr_b, h_mr_b>(),
		Form<h_stwu_b, h_stw_b, h_stw_b, h_stw_b, h_stw_b>(),
		Form<h_mr_b, h_lwz_b, h_mtlr_b, h_addi_b>(),
		Form<h_stw_b, h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_stmw_b, h_mflr_b, h_stw_b, h_mr_b>(),
		Form<h_lwz_b, h_lfs_b, h_mtlr_b>(),
		Form<h_fmuls_b, h_fsubs_b, h_fcmpu_b>(),
		Form<h_fabs_b, h_fcmpu_b>(),
		Form<h_lfsx_b, h_fcmpu_b>(),
		Form<h_li_b, h_lwzu_b, h_cmpwi_b, h_li_b>(),
		Form<h_addi_b, h_stwbrx_b, h_lfs_b, h_stfs_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfd_b, h_lfd_b>(),
		Form<h_addi_b, h_mtlr_b>(),
		Form<h_fmuls_b, h_mfcr_b>(),
		FormExit<x_bdnz, h_stwbrx_b>(),
		Form<h_lfd_b, h_lfs_b, h_lfs_b>(),
		Form<h_general_b, h_dcbflush_b>(),
		Form<h_addi_b, h_fnmsubs_b>(),
		Form<h_fmuls_b, h_fmuls_b, h_fcmpu_b, h_call_b>(),
		FormExit<x_bl, h_stw_b, h_mr_b, h_mr_b, h_mr_b, h_stw_b>(),
		Form<h_mr_b, h_general_b>(),
		FormExit<x_blr, h_fadds_b>(),
		Form<h_fctiwz_b, h_li_b>(),
		Form<h_mtlr_b, h_lwz_b, h_addi_b>(),
		Form<h_mtlr_b, h_addi_b>(),
		Form<h_fmuls_b, h_fmuls_b, h_fsubs_b>(),
	};
	const uint32 kFusedFormCount2 = sizeof(kFusedForms2) / sizeof(kFusedForms2[0]);

#undef HANDLER
#undef NEXT
#undef BODY
#undef GPR
#undef F
#undef CR
#undef MUT
}

namespace NWCI_NS
{
	void RunOne(uint32 ins, PPCInterpreter_t* h)
	{
		static Rec recs[2];
		Decoded d = Decode(ins, 0x01000000);
		Rec& r = recs[0];
		r = MakeRec(d, 0x01000000, ins);
		recs[1].fn = [](Rec*, PPCInterpreter_t*, uint8*) {};
		if (d.kind == Kind::Exit)
			return;
		r.fn(recs, h, memory_base);
	}
}

#if NWCI_PROFILE
#include <dlfcn.h>
namespace NWCI_NS
{
	void DumpProfile(FILE* out)
	{
		std::lock_guard _l(s_lock);
		std::unordered_map<void*, uint64> single;
		std::map<std::pair<void*, void*>, uint64> pairs;
		std::unordered_map<uint32, uint64> opcodes;
		uint64 total = 0;
		for (Block* b : s_blocks)
		{
			if (!b->execs)
				continue;
			for (uint32 i = 0; i < b->count; i++)
			{
				single[(void*)b->recs[i].fn] += b->execs;
				uint32 ins = b->recs[i].raw, op = ins >> 26;
				uint32 key = (op == 31 || op == 19 || op == 63 || op == 4 || op == 59) ? (op << 10) | ((ins >> 1) & 0x3FF) : op << 10;
				opcodes[key] += b->execs;
				total += b->execs;
				if (i + 1 < b->recCount)
					pairs[{(void*)b->recs[i].fn, (void*)b->recs[i + 1].fn}] += b->execs;
			}
		}
		auto name = [](void* f) {
			Dl_info info{};
			return std::string(dladdr(f, &info) && info.dli_sname ? info.dli_sname : "?");
		};
		auto top = [&](auto& m, const char* title, size_t k) {
			std::vector<std::pair<uint64, std::remove_const_t<typename std::remove_reference_t<decltype(m)>::key_type>>> v;
			for (auto& [key, c] : m)
				v.push_back({c, key});
			std::sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.first > y.first; });
			fmt::print(out, "PROF {} (of {} guest instructions)\n", title, total);
			return v.size() > k ? std::vector(v.begin(), v.begin() + k) : v;
		};
		for (auto& [c, f] : top(single, "handlers", 40))
			fmt::print(out, "PROF h {:6.2f}% {}\n", 100.0 * c / total, name(f));
		for (auto& [c, pr] : top(pairs, "pairs", 40))
			fmt::print(out, "PROF p {:6.2f}% {} + {}\n", 100.0 * c / total, name(pr.first), name(pr.second));
		for (auto& [c, k] : top(opcodes, "opcodes", 40))
			fmt::print(out, "PROF o {:6.2f}% op={} xo={}\n", 100.0 * c / total, k >> 10, k & 0x3FF);
		fflush(out);
	}
}
#endif
