// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/hle/kernel/k_handle_table.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/kernel.h"

namespace Kernel {

void KHandleTable::Finalize(KernelCore& kernel) {
    // Get the table and clear our record of it.
    u16 saved_table_size = 0;
    {
        KScopedDisableDispatch dd{kernel};
        KScopedSpinLock lk(m_lock);

        std::swap(m_table_size, saved_table_size);
    }

    // Close and free all entries.
    for (size_t i = 0; i < saved_table_size; i++)
        if (KAutoObject* obj = m_objects[i]; obj != nullptr)
            obj->Close(kernel);
}

void KHandleTable::Clear(KernelCore& kernel) {
    std::array<KAutoObject*, MaxTableSize> closing{};
    size_t count = 0;
    {
        KScopedDisableDispatch dd{kernel};
        KScopedSpinLock lk(m_lock);
        for (s32 i = 0; i < static_cast<s32>(m_table_size); ++i) {
            if (m_objects[i] != nullptr) {
                closing[count++] = m_objects[i];
            }
            m_objects[i] = nullptr;
        }
        m_count = 0;
        m_free_head_index = -1;
        for (s32 i = 0; i < static_cast<s32>(m_table_size); ++i) {
            m_entry_infos[i].next_free_index = static_cast<s16>(m_free_head_index);
            m_free_head_index = i;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        closing[i]->Close(kernel);
    }
}

Result KHandleTable::RestoreEntries(KernelCore& kernel,
                                    std::span<const std::pair<Handle, KAutoObject*>> entries,
                                    const AllocationState& state) {
    std::array<bool, MaxTableSize> used{};
    for (const auto& [handle, obj] : entries) {
        const auto pack = HandlePack(handle);
        R_UNLESS(obj != nullptr && pack.reserved == 0 && pack.linear_id != 0 &&
                     pack.index < m_table_size && !used[pack.index],
                 ResultInvalidHandle);
        used[pack.index] = true;
    }
    std::array<bool, MaxTableSize> listed{};
    for (const s16 index : state.free_order) {
        R_UNLESS(index >= 0 && index < static_cast<s16>(m_table_size) && !used[index] &&
                     !listed[index],
                 ResultInvalidHandle);
        listed[index] = true;
    }
    R_UNLESS(state.next_linear_id >= MinLinearId && state.next_linear_id <= MaxLinearId,
             ResultInvalidHandle);

    this->Clear(kernel);

    KScopedDisableDispatch dd{kernel};
    KScopedSpinLock lk(m_lock);
    for (const auto& [handle, obj] : entries) {
        const auto pack = HandlePack(handle);
        m_entry_infos[pack.index].linear_id = static_cast<u16>(pack.linear_id);
        m_objects[pack.index] = obj;
        obj->Open(kernel);
    }
    m_count = static_cast<u16>(entries.size());

    std::vector<s16> order(state.free_order.begin(), state.free_order.end());
    for (s32 i = 0; i < static_cast<s32>(m_table_size); ++i) {
        if (!used[i] && !listed[i]) {
            order.push_back(static_cast<s16>(i));
        }
    }
    m_free_head_index = -1;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        m_entry_infos[*it].next_free_index = static_cast<s16>(m_free_head_index);
        m_free_head_index = *it;
    }
    m_next_linear_id = state.next_linear_id;
    m_max_count = (std::max)(state.max_count, m_count);
    R_SUCCEED();
}

bool KHandleTable::Remove(KernelCore& kernel, Handle handle) {
    // Don't allow removal of a pseudo-handle.
    if (Svc::IsPseudoHandle(handle)) [[unlikely]] {
        return false;
    }

    // Handles must not have reserved bits set.
    const auto handle_pack = HandlePack(handle);
    if (handle_pack.reserved != 0) [[unlikely]] {
        return false;
    }

    // Find the object and free the entry.
    KAutoObject* obj = nullptr;
    {
        KScopedDisableDispatch dd{kernel};
        KScopedSpinLock lk(m_lock);

        if (this->IsValidHandle(handle)) [[likely]] {
            const auto index = handle_pack.index;

            obj = m_objects[index];
            this->FreeEntry(index);
        } else {
            return false;
        }
    }

    // Close the object.
    kernel.UnregisterInUseObject(obj);
    obj->Close(kernel);
    return true;
}

Result KHandleTable::Add(KernelCore& kernel, Handle* out_handle, KAutoObject* obj) {
    KScopedDisableDispatch dd{kernel};
    KScopedSpinLock lk(m_lock);

    // Never exceed our capacity.
    R_UNLESS(m_count < m_table_size, ResultOutOfHandles);

    // Allocate entry, set output handle.
    {
        const auto linear_id = this->AllocateLinearId();
        const auto index = this->AllocateEntry();

        m_entry_infos[index].linear_id = linear_id;
        m_objects[index] = obj;

        obj->Open(kernel);

        *out_handle = EncodeHandle(static_cast<u16>(index), linear_id);
    }

    R_SUCCEED();
}

KScopedAutoObject<KAutoObject> KHandleTable::GetObjectForIpc(KernelCore& kernel, Handle handle, KThread* cur_thread) const {
    // Handle pseudo-handles.
    ASSERT(cur_thread != nullptr);
    if (handle == Svc::PseudoHandle::CurrentProcess) {
        auto* const cur_process = cur_thread->GetOwnerProcess();
        ASSERT(cur_process != nullptr);
        return {kernel, cur_process};
    }
    if (handle == Svc::PseudoHandle::CurrentThread) {
        return {kernel, cur_thread};
    }
    return GetObjectForIpcWithoutPseudoHandle(kernel, handle);
}

Result KHandleTable::Reserve(KernelCore& kernel, Handle* out_handle) {
    KScopedDisableDispatch dd{kernel};
    KScopedSpinLock lk(m_lock);

    // Never exceed our capacity.
    R_UNLESS(m_count < m_table_size, ResultOutOfHandles);

    *out_handle = EncodeHandle(static_cast<u16>(this->AllocateEntry()), this->AllocateLinearId());
    R_SUCCEED();
}

void KHandleTable::Unreserve(KernelCore& kernel, Handle handle) {
    KScopedDisableDispatch dd{kernel};
    KScopedSpinLock lk(m_lock);

    // Unpack the handle.
    const auto handle_pack = HandlePack(handle);
    const auto index = handle_pack.index;
    const auto linear_id = handle_pack.linear_id;
    const auto reserved = handle_pack.reserved;
    ASSERT(reserved == 0);
    ASSERT(linear_id != 0);

    if (index < m_table_size) [[likely]] {
        // NOTE: This code does not check the linear id.
        ASSERT(m_objects[index] == nullptr);
        this->FreeEntry(index);
    }
}

void KHandleTable::Register(KernelCore& kernel, Handle handle, KAutoObject* obj) {
    KScopedDisableDispatch dd{kernel};
    KScopedSpinLock lk(m_lock);

    // Unpack the handle.
    const auto handle_pack = HandlePack(handle);
    const auto index = handle_pack.index;
    const auto linear_id = handle_pack.linear_id;
    const auto reserved = handle_pack.reserved;
    ASSERT(reserved == 0);
    ASSERT(linear_id != 0);

    if (index < m_table_size) [[likely]] {
        // Set the entry.
        ASSERT(m_objects[index] == nullptr);

        m_entry_infos[index].linear_id = static_cast<u16>(linear_id);
        m_objects[index] = obj;

        obj->Open(kernel);
    }
}

} // namespace Kernel
