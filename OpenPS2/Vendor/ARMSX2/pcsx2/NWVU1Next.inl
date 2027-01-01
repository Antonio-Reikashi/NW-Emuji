// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Common.h"
#include "Config.h"
#include "GS.h"
#include "Gif_Unit.h"
#include "MTVU.h"
#include "VUmicro.h"
#include "VUops.h"
#include "VU1Trace.h"
#include "DebugTools/Debug.h"
#include "EeFpuModel.h"
#include "NWVU1DispatchTables.h"
#include "NWVU1MetadataKnownTables.h"
#include "NWVU1OwnedContext.h"
#include "NWDiagLog.h"
#include "NWStaticRelease.h"
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
#include "NWVU1MicroIdentity.h"
#endif
#define NW_NOJIT_VU1_CACHED_ARITHMETIC 1
#include "NWVU1CachedArithmetic.inl"

#include "NWVU1Next.h"
#include "NWVU1NextCore.h"

#include <algorithm>
#include <array>
#include <bit>
#include <new>
#include <utility>

#ifndef NX_STATS
#define NX_STATS 0
#endif

extern bool NWVU1InterpreterWorkerActive();

namespace NWVU1Next
{
	namespace Arithmetic = NWVU1CachedArithmetic;

	u64 g_stat[StCount];

	enum Exit : u32 { ExitDone, ExitHandOver };
	enum Stub : u32 { StubTaken, StubFall };
	static constexpr u16 RegisterJump = 0xffffu;
	static Block s_stub[2] = {{.need0 = ~u64(0), .need1 = ~u64(0)}, {.need0 = ~u64(0), .need1 = ~u64(0)}};

	static Ctx s_ctx;
	static bool s_addSubAdmitted = true;
	static bool s_addSubExact = false;

	static void DropBlocks();

	static u32 MicroContent()
	{
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
		NWVU1MicroIdentity::Refresh(VU1.Micro);
		if (NWVU1MicroIdentity::contentId)
			return NWVU1MicroIdentity::contentId;
		static u32 unknown = 0;
		if (unknown == 0x7ffffffeu)
		{
			unknown = 0;
			DropBlocks();
		}
		return 0x80000000u | ++unknown;
#else
		static u32 number = 0;
		static unsigned seen = 0;
		const unsigned now = g_nwVU1MicroGeneration.load(std::memory_order_acquire);
		if (now != seen || !number)
		{
			seen = now;
			++number;
		}
		return number;
#endif
	}

	static const u8* SafeStream(Block* block);
	static const u8* SafeAt(Block* block, u32 section, u32 operation);
	static const u8* MakeExit(Block* block, u32 index, bool safe);
	static const Block* Find(Ctx* cx, u32 pc, const Key& key);
	static u32 s_store;
	static u32 AsksHistory(u32 pc);
	static void NoteMiss(Block* block, u64 miss0, u64 miss1);
	static void NoteSlip(Block* block, u32 pair);
	static void NoteScan(const EndRec* q, u64 miss0, u64 miss1);

#include "NWVU1NextFlags.inl"
#include "NWVU1NextUpper.inl"
#include "NWVU1NextLower.inl"
#include "NWVU1NextFlow.inl"
#include "NWVU1NextPlan.inl"
#include "NWVU1NextBuild.inl"

	static void Report()
	{
		if (!NWDiagPeriodic::Enabled())
			return;
		NW_DIAG_LINE("@@NW_VU1_PLANNED@@ programs=%llu declined=%llu (worker=%llu profile=%llu pipes=%llu flags=%llu) handed_over=%llu (code=%llu budget=%llu clock=%llu) "
			"blocks=%llu safe_ops=%llu drops=%llu", g_stat[StPrograms], g_stat[StDeclined], g_stat[StDeclineWorker], g_stat[StDeclineProfile],
			g_stat[StDeclinePipes], g_stat[StDeclineFlags], g_stat[StBailCode] + g_stat[StBailBudget] + g_stat[StBailClock],
			g_stat[StBailCode], g_stat[StBailBudget], g_stat[StBailClock], g_stat[StBuilt], g_stat[StSafeOps], g_stat[StFlush]);
	}

	static bool Admit(const Arithmetic::Context& arith)
	{
		const auto refuse = [](Stat why) {
			++g_stat[why];
			++g_stat[StDeclined];
			return false;
		};
		if (!NWVU1OwnedContext::HeldByCurrentThread() || !NWVU1InterpreterWorkerActive() || !THREAD_VU1 || TraceActive(EE.COP2))
			return refuse(StDeclineWorker);
		const u64 fpcr = arith.policy ? arith.policy->expectedFPCR : 0;
		if (!arith.admitted || !arith.normalEligible || !arith.leanReady || (arith.policy->addSubGamefix && !s_addSubAdmitted) || CHECK_XGKICKHACK ||
			(fpcr >> 22 & 7) != 7)
			return refuse(StDeclineProfile);
		const VURegs& v = VU1;
		if (v.fmaccount || v.ialucount || v.fdiv.enable || v.efu.enable || v.branch || v.ebit || v.takedelaybranch || v.VIBackupCycles ||
			v.xgkickenable || (v.VI[REG_TPC].UL & 7))
			return refuse(StDeclinePipes);
		const u32 status = v.VI[REG_STATUS_FLAG].UL;
		if ((status & 0xC0u) != 0xC0u || ((status ^ v.statusflag) & 0x3CFu) || (status >> 12) || (v.statusflag >> 12) ||
			v.macflag != v.VI[REG_MAC_FLAG].UL || (v.macflag >> 16) || v.clipflag != v.VI[REG_CLIP_FLAG].UL || (v.clipflag >> 24) ||
			v.VI[0].UL || v.VF[0].UL[0] || v.VF[0].UL[1] || v.VF[0].UL[2] || v.VF[0].UL[3] != 0x3f800000u)
			return refuse(StDeclineFlags);
		return true;
	}

	static constexpr u32 BudgetMargin = 80;

	static int Execute(u32 cycles)
	{
		if (cycles <= BudgetMargin)
			return 0;
		Arithmetic::Context arith = Arithmetic::Begin(VU1);
		if (((g_stat[StPrograms] + g_stat[StDeclined]) & 0xffffu) == 0)
			Report();
		if (!Admit(arith))
			return 0;
		if (arith.policy->addSubGamefix != s_addSubExact)
		{
			DropBlocks();
			s_addSubExact = arith.policy->addSubGamefix;
		}
		Ctx* const cx = &s_ctx;
		VURegs* const vu = &VU1;
#if defined(NW_NOJIT_EE_DIV_MEMO_FILL) && NW_NOJIT_EE_DIV_MEMO_FILL
		if (!EeFpuModel::DivFillState.load(std::memory_order_relaxed))
			EeFpuModel::DivMemoFill();
#endif
		cx->gen = cx->content = MicroContent();
		++g_stat[StPrograms];
		const u32 status = vu->VI[REG_STATUS_FLAG].UL;
		const uint32x4_t entryFlags = {MacTag, vu->macflag, status & 15u, 0};
		vst1q_u32(cx->mac[0].w, entryFlags);
		cx->clip[0] = cx->clipLive = vu->clipflag;
		cx->diPub = status & 0xC30u;
		cx->diLive = vu->statusflag & 0xC30u;
		cx->uoPub = cx->uoLive = status & 0x300u;
		cx->events = 0;
		std::memset(cx->wrote, 0, sizeof(cx->wrote));
		cx->writeAt = cx->stalls = 0;
		cx->kickLo = cx->kickLen = 0;
		cx->clean[0] = cx->clean[1] = 0;
		cx->left = cycles - BudgetMargin;
		cx->limit = static_cast<s64>(vu->cycle) + cx->left;
		cx->arith = &arith;

		Key start{};
		start.rest = (vu1Thread.vuFBRST & 0x400 ? StopsOnD : 0) | (vu1Thread.vuFBRST & 0x800 ? StopsOnT : 0);
		const Block* first = Find(cx, vu->VI[REG_TPC].UL & 0x3fffu, start);
		if (const u8* r = Enter(cx, vu, nullptr, first, start))
			(*reinterpret_cast<const Fn*>(r))(r, vu, vu->Mem, cx, nullptr, cx->clean[0], cx->clean[1], cx->left, vld1q_f32(vu->ACC.F));
		return cx->exit == ExitHandOver ? 2 : 1;
	}
}

extern "C" int NWVU1NextExecute(unsigned cycles) { return NWVU1Next::Execute(cycles); }
extern "C" void NWVU1NextReset(void)
{
	NWVU1Next::s_addSubAdmitted = Host::GetBoolSettingValue("EmuCore/Speedhacks", "NWVU1PlannedAddSub", true);
	NWVU1Next::DropBlocks();
	NWVU1Next::ForgetHabits();
}
extern "C" int NWVU1NextRelease(void)
{
	NWVU1NextReset();
	return NWStaticRelease::Zero(NWVU1Next::s_arena, sizeof(NWVU1Next::s_arena));
}
extern "C" unsigned long long NWVU1NextStat(unsigned i) { return i < NWVU1Next::StCount ? NWVU1Next::g_stat[i] : 0; }
extern "C" const char* NWVU1NextStatName(unsigned i)
{
	static const char* const names[] = {"pairs", "blocks_built", "declined", "bail_pairs", "decline_worker", "decline_profile",
		"decline_pipes", "decline_flags", "bail_code", "bail_budget", "bail_clock", "programs", "blocks_run", "to_safe", "proof_miss",
		"proof_scan", "kicks", "kick_stalls", "kick_touch", "safe_ops", "flushes", "end_miss", "exits_built", "exits_remade", "doubts", "flips"};
	static_assert(std::size(names) == NWVU1Next::StCount);
	return i < NWVU1Next::StCount ? names[i] : nullptr;
}
