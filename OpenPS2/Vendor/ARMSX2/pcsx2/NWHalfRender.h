// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
#include "common/Pcsx2Types.h"
#include <atomic>

namespace NWHalfRender
{
	enum Mode : u32
	{
		ModeOff = 0,
		ModeObserve = 1,
		ModeAuto = 2,
		ModeForced = 3,
	};

	enum EERead : u32
	{
		ReadVU1Data = 0,
		ReadVU1Micro,
		ReadVU1Registers,
		ReadGSFifo,
		ReadIPU,
		ReadKinds,
	};

	extern std::atomic<u32> g_active;
	extern bool g_shadowRun;

	void OnVsyncEE();
	void NoteEERead(EERead kind);
	void Reset();

	void OnFrameMark(u32 word);
	void OnMicroWrite(u32 addr, const void* data, u32 size);
	bool BeginExecute(bool continued);
	void EndExecute();

	void OnKickTag(u32 flg);
	void OnKickAD(u32 reg);
	void OnKickRange(u32 addr, u32 bytes);

	u32 TakePacketFlags();

	void OnPacketGS(u32 flags);
	void NoteDrawGS(u32 fbp);
	void NoteTextureGS(u32 tbp0);
	void NoteDisplayGS(bool changed);
	bool HoldDisplayGS(u32 pmode, u32 fbp1, u32 fbp2);

	void Report(u64 from, u64 to);

#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
	struct PageSpan
	{
		u32 start = 0;
		u32 count = 0;
	};
	struct DrawPages
	{
		PageSpan frame, depth, texture;
		u32 frameKey = 0, depthKey = 0;
	};

	extern bool g_gsDrawChecks;
	extern bool g_dropDraw;

	u32 TakeVsyncWord();

	void OnVsyncGS(u32 word);
	bool DropDrawGS(const DrawPages& pages);
	void NoteUploadGS(PageSpan dest);
	void NoteMoveGS(PageSpan src, PageSpan dest);
	void NoteReadbackGS(PageSpan src);
	void NoteEEReadVU1Data(u32 addr);
	bool HoldTaintedGS(PageSpan a, PageSpan b);
	bool HoldSkipsMergeGS();
	bool PacedFrameGenGS();
	u32 SaverFrameVsyncsGS();
	bool ReadsPreviousFrame();
	bool FeedbackRefused();
#endif
}

#define NW_HALF_RENDER_KICK_TAG(flg) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::OnKickTag(flg); } while (0)
#define NW_HALF_RENDER_KICK_AD(reg) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::OnKickAD(reg); } while (0)
#define NW_HALF_RENDER_KICK_RANGE(addr, bytes) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::OnKickRange(addr, bytes); } while (0)
#define NW_HALF_RENDER_EE_READ(kind) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::NoteEERead(NWHalfRender::kind); } while (0)
#define NW_HALF_RENDER_NOTE_DRAW(fbp) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::NoteDrawGS(fbp); } while (0)
#define NW_HALF_RENDER_NOTE_TEXTURE(tbp0) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::NoteTextureGS(tbp0); } while (0)
#define NW_HALF_RENDER_SHADOW_RUN() (NWHalfRender::g_shadowRun)
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
#define NW_HALF_RENDER_TAKE_DROP() (NWHalfRender::g_dropDraw ? (NWHalfRender::g_dropDraw = false, true) : false)
#define NW_HALF_RENDER_EE_READ_VU1DATA(addr) do { if (NWHalfRender::g_active.load(std::memory_order_relaxed)) NWHalfRender::NoteEEReadVU1Data(addr); } while (0)
#else
#define NW_HALF_RENDER_TAKE_DROP() (false)
#define NW_HALF_RENDER_EE_READ_VU1DATA(addr) NW_HALF_RENDER_EE_READ(ReadVU1Data)
#endif
#else
#define NW_HALF_RENDER_TAKE_DROP() (false)
#define NW_HALF_RENDER_EE_READ_VU1DATA(addr) do {} while (0)
#define NW_HALF_RENDER_KICK_TAG(flg) do {} while (0)
#define NW_HALF_RENDER_KICK_AD(reg) do {} while (0)
#define NW_HALF_RENDER_KICK_RANGE(addr, bytes) do {} while (0)
#define NW_HALF_RENDER_EE_READ(kind) do {} while (0)
#define NW_HALF_RENDER_NOTE_DRAW(fbp) do {} while (0)
#define NW_HALF_RENDER_NOTE_TEXTURE(tbp0) do {} while (0)
#define NW_HALF_RENDER_SHADOW_RUN() (false)
#endif
