// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/HW/Latte/Core/Latte.h"
#include "Cafe/OS/libs/gx2/GX2_Command.h"
#include "Cafe/OS/libs/gx2/GX2_Event.h"
#include "state_parts.h"

extern MPTR gx2CurrentContextStateMPTR;
extern uint64 lastSwapTime;
namespace TCL
{
	extern uint64 s_currentRetireMarker;
}
namespace GX2
{
	struct GX2EventFunc
	{
		MEMPTR<void> callbackFuncPtr;
		MEMPTR<void> userData;
	};
	extern GX2EventFunc s_eventCallback[GX2CallbackEventTypeCount];
	extern GX2PerCoreCBState s_mainCoreLastCommandState;
	extern bool s_cbBufferIsInternallyAllocated;
	void GX2EventStates_ClearQueue();
}

namespace nwstates
{
	namespace
	{
		struct CBRecord
		{
			uint32 buffer;
			uint32 sizeInU32s;
			uint32 write;
			uint32 isDisplayList;
		};

		struct GpuRecord
		{
			uint32 contextControl0, contextControl1;
			uint32 frameCounter, flipCounter, drawCallCounter;
			uint64 flipRequestCount;
			uint32 sharedAreaAddr;
			uint32 gx2InitCalled;
			uint32 flags;
			float tvGamma, drcGamma;
			uint32 osScreenEnabled[2], osScreenPhys[2], osScreenRequests[2], osScreenExecutes[2];
			CBRecord perCore[3];
			CBRecord mainCoreLast;
			uint32 cbInternal;
			uint32 contextStateMPTR;
			uint64 lastSwapTime;
			uint64 retireMarker;
			uint32 eventCallbacks[GX2::GX2CallbackEventTypeCount][2];
		};
		static_assert(kStateLayout == 1 && sizeof(GpuRecord) == 216);
		static_assert(sizeof(LatteGPUState.contextRegister) == 262144);
		static_assert(sizeof(LatteGPUState.contextRegisterShadowAddr) == 262144);

		CBRecord ToRecord(const GX2::GX2PerCoreCBState& s)
		{
			return {memory_getVirtualOffsetFromPointer(s.bufferPtr), s.bufferSizeInU32s, memory_getVirtualOffsetFromPointer(s.currentWritePtr), s.isDisplayList ? 1u : 0u};
		}

		void FromRecord(GX2::GX2PerCoreCBState& s, const CBRecord& r)
		{
			s.bufferPtr = r.buffer ? (uint32be*)memory_getPointerFromVirtualOffset(r.buffer) : nullptr;
			s.bufferSizeInU32s = r.sizeInU32s;
			s.currentWritePtr = r.write ? (uint32be*)memory_getPointerFromVirtualOffset(r.write) : nullptr;
			s.isDisplayList = r.isDisplayList != 0;
		}
	}

	void SaveGpu(StateWriter& w)
	{
		auto& g = LatteGPUState;
		w.Write(g.contextRegister, sizeof(g.contextRegister));
		w.Write(g.contextRegisterShadowAddr, sizeof(g.contextRegisterShadowAddr));
		GpuRecord r{};
		r.contextControl0 = g.contextControl0;
		r.contextControl1 = g.contextControl1;
		r.frameCounter = g.frameCounter;
		r.flipCounter = g.flipCounter;
		r.drawCallCounter = g.drawCallCounter;
		r.flipRequestCount = g.flipRequestCount.load();
		r.sharedAreaAddr = g.sharedAreaAddr;
		r.gx2InitCalled = g.gx2InitCalled;
		r.flags = (g.isDRCPrimary ? 1 : 0) | (g.tvBufferUsesSRGB ? 2 : 0) | (g.drcBufferUsesSRGB ? 4 : 0);
		r.tvGamma = g.tvGamma;
		r.drcGamma = g.drcGamma;
		for (int i = 0; i < 2; i++)
		{
			r.osScreenEnabled[i] = g.osScreen.screen[i].isEnabled ? 1 : 0;
			r.osScreenPhys[i] = g.osScreen.screen[i].physPtr;
			r.osScreenRequests[i] = g.osScreen.screen[i].flipRequestCount.load();
			r.osScreenExecutes[i] = g.osScreen.screen[i].flipExecuteCount.load();
		}
		for (int i = 0; i < 3; i++)
			r.perCore[i] = ToRecord(GX2::s_perCoreCBState[i]);
		r.mainCoreLast = ToRecord(GX2::s_mainCoreLastCommandState);
		r.cbInternal = GX2::s_cbBufferIsInternallyAllocated ? 1 : 0;
		r.contextStateMPTR = gx2CurrentContextStateMPTR;
		r.lastSwapTime = lastSwapTime;
		r.retireMarker = TCL::s_currentRetireMarker;
		for (size_t i = 0; i < GX2::GX2CallbackEventTypeCount; i++)
		{
			r.eventCallbacks[i][0] = GX2::s_eventCallback[i].callbackFuncPtr.GetMPTR();
			r.eventCallbacks[i][1] = GX2::s_eventCallback[i].userData.GetMPTR();
		}
		w.Put(r);
	}

	bool ReadGpu(StateReader& rd, GpuBlob& out)
	{
		out.registers.resize(sizeof(LatteGPUState.contextRegister) + sizeof(LatteGPUState.contextRegisterShadowAddr));
		out.record.resize(sizeof(GpuRecord));
		return rd.Read(out.registers.data(), out.registers.size()) && rd.Read(out.record.data(), out.record.size());
	}

	void RestoreGpu(const GpuBlob& in)
	{
		auto& g = LatteGPUState;
		memcpy(g.contextRegister, in.registers.data(), sizeof(g.contextRegister));
		memcpy(g.contextRegisterShadowAddr, in.registers.data() + sizeof(g.contextRegister), sizeof(g.contextRegisterShadowAddr));
		GpuRecord r;
		memcpy(&r, in.record.data(), sizeof(r));
		g.contextControl0 = r.contextControl0;
		g.contextControl1 = r.contextControl1;
		g.frameCounter = r.frameCounter;
		g.flipCounter = r.flipCounter;
		g.drawCallCounter = r.drawCallCounter;
		g.flipRequestCount = r.flipRequestCount;
		g.sharedAreaAddr = r.sharedAreaAddr;
		g.sharedArea = r.sharedAreaAddr ? (gx2GPUSharedArea_t*)memory_getPointerFromVirtualOffset(r.sharedAreaAddr) : nullptr;
		g.gx2InitCalled = r.gx2InitCalled;
		g.isDRCPrimary = (r.flags & 1) != 0;
		g.tvBufferUsesSRGB = (r.flags & 2) != 0;
		g.drcBufferUsesSRGB = (r.flags & 4) != 0;
		g.tvGamma = r.tvGamma;
		g.drcGamma = r.drcGamma;
		for (int i = 0; i < 2; i++)
		{
			g.osScreen.screen[i].isEnabled = r.osScreenEnabled[i] != 0;
			g.osScreen.screen[i].physPtr = r.osScreenPhys[i];
			g.osScreen.screen[i].flipRequestCount = r.osScreenRequests[i];
			g.osScreen.screen[i].flipExecuteCount = r.osScreenExecutes[i];
		}
		for (int i = 0; i < 3; i++)
			FromRecord(GX2::s_perCoreCBState[i], r.perCore[i]);
		FromRecord(GX2::s_mainCoreLastCommandState, r.mainCoreLast);
		GX2::s_cbBufferIsInternallyAllocated = r.cbInternal != 0;
		gx2CurrentContextStateMPTR = r.contextStateMPTR;
		lastSwapTime = r.lastSwapTime;
		TCL::s_currentRetireMarker = r.retireMarker;
		for (size_t i = 0; i < GX2::GX2CallbackEventTypeCount; i++)
		{
			GX2::s_eventCallback[i].callbackFuncPtr = MEMPTR<void>(r.eventCallbacks[i][0]);
			GX2::s_eventCallback[i].userData = MEMPTR<void>(r.eventCallbacks[i][1]);
		}
		GX2::GX2EventStates_ClearQueue();
	}
}
