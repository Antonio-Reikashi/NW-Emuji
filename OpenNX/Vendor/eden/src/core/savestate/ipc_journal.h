// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

#include "common/common_types.h"
#include "core/savestate/journal_policy.h"
#include "core/savestate/state_io.h"

namespace Kernel {
class KAutoObject;
class KClientSession;
class KProcess;
class KServerSession;
}

namespace Service {
class HLERequestContext;
class SessionRequestManager;
}

namespace Core::SaveState {

namespace Origin {
constexpr u64 GuestTag = u64{1} << 63;
constexpr u64 ReplyTag = u64{1} << 62;
constexpr u64 ConnectTag = u64{1} << 61;

constexpr u64 Reply(u64 seq, u32 slot) {
    return ReplyTag | (seq << 4) | (slot & 0xF);
}
constexpr u64 Connect(u64 seq) {
    return ConnectTag | seq;
}
constexpr u64 Guest(u64 serial) {
    return GuestTag | serial;
}
constexpr bool IsGuest(u64 origin) {
    return (origin & GuestTag) != 0;
}
}

struct InputObject {
    u64 origin{};
    u32 class_token{};
    u32 permission{};
    u64 address{};
    u64 size{};
};
static_assert(sizeof(InputObject) == 32);

struct JournalEntry {
    enum class Kind : u8 {
        Request,
        NamedConnect,
        SessionClosed,
    };
    Kind kind{};
    u64 seq{};
    u64 target{};
    u64 client_thread_id{};
    std::string name;
    u32 command_type{};
    u32 command{};
    std::vector<u32> message;
    struct Buffer {
        u64 address{};
        std::vector<u8> bytes;
    };
    std::vector<Buffer> inputs;
    std::vector<InputObject> input_objects;
    std::vector<u32> response;
    std::vector<u64> outputs;
    u32 target_object{};
    u32 closes_object{};
    std::vector<u32> output_objects;
};

class IpcJournal {
public:
    static IpcJournal& Instance();

    void SetEnabled(bool enabled);
    bool IsEnabled() const {
        return m_enabled;
    }
    void SetApplicationProcess(const Kernel::KProcess* process);
    void Clear();

    void OnRequest(Service::HLERequestContext& context, Service::SessionRequestManager& manager);
    void OnReply(Service::HLERequestContext& context);
    void OnSessionDestroyed(Kernel::KServerSession& session);
    void OnNamedConnect(const Kernel::KProcess& process, const char* name,
                        Kernel::KClientSession& session);

    u64 OriginOf(Kernel::KAutoObject& object);

    std::vector<JournalEntry> Snapshot();

    void ExpectObjects(std::vector<u32> numbers);
    u32 TakeExpectedObject();
    void Reset(std::vector<JournalEntry> entries, u64 next_guest_serial);
    u64 NextGuestSerial() const;
    bool IsIncomplete() const {
        return m_incomplete;
    }

    u64 RecordedBytes() const;

private:
    u64 OriginOfLocked(Kernel::KAutoObject& object);
    void PruneIfLarge();
    void NoteDevice(const JournalEntry& e);
    void ForgetDevices();

    bool m_enabled{};
    bool m_incomplete{};
    std::atomic<const Kernel::KProcess*> m_application{};
    mutable std::mutex m_mutex;
    std::vector<JournalEntry> m_entries;
    u64 m_next_seq{1};
    u64 m_next_guest_serial{1};
    u64 m_bytes{};
    size_t m_prune_at{4096};
    std::array<std::atomic<DriverDevice>, 4096> m_devices{};
    std::vector<u32> m_expected_objects;
    size_t m_expected_next{};
};

void WriteJournal(StateWriter& w, const std::vector<JournalEntry>& entries);
bool ReadJournal(StateReader& r, std::vector<JournalEntry>& entries, std::string& error);

}
