// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/interface/exclusive_monitor.h"

#include <algorithm>

#include "common/assert.h"

namespace Dynarmic {

ExclusiveMonitor::ExclusiveMonitor(std::size_t processor_count)
        : exclusive_addresses(processor_count, INVALID_EXCLUSIVE_ADDRESS), exclusive_values(processor_count) {}

size_t ExclusiveMonitor::GetProcessorCount() const {
    return exclusive_addresses.size();
}

void ExclusiveMonitor::Lock() {
    lock.Lock();
}

void ExclusiveMonitor::Unlock() {
    lock.Unlock();
}

static size_t StripeOf(VAddr address) {
    return static_cast<size_t>((address >> 3) ^ (address >> 12)) & 15;
}

void ExclusiveMonitor::Lock(VAddr address) {
    static_assert(LOCK_STRIPES == 16);
    stripes[StripeOf(address)].lock.Lock();
}

void ExclusiveMonitor::Unlock(VAddr address) {
    stripes[StripeOf(address)].lock.Unlock();
}

bool ExclusiveMonitor::CheckAndClear(std::size_t processor_id, VAddr address) {
    const VAddr masked_address = address & RESERVATION_GRANULE_MASK;

    Lock(masked_address);
    if (exclusive_addresses[processor_id] != masked_address) {
        Unlock(masked_address);
        return false;
    }

    for (VAddr& other_address : exclusive_addresses) {
        if (other_address == masked_address) {
            other_address = INVALID_EXCLUSIVE_ADDRESS;
        }
    }
    return true;
}

void ExclusiveMonitor::Clear() {
    for (LockStripe& stripe : stripes) {
        stripe.lock.Lock();
    }
    for (VAddr& address : exclusive_addresses) {
        __atomic_store_n(&address, INVALID_EXCLUSIVE_ADDRESS, __ATOMIC_SEQ_CST);
    }
    for (LockStripe& stripe : stripes) {
        stripe.lock.Unlock();
    }
}

void ExclusiveMonitor::ClearProcessor(std::size_t processor_id) {
    __atomic_store_n(&exclusive_addresses[processor_id], INVALID_EXCLUSIVE_ADDRESS, __ATOMIC_SEQ_CST);
}

}  // namespace Dynarmic
