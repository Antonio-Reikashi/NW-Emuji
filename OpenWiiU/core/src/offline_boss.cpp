// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/IOSU/iosu_types_common.h"
#include "Cafe/IOSU/nn/iosu_nn_service.h"
#include "Cafe/IOSU/nn/boss/boss_common.h"

#include <array>
#include <map>
#include <utility>

namespace iosu::boss
{
	namespace
	{
		using ::nn::boss::BossCommandId;
		using ::nn::boss::TaskTurnState;

		constexpr nnResult kDone = 0x200080;
		constexpr nnResult kNoData = 0xA025AA00;

		constinit IOSUStaticData s_guestData;
		nn::IPCService::WorkArea s_queue(s_guestData);

		class OfflineBoss : public nn::IPCService
		{
		public:
			OfflineBoss() : nn::IPCService("/dev/boss", s_queue) {}

			void Clear() { m_attempts.clear(); }

			nnResult ServiceCall(IPCServiceCall& call) override
			{
				if (call.GetServiceId() != 0)
					return kDone;
				switch (static_cast<BossCommandId>(call.GetCommandId()))
				{
				case BossCommandId::TaskIsRegistered:
					call.WriteResponse<uint8be>(m_attempts.contains(ReadTask(call)) ? 1 : 0);
					return kDone;
				case BossCommandId::TaskRegisterA:
				case BossCommandId::TaskRegisterForImmediateRunA:
					m_attempts.try_emplace(ReadTask(call), 0);
					return kDone;
				case BossCommandId::TaskUnregister:
					m_attempts.erase(ReadTask(call));
					return kDone;
				case BossCommandId::TaskRun:
				case BossCommandId::TaskStartScheduling:
					if (const auto task = m_attempts.find(ReadTask(call)); task != m_attempts.end())
						task->second++;
					return kDone;
				case BossCommandId::TaskWaitA:
					call.WriteResponse<uint8be>(1);
					return kDone;
				case BossCommandId::TaskGetTurnState:
				{
					const uint32 attempts = Attempts(call);
					call.WriteResponse<uint32be>(attempts);
					call.WriteResponse<betype<TaskTurnState>>(attempts ? TaskTurnState::DoneError : TaskTurnState::Stopped);
					return kDone;
				}
				case BossCommandId::TaskGetHttpStatusCodeA:
					call.WriteResponse<uint32be>(Attempts(call));
					call.WriteResponse<uint32be>(0);
					return kDone;
				case BossCommandId::TaskGetContentLength:
				case BossCommandId::TaskGetProcessedLength:
					call.WriteResponse<uint32be>(Attempts(call));
					call.WriteResponse<uint64be>(0);
					return kDone;
				case BossCommandId::StorageExist:
				case BossCommandId::NsDataExist:
					call.WriteResponse<uint8be>(0);
					return kDone;
				case BossCommandId::StorageGetDataList:
					call.WriteResponse<uint32be>(0);
					call.WriteResponse<uint8be>(1);
					return kNoData;
				case BossCommandId::NsDataRead:
				case BossCommandId::NsDataGetSize:
				case BossCommandId::NsDataDeleteFile:
				case BossCommandId::NsDataDeleteFileWithHistory:
					return kNoData;
				default:
					return kDone;
				}
			}

		private:
			using Task = std::pair<uint32, std::array<char, 8>>;

			static Task ReadTask(IPCServiceCall& call)
			{
				const uint32 account = call.ReadParameter<uint32be>();
				return { account, call.ReadParameter<std::array<char, 8>>() };
			}

			uint32 Attempts(IPCServiceCall& call) const
			{
				const auto task = m_attempts.find(ReadTask(call));
				return task == m_attempts.end() ? 0 : task->second;
			}

			std::map<Task, uint32> m_attempts;
		} s_service;

		class : public ::IOSUModule
		{
			void SystemLaunch() override { s_guestData.Allocate(); }
			void SystemExit() override
			{
				s_service.Stop();
				s_guestData.Deallocate();
			}
			void TitleStart() override { s_service.Start(); }
			void TitleStop() override
			{
				s_service.Stop();
				s_service.Clear();
			}
		} s_module;
	}

	IOSUModule* GetModule() { return &s_module; }
}
