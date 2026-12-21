// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <format>

#include "common/assert.h"
#include "common/fiber.h"
#include "common/logging.h"
#include "core/core.h"
#include "core/cpu_manager.h"
#include "core/hle/kernel/k_address_arbiter.h"
#include "core/hle/kernel/k_condition_variable.h"
#include "core/hle/kernel/k_hardware_timer.h"
#include "core/hle/kernel/k_light_lock.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_scheduler.h"
#include "core/hle/kernel/k_scoped_lock.h"
#include "core/hle/kernel/k_synchronization_object.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/k_thread_queue.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/physical_core.h"
#include "core/hle/kernel/svc_results.h"
#include "core/savestate/guest_threads.h"

namespace Core::SaveState {

namespace {

using Kernel::KThreadWaitKind;
using Phase = GuestThreadRecord::Phase;

constexpr u8 SvcSleepThread = 0x0B;
constexpr u8 SvcWaitSynchronization = 0x18;
constexpr u8 SvcArbitrateLock = 0x1A;
constexpr u8 SvcWaitProcessWideKeyAtomic = 0x1C;
constexpr u8 SvcSendSyncRequest = 0x21;
constexpr u8 SvcWaitForAddress = 0x34;

bool KindMatchesCall(KThreadWaitKind kind, u8 svc_id) {
    switch (kind) {
    case KThreadWaitKind::Sleep:
        return svc_id == SvcSleepThread;
    case KThreadWaitKind::Synchronization:
        return svc_id == SvcWaitSynchronization;
    case KThreadWaitKind::LockOwner:
        return svc_id == SvcArbitrateLock;
    case KThreadWaitKind::ConditionVariable:
        return svc_id == SvcWaitProcessWideKeyAtomic;
    case KThreadWaitKind::AddressArbiter:
        return svc_id == SvcWaitForAddress;
    case KThreadWaitKind::IpcRequest:
        return svc_id == SvcSendSyncRequest;
    default:
        return false;
    }
}

void FinishSupervisorCall(Core::System& system, Kernel::KThread* thread, Phase phase, u8 svc_id,
                          std::vector<Kernel::KSynchronizationObject*> held_objects) {
    auto& kernel = system.Kernel();
    if (phase == Phase::Waiting || phase == Phase::WaitEnded) {
        auto& process = *thread->GetOwnerProcess();
        std::array<u64, 8> args{};
        kernel.CurrentPhysicalCore().SaveSvcArguments(process, args);

        Result result = thread->GetWaitResult();
        switch (svc_id) {
        case SvcWaitSynchronization:
            if (result == Kernel::ResultSessionClosed) {
                result = ResultSuccess;
            }
            args[0] = result.raw;
            args[1] = static_cast<u32>(thread->GetSyncedIndex());
            break;
        case SvcSleepThread:
            break;
        default:
            args[0] = result.raw;
            break;
        }
        kernel.CurrentPhysicalCore().LoadSvcArguments(process, args);

        for (auto* object : held_objects) {
            object->Close(kernel);
        }
        thread->ReleaseRebuiltWait();
        thread->GetStackParameters().is_calling_svc = false;
    }
    LOG_DEBUG(Kernel, "Rebuilt thread {} resumed ({}, svc {:#x})", thread->GetThreadId(),
              PhaseName(phase), svc_id);
}

}

std::shared_ptr<Common::Fiber> MakeResumeFiber(
    Core::System& system, Kernel::KThread* thread, Phase phase, u8 svc_id,
    std::vector<Kernel::KSynchronizationObject*> held_objects) {
    auto entry = system.GetCpuManager().GetGuestThreadResumeFunc(
        system.Kernel(), [&system, thread, phase, svc_id, held = std::move(held_objects)] {
            FinishSupervisorCall(system, thread, phase, svc_id, held);
        });
    return std::make_shared<Common::Fiber>(std::move(entry));
}

const char* PhaseName(Phase phase) {
    switch (phase) {
    case Phase::NotStarted:
        return "not-started";
    case Phase::User:
        return "user";
    case Phase::Waiting:
        return "waiting";
    case Phase::WaitEnded:
        return "wait-ended";
    }
    return "?";
}

const char* WaitKindName(KThreadWaitKind kind) {
    switch (kind) {
    case KThreadWaitKind::Other:
        return "other";
    case KThreadWaitKind::Synchronization:
        return "sync";
    case KThreadWaitKind::ConditionVariable:
        return "condvar";
    case KThreadWaitKind::LockOwner:
        return "lock";
    case KThreadWaitKind::AddressArbiter:
        return "arbiter";
    case KThreadWaitKind::Sleep:
        return "sleep";
    case KThreadWaitKind::IpcRequest:
        return "ipc";
    }
    return "?";
}

bool CanDescribeThreads(const Core::System& system, std::string& reason) {
    if (!system.Kernel().IsMulticore()) {
        reason = "single-core mode is not supported";
        return false;
    }
    return true;
}

bool RewindSupervisorCall(Kernel::Svc::ThreadContext& context, bool is_64_bit) {
    if (is_64_bit) {
        context.pc -= 4;
        return true;
    }
    constexpr u32 Thumb = 1u << 5;
    constexpr u32 ConditionalBlock = 0x0600'FC00;
    const bool thumb = (context.pstate & Thumb) != 0;
    if (thumb && (context.pstate & ConditionalBlock) != 0) {
        return false;
    }
    context.r[15] -= thumb ? 2 : 4;
    context.pc = context.r[15];
    return true;
}

bool CaptureGuestThreads(Core::System& system, Kernel::KProcess& process,
                         std::vector<GuestThreadRecord>& out, std::string& reason,
                         bool allow_ipc_rewind) {
    auto& kernel = system.Kernel();
    out.clear();


    Kernel::KScopedLightLock list_lock{process.GetListLock()};
    Kernel::KScopedSchedulerLock sl{kernel};

    for (auto& thread : process.GetThreadList()) {
        GuestThreadRecord rec;
        rec.thread = std::addressof(thread);
        rec.thread_id = thread.GetThreadId();
        rec.priority = thread.GetPriority();
        rec.base_priority = thread.GetBasePriority();
        rec.active_core = thread.GetActiveCore();
        rec.context = thread.GetContext();

        const auto state = thread.GetState();
        const auto& sp = thread.GetStackParameters();
        rec.svc_id = sp.current_svc_id;

        if (state == Kernel::ThreadState::Terminated) {
            continue;
        }
        if (state == Kernel::ThreadState::Initialized) {
            rec.phase = Phase::NotStarted;
            out.push_back(std::move(rec));
            continue;
        }

        if (!sp.is_calling_svc) {
            if (state != Kernel::ThreadState::Runnable) {
                reason = std::format("thread {} waits outside a supervisor call", rec.thread_id);
                return false;
            }
            rec.phase = Phase::User;
            out.push_back(std::move(rec));
            continue;
        }

        if (state == Kernel::ThreadState::Waiting) {
            auto* queue = thread.GetWaitQueue();
            rec.kind = queue != nullptr ? queue->GetWaitKind() : KThreadWaitKind::Other;
            if (!KindMatchesCall(rec.kind, rec.svc_id)) {
                reason = std::format("thread {} waits ({}) inside svc {:#x}", rec.thread_id,
                                     WaitKindName(rec.kind), rec.svc_id);
                return false;
            }
            if (rec.kind == KThreadWaitKind::IpcRequest) {
                if (!allow_ipc_rewind) {
                    reason = std::format("thread {} has a request in flight", rec.thread_id);
                    return false;
                }
                rec.phase = Phase::User;
                rec.kind = KThreadWaitKind::Other;
                if (!RewindSupervisorCall(rec.context, process.Is64Bit())) {
                    reason = std::format("thread {} makes a request in a conditional block",
                                         rec.thread_id);
                    return false;
                }
                out.push_back(std::move(rec));
                continue;
            }
            rec.phase = Phase::Waiting;
            if (queue->GetHardwareTimer() != nullptr) {
                rec.timer_time = thread.GetTime();
            }
            switch (rec.kind) {
            case KThreadWaitKind::Synchronization: {
                auto objects = queue->GetWaitObjects();
                rec.objects.assign(objects.begin(), objects.end());
                break;
            }
            case KThreadWaitKind::ConditionVariable:
                rec.on_condition_variable = thread.GetConditionVariableTree() != nullptr;
                rec.address = GetInteger(thread.GetAddressKey());
                rec.value = thread.GetAddressKeyValue();
                if (rec.on_condition_variable) {
                    rec.key = thread.GetConditionVariableKey();
                } else {
                    rec.lock_owner = thread.GetLockOwner(kernel);
                }
                break;
            case KThreadWaitKind::LockOwner:
                rec.address = GetInteger(thread.GetAddressKey());
                rec.value = thread.GetAddressKeyValue();
                rec.lock_owner = thread.GetLockOwner(kernel);
                break;
            case KThreadWaitKind::AddressArbiter:
                rec.address = thread.GetAddressArbiterKey();
                break;
            default:
                break;
            }
            if ((rec.kind == KThreadWaitKind::LockOwner ||
                 (rec.kind == KThreadWaitKind::ConditionVariable && !rec.on_condition_variable)) &&
                rec.lock_owner == nullptr) {
                reason = std::format("thread {} waits for a lock without an owner", rec.thread_id);
                return false;
            }
            out.push_back(std::move(rec));
            continue;
        }

        rec.kind = thread.GetLastWaitKind();
        if (thread.GetWaitQueue() != nullptr || !KindMatchesCall(rec.kind, rec.svc_id)) {
            reason = std::format("thread {} is inside svc {:#x}", rec.thread_id, rec.svc_id);
            return false;
        }
        rec.phase = Phase::WaitEnded;
        rec.wait_result = thread.GetWaitResult();
        rec.synced_index = thread.GetSyncedIndex();
        if (rec.kind == KThreadWaitKind::Synchronization) {
            const auto count = static_cast<size_t>(static_cast<s32>(rec.context.r[2]));
            auto buffer = thread.GetSynchronizationObjectBuffer();
            rec.objects.assign(buffer.begin(), buffer.begin() + std::min(count, buffer.size()));
        }
        out.push_back(std::move(rec));
    }
    return true;
}

void RebuildGuestThreads(Core::System& system, Kernel::KProcess& process,
                         std::vector<GuestThreadRecord>& records,
                         std::vector<std::shared_ptr<Common::Fiber>>& retired_fibers) {
    auto& kernel = system.Kernel();
    auto& timer = kernel.HardwareTimer();

    {
        Kernel::KScopedSchedulerLock sl{kernel};

        for (auto& rec : records) {
            if (rec.phase != Phase::Waiting) {
                continue;
            }
            Kernel::KThread* thread = rec.thread;

            thread->GetWaitQueue()->DetachLinks(kernel, thread);
            switch (rec.kind) {
            case KThreadWaitKind::ConditionVariable:
                if (rec.on_condition_variable) {
                    auto* tree = thread->GetConditionVariableTree();
                    tree->erase(tree->iterator_to(*thread));
                    thread->ClearConditionVariable();
                } else {
                    rec.lock_owner->RemoveWaiter(kernel, thread);
                }
                break;
            case KThreadWaitKind::LockOwner:
                rec.lock_owner->RemoveWaiter(kernel, thread);
                break;
            case KThreadWaitKind::AddressArbiter: {
                auto* tree = thread->GetConditionVariableTree();
                tree->erase(tree->iterator_to(*thread));
                thread->ClearAddressArbiter();
                break;
            }
            default:
                break;
            }
            if (rec.timer_time > 0) {
                timer.CancelTask(thread);
            }

            std::unique_ptr<Kernel::KThreadQueue> queue;
            switch (rec.kind) {
            case KThreadWaitKind::Synchronization:
                queue = Kernel::KSynchronizationObject::RebuildWait(kernel, thread, rec.objects);
                break;
            case KThreadWaitKind::ConditionVariable:
                queue = process.GetConditionVariable().RebuildWait(
                    thread, rec.address, rec.key, rec.value,
                    rec.on_condition_variable ? nullptr : rec.lock_owner);
                break;
            case KThreadWaitKind::LockOwner:
                queue = Kernel::KConditionVariable::RebuildLockWait(kernel, thread, rec.lock_owner,
                                                                    rec.address, rec.value);
                break;
            case KThreadWaitKind::AddressArbiter:
                queue = process.GetAddressArbiter().RebuildWait(thread, rec.address);
                break;
            case KThreadWaitKind::Sleep:
                queue = Kernel::KThread::RebuildSleep(kernel);
                break;
            default:
                UNREACHABLE();
            }
            if (rec.timer_time > 0) {
                timer.RegisterAbsoluteTask(thread, rec.timer_time);
                queue->SetHardwareTimer(std::addressof(timer));
            }
            thread->AdoptRebuiltWait(kernel, std::move(queue));
        }
    }

    for (auto& rec : records) {
        if (rec.phase == Phase::NotStarted) {
            continue;
        }
        Kernel::KThread* thread = rec.thread;
        const Phase phase = rec.phase;
        const u8 svc_id = rec.svc_id;
        std::vector<Kernel::KSynchronizationObject*> held;
        if (rec.kind == KThreadWaitKind::Synchronization &&
            (phase == Phase::Waiting || phase == Phase::WaitEnded)) {
            held = rec.objects;
        }
        retired_fibers.push_back(thread->ReplaceHostContext(
            MakeResumeFiber(system, thread, phase, svc_id, std::move(held))));
    }
}

}
