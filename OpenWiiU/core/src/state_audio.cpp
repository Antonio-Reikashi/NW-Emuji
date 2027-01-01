// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/OS/libs/snd_core/ax.h"
#include "state_parts.h"

namespace snd_core
{
	struct AXUSERPROTECTION
	{
		MPTR threadMPTR;
		uint32 count;
	};
	extern std::vector<AXVPB*> __AXVoicesPerPriority[AX_PRIORITY_MAX];
	extern std::vector<AXVPB*> __AXFreeVoices;
	extern AXVPB* __AXVPBArrayPtr;
	extern uint32 __AXUserProtectionArraySize;
	extern AXUSERPROTECTION __AXUserProtectionArray[AX_MAX_VOICES];
	extern AXUSERPROTECTION __AXVoiceProtection[AX_MAX_VOICES];
	extern uint32 vpbLoopTracker_loopCount[AX_MAX_VOICES];
	extern uint32 vpbLoopTracker_prevCurrentOffset[AX_MAX_VOICES];
	extern sint32 __AXFinalMixOutputChannelCount[AX_DEV_COUNT];
	extern MPTR __AXFrameCallback;
	extern MPTR __AXAppFrameCallback[AX_APP_FRAME_CALLBACK_MAX];
	extern MPTR __AXDeviceFinalMixCallback[AX_DEV_COUNT];
	extern MPTR __AXOldAuxDRCCallbackFunc[AX_AUX_BUS_COUNT * 2];
	extern MPTR __AXOldAuxDRCCallbackUserParam[AX_AUX_BUS_COUNT * 2];
	extern MPTR __AXOldAuxTVCallbackFunc[AX_AUX_BUS_COUNT];
	extern MPTR __AXOldAuxTVCallbackUserParam[AX_AUX_BUS_COUNT];
	extern MPTR __AXAuxDRCCallbackFunc[AX_AUX_BUS_COUNT * 2];
	extern MPTR __AXAuxDRCCallbackUserParam[AX_AUX_BUS_COUNT * 2];
	extern MPTR __AXAuxTVCallbackFunc[AX_AUX_BUS_COUNT];
	extern MPTR __AXAuxTVCallbackUserParam[AX_AUX_BUS_COUNT];
	extern MPTR __AXAuxRMTCallbackFunc[AX_AUX_BUS_COUNT * 4];
	extern MPTR __AXAuxRMTCallbackUserParam[AX_AUX_BUS_COUNT * 4];
	extern uint32 __AXCurrentAuxInputFrameIndex;
	extern uint32 __AXDefaultMixerSelect;
	extern uint16 __AXMasterVolume;
	extern uint16 __AXDRCMasterVolume;
	extern sint32 __AXMode[AX_DEV_COUNT];
	extern sint32 __AXOutTVOutputChannelCount;
	extern sint32 __AXOutDRCOutputChannelCount;
}

namespace nwstates
{
	namespace
	{
		using namespace snd_core;

		struct Raw
		{
			void* p;
			size_t n;
		};

		std::vector<Raw> RawItems()
		{
			return {{__AXUserProtectionArray, sizeof(__AXUserProtectionArray)}, {__AXVoiceProtection, sizeof(__AXVoiceProtection)},
				{&__AXUserProtectionArraySize, sizeof(__AXUserProtectionArraySize)}, {vpbLoopTracker_loopCount, sizeof(vpbLoopTracker_loopCount)},
				{vpbLoopTracker_prevCurrentOffset, sizeof(vpbLoopTracker_prevCurrentOffset)},
				{__AXFinalMixOutputChannelCount, sizeof(__AXFinalMixOutputChannelCount)}, {&__AXFrameCallback, sizeof(__AXFrameCallback)},
				{__AXAppFrameCallback, sizeof(__AXAppFrameCallback)}, {__AXDeviceFinalMixCallback, sizeof(__AXDeviceFinalMixCallback)},
				{__AXOldAuxDRCCallbackFunc, sizeof(__AXOldAuxDRCCallbackFunc)}, {__AXOldAuxDRCCallbackUserParam, sizeof(__AXOldAuxDRCCallbackUserParam)},
				{__AXOldAuxTVCallbackFunc, sizeof(__AXOldAuxTVCallbackFunc)}, {__AXOldAuxTVCallbackUserParam, sizeof(__AXOldAuxTVCallbackUserParam)},
				{__AXAuxDRCCallbackFunc, sizeof(__AXAuxDRCCallbackFunc)}, {__AXAuxDRCCallbackUserParam, sizeof(__AXAuxDRCCallbackUserParam)},
				{__AXAuxTVCallbackFunc, sizeof(__AXAuxTVCallbackFunc)}, {__AXAuxTVCallbackUserParam, sizeof(__AXAuxTVCallbackUserParam)},
				{__AXAuxRMTCallbackFunc, sizeof(__AXAuxRMTCallbackFunc)}, {__AXAuxRMTCallbackUserParam, sizeof(__AXAuxRMTCallbackUserParam)},
				{&__AXCurrentAuxInputFrameIndex, sizeof(__AXCurrentAuxInputFrameIndex)}, {&__AXDefaultMixerSelect, sizeof(__AXDefaultMixerSelect)},
				{&__AXMasterVolume, sizeof(__AXMasterVolume)}, {&__AXDRCMasterVolume, sizeof(__AXDRCMasterVolume)}, {__AXMode, sizeof(__AXMode)},
				{&__AXOutTVOutputChannelCount, sizeof(__AXOutTVOutputChannelCount)}, {&__AXOutDRCOutputChannelCount, sizeof(__AXOutDRCOutputChannelCount)}};
		}

		void PutList(StateWriter& w, const std::vector<AXVPB*>& v)
		{
			uint32 n = (uint32)v.size();
			w.Put(n);
			for (AXVPB* p : v)
			{
				uint32 i = (uint32)(p - __AXVPBArrayPtr);
				w.Put(i);
			}
		}

		bool GetList(StateReader& r, std::vector<uint32>& v)
		{
			uint32 n;
			if (!r.Get(n) || n > (uint32)AX_MAX_VOICES)
				return false;
			v.resize(n);
			return n == 0 || r.Read(v.data(), n * 4);
		}
	}

	void SaveAudio(StateWriter& w)
	{
		uint32 ready = __AXVPBArrayPtr ? 1 : 0;
		w.Put(ready);
		for (auto& item : RawItems())
			w.Write(item.p, item.n);
		if (!ready)
			return;
		for (int i = 0; i < AX_PRIORITY_MAX; i++)
			PutList(w, __AXVoicesPerPriority[i]);
		PutList(w, __AXFreeVoices);
	}

	bool ReadAudio(StateReader& r, AudioBlob& out)
	{
		uint32 ready;
		if (!r.Get(ready))
			return false;
		out.ready = ready != 0;
		size_t total = 0;
		for (auto& item : RawItems())
			total += item.n;
		out.raw.resize(total);
		if (!r.Read(out.raw.data(), total))
			return false;
		out.lists.clear();
		if (!out.ready)
			return true;
		out.lists.resize(AX_PRIORITY_MAX + 1);
		for (auto& l : out.lists)
			if (!GetList(r, l))
				return false;
		for (auto& l : out.lists)
			for (uint32 i : l)
				if (i >= (uint32)AX_MAX_VOICES)
					return false;
		return true;
	}

	void RestoreAudio(const AudioBlob& in)
	{
		size_t pos = 0;
		for (auto& item : RawItems())
		{
			memcpy(item.p, in.raw.data() + pos, item.n);
			pos += item.n;
		}
		if (!in.ready || !__AXVPBArrayPtr)
			return;
		for (int i = 0; i <= AX_PRIORITY_MAX; i++)
		{
			auto& dst = i < AX_PRIORITY_MAX ? __AXVoicesPerPriority[i] : __AXFreeVoices;
			dst.clear();
			for (uint32 v : in.lists[i])
				dst.push_back(__AXVPBArrayPtr + v);
		}
	}
}
