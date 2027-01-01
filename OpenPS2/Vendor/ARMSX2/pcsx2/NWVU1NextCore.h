// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <arm_neon.h>
#include <cstddef>
#include <cstring>

#ifndef NX_PRESERVE_NONE
#define NX_PRESERVE_NONE 1
#endif
#ifndef NX_FUSE
#define NX_FUSE 1
#endif

namespace NWVU1Next
{
	struct Key
	{
		u64 fmac = 0;
		u64 rest = 0;
		bool operator==(const Key&) const = default;
	};

	constexpr u64 StopsOnD = u64(1) << 45, StopsOnT = u64(1) << 46;

	struct Block;
	struct Ctx;

	struct Vec
	{
		alignas(16) u32 w[4];
	};

	constexpr u32 MacTag = 0xFFFFFFFFu;

	constexpr u32 NoContent = ~0u;

	constexpr unsigned MaxPairs = 64;
	constexpr unsigned Temps = MaxPairs + 4;

	struct Ctx
	{
		u32 gen;
		u32 content;
		u32 kickLo, kickLen;
		u32 clipLive;
		u32 touched;
		Vec mac[4 + Temps];
		u32 clip[4 + Temps];
		u16 hist[4 + Temps];
		u64 wrote[4];
		u32 writeAt;
		u32 stalls;
		struct { u32 cycle, length; } stall[16];
		Vec save;
		u32 diPub, diLive, diPend;
		u32 oldQ, oldDi;
		u32 uoPub, uoLive;
		u32 events;
		struct { u64 visible; u32 bits; } event[2];
		s64 limit;
		u64 clean[2];
		s64 left;
		u32 jumpPC;
		u32 exit;
		void* arith;
	};

	#define NX_PARAMS const u8* r, VURegs* vu, u8* mem, Ctx* cx, const Block* nb, u64 clean0, u64 clean1, s64 left, float32x4_t acc
	#define NX_ARGS r, vu, mem, cx, nb, clean0, clean1, left, acc
	#if NX_PRESERVE_NONE
	#define NX_CC __attribute__((preserve_none))
	#else
	#define NX_CC
	#endif
	#define NX_HOT [[gnu::noinline]] static void NX_CC
	#define NX_COLD [[gnu::noinline, gnu::cold]] static void NX_CC

	using Fn = void(NX_CC*)(NX_PARAMS);

	struct Rec
	{
		Fn fn;
		u16 a, b, c, d, e, f, g, h;
		union
		{
			const void* ptr;
			struct { u32 lo, hi; };
		};
	};
	static_assert(sizeof(Rec) == 32);

	struct JumpRec;
	struct EndRec
	{
		Fn fn;
		const Block* next;
		u64 keep0, keep1, gen0, gen1;
		u32 len;
		u32 hits;
		Block* self;
		JumpRec* jump;
		Key key;
		const Block* stallNext;
		u32 pc;
		u32 pairs;
		u32 kickReg;
		u32 branchAt;
		u32 index;
		u32 lastAt;
	};
	constexpr u32 NoBranch = ~0u;

	struct JumpRec
	{
		Fn fn;
		const Block* taken;
		const Block* fall;
		u16 is, it, old, link;
		u32 pc;
		u32 fallPC;
		u32 linkValue;
	};

	struct Wish
	{
		u64 lanes[2];
	};

	struct Doubt
	{
		u64 lanes[2];
		u64 pairs;
		u32 times;
	};

	struct Stream
	{
		const u8* base;
		u32* at;
		Rec** sides;
		u8* last;
		u32** sideAt;
	};

	struct Block
	{
		u32 gen;
		u32 len;
		u64 need0, need1;
		const u8* fast;
		Stream safe;
		Stream main;
		Key key;
		Block* chain;
		const u32* words;
		const struct Run* runs;
		EndRec** ends;
		Doubt doubt;
		Wish* granted;
		u32 pc, pairs, runCount, endCount;
		u32 scans, follow, maxPairs, misses;
		bool bail, stale;
	};
	struct Run
	{
		u32 pc, pairs;
	};

	#define NX_NEXT(size) \
		do { r += (size); [[clang::musttail]] return (*reinterpret_cast<const Fn*>(r))(NX_ARGS); } while (0)
	#define NX_REC const Rec& q = *reinterpret_cast<const Rec*>(r)

	template <class T>
	[[gnu::always_inline]] inline T& At(void* base, u32 offset)
	{
		return *reinterpret_cast<T*>(static_cast<u8*>(base) + offset);
	}

	constexpr u32 ViOff(u32 i) { return u32(offsetof(VURegs, VI) + i * sizeof(REG_VI)); }
	constexpr u32 VfOff(u32 i) { return u32(offsetof(VURegs, VF) + i * 16); }

	struct alignas(64) MaskTable
	{
		u32 m[16][4];
	};
	constexpr MaskTable MakeMasks()
	{
		MaskTable t{};
		for (unsigned i = 0; i < 16; ++i)
			for (unsigned l = 0; l < 4; ++l)
				t.m[i][l] = (i & (8u >> l)) ? ~0u : 0u;
		return t;
	}
	alignas(64) inline constexpr MaskTable Masks = MakeMasks();
	[[gnu::always_inline]] inline uint32x4_t MaskAt(u32 m) { return vld1q_u32(Masks.m[m]); }

	constexpr u64 CleanAcc = 1, CleanAcc3 = 2, CleanQ = 4, CleanPendingQ = 8;

	constexpr bool IsClean(u32 w)
	{
		const u32 e = w & 0x7f800000u;
		return e ? e != 0x7f800000u : (w << 1) == 0;
	}
	[[gnu::always_inline]] inline uint32x4_t CleanLanes(uint32x4_t w)
	{
		const uint32x4_t m = vshlq_n_u32(w, 1);
		const uint32x4_t normal = vcltq_u32(vsubq_u32(m, vdupq_n_u32(0x01000000u)), vdupq_n_u32(0xfe000000u));
		return vorrq_u32(normal, vceqzq_u32(m));
	}

	enum Stat : u32
	{
		StPairs, StBuilt, StDeclined, StBailPairs,
		StDeclineWorker, StDeclineProfile, StDeclinePipes, StDeclineFlags,
		StBailCode, StBailBudget, StBailClock,
		StPrograms, StBlocks, StSafeBlocks, StProofMiss, StProofScan, StKicks, StKickStalls, StKickTouch, StSafeOps, StFlush,
		StEndMiss, StExits, StRemade, StDoubts, StFlips, StCount
	};
	extern u64 g_stat[StCount];
}
