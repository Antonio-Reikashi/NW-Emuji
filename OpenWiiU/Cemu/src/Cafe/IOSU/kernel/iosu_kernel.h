#pragma once
#include "Cafe/IOSU/iosu_ipc_common.h"
#include "Cafe/IOSU/iosu_types_common.h"

namespace iosu
{
	namespace kernel
	{
		using IOSMessage = uint32;

		IOSMsgQueueId IOS_CreateMessageQueue(IOSMessage* messageArray, uint32 messageCount);
		IOS_ERROR IOS_DestroyMessageQueue(IOSMsgQueueId msgQueueId);
		IOS_ERROR IOS_SendMessage(IOSMsgQueueId msgQueueId, IOSMessage message, uint32 flags);
		IOS_ERROR IOS_ReceiveMessage(IOSMsgQueueId msgQueueId, IOSMessage* messageOut, uint32 flags);

		IOS_ERROR IOS_CreateTimer(uint32 startMicroseconds, uint32 repeatMicroseconds, uint32 queueId, uint32 message);
		IOS_ERROR IOS_StopTimer(IOSTimerId timerId);
		IOS_ERROR IOS_DestroyTimer(IOSTimerId timerId);

		IOS_ERROR IOS_RegisterResourceManager(const char* devicePath, IOSMsgQueueId msgQueueId);
		IOS_ERROR IOS_DeviceAssociateId(const char* devicePath, uint32 id);
		IOS_ERROR IOS_ResourceReply(IPCCommandBody* cmd, IOS_ERROR result);

		void IPCSubmitFromCOS(uint32 ppcCoreIndex, IPCCommandBody* cmd);

		IOSUModule* GetModule();
#ifdef NW_WIIU_HOST
		struct IOSStateHandle
		{
			uint32 index;
			uint32 checkValue;
			uint32 msgQueueId;
			uint32 hasTarget;
			uint32 target;
			std::string path;
		};
		void IOSStates_SaveHandles(std::vector<IOSStateHandle>& out, uint32& counter);
		uint32 IOSStates_RestoreHandles(const std::vector<IOSStateHandle>& in, uint32 counter);
#endif
	}
}
