// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <format>

#include "common/logging.h"
#include "core/hle/kernel/k_client_session.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_server_session.h"
#include "core/hle/kernel/k_session.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/k_transfer_memory.h"
#include "core/hle/service/hle_ipc.h"
#include "core/memory.h"
#include "core/savestate/ipc_journal.h"

namespace Core::SaveState {

namespace {

constexpr size_t MessageWords = 64;
constexpr u64 MaxEntries = 50'000'000;
constexpr u64 MaxBufferBytes = 64ull << 20;

u64 ClientOrigin(Kernel::KServerSession* server_session) {
    if (server_session == nullptr || server_session->GetParent() == nullptr) {
        return 0;
    }
    return server_session->GetParent()->GetClientSession().GetSnapshotOrigin();
}

}

IpcJournal& IpcJournal::Instance() {
    static IpcJournal journal;
    return journal;
}

void IpcJournal::SetEnabled(bool enabled) {
    m_enabled = enabled;
}

void IpcJournal::SetApplicationProcess(const Kernel::KProcess* process) {
    std::scoped_lock lk{m_mutex};
    m_application = process;
}

void IpcJournal::Clear() {
    std::scoped_lock lk{m_mutex};
    m_incomplete = false;
    m_entries.clear();
    m_next_seq = 1;
    m_next_guest_serial = 1;
    m_bytes = 0;
    ForgetDevices();
    m_expected_objects.clear();
    m_prune_at = 4096;
}

u64 IpcJournal::OriginOfLocked(Kernel::KAutoObject& object) {
    if (object.GetSnapshotOrigin() == 0) {
        object.SetSnapshotOrigin(Origin::Guest(m_next_guest_serial++));
    }
    return object.GetSnapshotOrigin();
}

u64 IpcJournal::OriginOf(Kernel::KAutoObject& object) {
    std::scoped_lock lk{m_mutex};
    return OriginOfLocked(object);
}

void IpcJournal::OnRequest(Service::HLERequestContext& context,
                           Service::SessionRequestManager& manager) {
    if (!m_enabled) {
        return;
    }
    context.SetJournalSeq(0);
    auto& thread = context.GetThread();
    const u32 command_type = static_cast<u32>(context.GetCommandType());
    if (context.GetCommandType() == IPC::CommandType::Close ||
        context.GetCommandType() == IPC::CommandType::TIPC_Close) {
        return;
    }

    const u32 command = context.GetCommand();
    u32 target_object = 0;
    u32 closes_object = 0;
    Service::SessionRequestHandlerPtr object;
    const char* name = "(none)";
    if (manager.IsDomain() && context.HasDomainMessageHeader()) {
        const auto& header = context.GetDomainMessageHeader();
        const u32 object_id = header.object_id;
        if (header.command == IPC::DomainMessageHeader::CommandType::CloseVirtualHandle) {
            closes_object = object_id;
        } else {
            target_object = object_id;
        }
        if (object_id >= 1 && object_id <= manager.DomainHandlerCount()) {
            object = manager.DomainHandler(object_id - 1).lock();
            if (object) {
                name = object->GetHandlerName();
            }
        }
    } else if (manager.HasSessionHandler()) {
        name = manager.SessionHandler().GetHandlerName();
    }
    const std::string_view handler{name};
    const std::span<const u32> message{context.CommandBuffer(), MessageWords};

    if (m_application == nullptr || thread.GetOwnerProcess() != m_application) {
        return;
    }
    DriverDevice device = DriverDevice::Unknown;
    if (handler.starts_with("nvdrv")) {
        if (const auto args = RequestArgs(message); !args.empty() && args[0] < m_devices.size()) {
            device = m_devices[args[0]].load(std::memory_order_relaxed);
        }
    }
    const bool is_command = command_type == 4 || command_type == 6 || command_type >= 16;
    const bool kept =
        closes_object != 0 ||
        (is_command ? LeavesState(handler, command, message, !context.BufferDescriptorB().empty(), device)
                    : ControlLeavesState(command));
    if (!kept) {
        return;
    }

    std::scoped_lock lk{m_mutex};
    JournalEntry e;
    e.kind = JournalEntry::Kind::Request;
    e.target = ClientOrigin(context.Session());
    e.client_thread_id = thread.GetThreadId();
    e.command_type = command_type;
    e.command = command;
    e.target_object = target_object;
    e.closes_object = closes_object;
    e.name = handler;
    e.message.assign(message.begin(), message.end());
    if (e.target == 0) {
        LOG_WARNING(Service, "Request on a session the journal has not seen");
        m_incomplete = true;
    }

    auto& memory = context.GetMemory();
    u64 bytes = 0;
    const auto add_buffer = [&](u64 address, u64 size) {
        if (address == 0 || size == 0) {
            return;
        }
        JournalEntry::Buffer b;
        b.address = address;
        b.bytes.resize(size);
        memory.ReadBlockUnsafe(address, b.bytes.data(), size);
        bytes += size;
        e.inputs.push_back(std::move(b));
    };
    for (const auto& a : context.BufferDescriptorA()) {
        add_buffer(a.Address(), a.Size());
    }
    for (const auto& x : context.BufferDescriptorX()) {
        add_buffer(x.Address(), x.Size());
    }

    const auto add_object = [&](Kernel::Handle handle) {
        InputObject in;
        auto obj = context.GetObjectFromHandle<Kernel::KAutoObject>(handle);
        if (obj.IsNotNull()) {
            in.origin = OriginOfLocked(*obj);
            in.class_token = static_cast<u32>(obj->GetTypeObj().GetClassToken());
            if (auto* tm = obj->DynamicCast<Kernel::KTransferMemory*>(); tm != nullptr) {
                in.address = GetInteger(tm->GetSourceAddress());
                in.size = tm->GetSize();
                in.permission = static_cast<u32>(tm->GetOwnerPermission());
            }
        }
        e.input_objects.push_back(in);
    };
    for (const Kernel::Handle h : context.IncomingCopyHandles()) {
        add_object(h);
    }
    for (const Kernel::Handle h : context.IncomingMoveHandles()) {
        add_object(h);
    }

    e.seq = m_next_seq++;
    context.SetJournalSeq(e.seq);
    m_bytes += bytes + MessageWords * sizeof(u32);
    m_entries.push_back(std::move(e));
}

void IpcJournal::OnReply(Service::HLERequestContext& context) {
    const u64 seq = context.GetJournalSeq();
    if (!m_enabled) {
        return;
    }
    if (seq == 0 && context.OutgoingCopyObjects().empty() &&
        context.OutgoingMoveObjects().empty() && context.OutgoingObjectNumbers().empty()) {
        return;
    }
    std::scoped_lock lk{m_mutex};
    if (seq == 0) {
        if (m_application != nullptr &&
            context.GetThread().GetOwnerProcess() == m_application &&
            (!context.OutgoingCopyObjects().empty() || !context.OutgoingMoveObjects().empty() ||
             !context.OutgoingObjectNumbers().empty())) {
            LOG_WARNING(Service, "A request left out of the history returned an object");
            m_incomplete = true;
        }
        return;
    }
    auto it = std::lower_bound(m_entries.begin(), m_entries.end(), seq,
                               [](const JournalEntry& e, u64 s) { return e.seq < s; });
    if (it == m_entries.end() || it->seq != seq) {
        return;
    }
    const u32* words = context.CommandBuffer();
    it->response.assign(words, words + MessageWords);

    u32 slot = 0;
    const auto record = [&](Kernel::KAutoObject* obj) {
        u64 origin = 0;
        if (obj != nullptr) {
            if (obj->GetSnapshotOrigin() == 0) {
                obj->SetSnapshotOrigin(Origin::Reply(seq, slot));
            }
            origin = obj->GetSnapshotOrigin();
        }
        it->outputs.push_back(origin);
        ++slot;
    };
    for (auto* obj : context.OutgoingCopyObjects()) {
        record(obj);
    }
    for (auto* obj : context.OutgoingMoveObjects()) {
        record(obj);
    }
    const auto numbers = context.OutgoingObjectNumbers();
    it->output_objects.assign(numbers.begin(), numbers.end());

    if (it->name.starts_with("nvdrv") && it->command == 0 && !it->inputs.empty()) {
        NoteDevice(*it);
    }
    PruneIfLarge();
}

void IpcJournal::ForgetDevices() {
    for (auto& device : m_devices) {
        device = DriverDevice::Unknown;
    }
}

void IpcJournal::NoteDevice(const JournalEntry& e) {
    const auto& bytes = e.inputs.front().bytes;
    const std::string_view path{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    for (size_t i = PayloadStart(e.response); i + 4 < e.response.size(); ++i) {
        if (e.response[i] == 0x4F434653) {
            if (const u32 fd = e.response[i + 4]; fd < m_devices.size()) {
                m_devices[fd] = DriverDeviceFromName(path);
            }
            return;
        }
    }
}

void IpcJournal::PruneIfLarge() {
    if (m_entries.size() < m_prune_at) {
        return;
    }
    PruneHistory(m_entries);
    m_prune_at = std::max<size_t>(4096, m_entries.size() * 2);
}

void IpcJournal::ExpectObjects(std::vector<u32> numbers) {
    std::scoped_lock lk{m_mutex};
    m_expected_objects = std::move(numbers);
    m_expected_next = 0;
}

u32 IpcJournal::TakeExpectedObject() {
    std::scoped_lock lk{m_mutex};
    return m_expected_next < m_expected_objects.size() ? m_expected_objects[m_expected_next++] : 0;
}

void IpcJournal::OnSessionDestroyed(Kernel::KServerSession& session) {
    if (!m_enabled) {
        return;
    }
    const u64 origin = ClientOrigin(&session);
    if (origin == 0 || Origin::IsGuest(origin)) {
        return;
    }
    std::scoped_lock lk{m_mutex};
    JournalEntry e;
    e.kind = JournalEntry::Kind::SessionClosed;
    e.seq = m_next_seq++;
    e.target = origin;
    m_entries.push_back(std::move(e));
}

void IpcJournal::OnNamedConnect(const Kernel::KProcess& process, const char* name,
                                Kernel::KClientSession& session) {
    if (!m_enabled) {
        return;
    }
    std::scoped_lock lk{m_mutex};
    if (&process != m_application) {
        return;
    }
    JournalEntry e;
    e.kind = JournalEntry::Kind::NamedConnect;
    e.seq = m_next_seq++;
    e.name = name;
    e.target = Origin::Connect(e.seq);
    session.SetSnapshotOrigin(e.target);
    m_entries.push_back(std::move(e));
}

std::vector<JournalEntry> IpcJournal::Snapshot() {
    std::scoped_lock lk{m_mutex};
    std::erase_if(m_entries, [](const JournalEntry& e) {
        return e.kind == JournalEntry::Kind::Request && e.response.empty() && e.closes_object == 0;
    });
    PruneHistory(m_entries);
    DropTransient(m_entries);
    return m_entries;
}

void IpcJournal::Reset(std::vector<JournalEntry> entries, u64 next_guest_serial) {
    std::scoped_lock lk{m_mutex};
    m_entries = std::move(entries);
    m_incomplete = false;
    ForgetDevices();
    for (const auto& e : m_entries) {
        if (e.name.starts_with("nvdrv") && e.command == 0 && !e.inputs.empty()) {
            NoteDevice(e);
        }
    }
    m_next_seq = m_entries.empty() ? 1 : m_entries.back().seq + 1;
    m_next_guest_serial = next_guest_serial;
    m_bytes = 0;
}

u64 IpcJournal::NextGuestSerial() const {
    std::scoped_lock lk{m_mutex};
    return m_next_guest_serial;
}

u64 IpcJournal::RecordedBytes() const {
    std::scoped_lock lk{m_mutex};
    return m_bytes;
}

void WriteJournal(StateWriter& w, const std::vector<JournalEntry>& entries) {
    w.Put<u64>(entries.size());
    for (const auto& e : entries) {
        w.Put(static_cast<u8>(e.kind));
        w.Put(e.seq);
        w.Put(e.target);
        w.Put(e.client_thread_id);
        w.PutString(e.name);
        w.Put(e.command_type);
        w.Put(e.command);
        w.PutVector(e.message);
        w.Put<u64>(e.inputs.size());
        for (const auto& b : e.inputs) {
            w.Put(b.address);
            w.PutBytes(b.bytes);
        }
        w.PutVector(e.input_objects);
        w.PutVector(e.response);
        w.PutVector(e.outputs);
        w.Put(e.target_object);
        w.Put(e.closes_object);
        w.PutVector(e.output_objects);
    }
}

bool ReadJournal(StateReader& r, std::vector<JournalEntry>& entries, std::string& error) {
    const u64 count = r.Get<u64>();
    if (!r.Ok() || count > MaxEntries) {
        error = "service history is damaged";
        return false;
    }
    entries.clear();
    entries.reserve(count);
    u64 last_seq = 0;
    for (u64 i = 0; i < count; ++i) {
        JournalEntry e;
        const u8 kind = r.Get<u8>();
        if (kind > static_cast<u8>(JournalEntry::Kind::SessionClosed)) {
            r.Fail();
        }
        e.kind = static_cast<JournalEntry::Kind>(kind);
        e.seq = r.Get<u64>();
        e.target = r.Get<u64>();
        e.client_thread_id = r.Get<u64>();
        e.name = r.GetString(256);
        e.command_type = r.Get<u32>();
        e.command = r.Get<u32>();
        e.message = r.GetVector<u32>(MessageWords);
        const u64 inputs = r.Get<u64>();
        if (inputs > 32) {
            r.Fail();
        }
        for (u64 j = 0; r.Ok() && j < inputs; ++j) {
            JournalEntry::Buffer b;
            b.address = r.Get<u64>();
            const auto bytes = r.GetBytes(MaxBufferBytes);
            b.bytes.assign(bytes.begin(), bytes.end());
            e.inputs.push_back(std::move(b));
        }
        e.input_objects = r.GetVector<InputObject>(16);
        e.response = r.GetVector<u32>(MessageWords);
        e.outputs = r.GetVector<u64>(16);
        e.target_object = r.Get<u32>();
        e.closes_object = r.Get<u32>();
        e.output_objects = r.GetVector<u32>(16);
        if (!r.Ok() || e.seq <= last_seq ||
            (e.kind == JournalEntry::Kind::Request && e.message.size() != MessageWords)) {
            error = "service history is damaged";
            return false;
        }
        last_seq = e.seq;
        entries.push_back(std::move(e));
    }
    return true;
}

}
