// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/svc_types.h"
#include "common/result.h"

namespace Common {
class Fiber;
}

namespace Core {
class System;
}

namespace Kernel {
class KProcess;
class KSynchronizationObject;
}

namespace Core::SaveState {

struct GuestThreadRecord {
    enum class Phase : u8 {
        NotStarted,
        User,
        Waiting,
        WaitEnded,
    };

    Kernel::KThread* thread{};
    u64 thread_id{};
    Phase phase{};
    Kernel::KThreadWaitKind kind{};
    u8 svc_id{};
    s32 priority{};
    s32 base_priority{};
    s32 active_core{};
    Kernel::Svc::ThreadContext context{};

    std::vector<Kernel::KSynchronizationObject*> objects;
    u64 address{};
    u64 key{};
    u32 value{};
    bool on_condition_variable{};
    Kernel::KThread* lock_owner{};
    s64 timer_time{};

    Result wait_result{ResultSuccess};
    s32 synced_index{-1};
};

const char* PhaseName(GuestThreadRecord::Phase phase);
const char* WaitKindName(Kernel::KThreadWaitKind kind);

bool CanDescribeThreads(const Core::System& system, std::string& reason);

bool RewindSupervisorCall(Kernel::Svc::ThreadContext& context, bool is_64_bit);

bool CaptureGuestThreads(Core::System& system, Kernel::KProcess& process,
                         std::vector<GuestThreadRecord>& out, std::string& reason,
                         bool allow_ipc_rewind = false);

std::shared_ptr<Common::Fiber> MakeResumeFiber(
    Core::System& system, Kernel::KThread* thread, GuestThreadRecord::Phase phase, u8 svc_id,
    std::vector<Kernel::KSynchronizationObject*> held_objects);

void RebuildGuestThreads(Core::System& system, Kernel::KProcess& process,
                         std::vector<GuestThreadRecord>& records,
                         std::vector<std::shared_ptr<Common::Fiber>>& retired_fibers);

}
