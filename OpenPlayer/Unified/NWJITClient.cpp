// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWJITPoolTable.h"

#include <atomic>
#include <libkern/OSCacheControl.h>

namespace {
std::atomic<const NWJITPoolTable *> g_table{nullptr};
std::atomic<int> g_leases{0};
constexpr size_t kEngineBytes = (24u << 20) + (256u << 10);
}

extern "C" __attribute__((visibility("default"))) void NWPSPInstallJITPool(const NWJITPoolTable *table) {
    if (table && table->size >= sizeof(NWJITPoolTable)) g_table.store(table, std::memory_order_release);
}

extern "C" {

NWJITState NWJITCurrentState(void) {
    const NWJITPoolTable *t = g_table.load(std::memory_order_acquire);
    return t ? t->state() : NWJITStateUnavailableBuild;
}

bool NWJITPoolLease(size_t bytes, NWJITLease *out) {
    const NWJITPoolTable *t = g_table.load(std::memory_order_acquire);
    const bool ok = t && t->lease(bytes, out);
    if (ok) g_leases.fetch_add(1);
    return ok;
}

void NWJITPoolRelease(const NWJITLease *lease) {
    const NWJITPoolTable *t = g_table.load(std::memory_order_acquire);
    if (t && lease && lease->rx) {
        t->release(lease);
        g_leases.fetch_sub(1);
    }
}

bool NWPSPJITUsable(void) {
    const NWJITPoolTable *t = g_table.load(std::memory_order_acquire);
    return t && t->state() == NWJITStateActive && (g_leases.load() > 0 || t->freeBytes() >= kEngineBytes);
}

size_t NWJITPoolFreeBytes(void) {
    const NWJITPoolTable *t = g_table.load(std::memory_order_acquire);
    return t ? t->freeBytes() : 0;
}

void NWJITFlush(const void *rx, size_t bytes) {
    sys_icache_invalidate(const_cast<void *>(rx), bytes);
}

}
