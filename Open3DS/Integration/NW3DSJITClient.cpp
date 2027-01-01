// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWJITPoolTable.h"

#include <atomic>
#include <libkern/OSCacheControl.h>

namespace {
std::atomic<const NWJITPoolTable *> g_table{nullptr};
constexpr size_t kEngineBytes = 160u << 20;
const NWJITPoolTable *table() { return g_table.load(std::memory_order_acquire); }
}

extern "C" {

__attribute__((visibility("default"))) void NW3DSInstallJITPool(const NWJITPoolTable *t) {
    if (t && t->size >= sizeof(NWJITPoolTable)) g_table.store(t, std::memory_order_release);
}

NWJITState NWJITCurrentState(void) { return table() ? table()->state() : NWJITStateUnavailableBuild; }
bool NWJITPoolLease(size_t bytes, NWJITLease *out) { return table() && table()->lease(bytes, out); }
void NWJITPoolRelease(const NWJITLease *lease) { if (table() && lease && lease->rx) table()->release(lease); }
size_t NWJITPoolFreeBytes(void) { return table() ? table()->freeBytes() : 0; }
void NWJITFlush(const void *rx, size_t bytes) { sys_icache_invalidate(const_cast<void *>(rx), bytes); }
bool NW3DSJITUsable(void) { return NWJITCurrentState() == NWJITStateActive && NWJITPoolFreeBytes() >= kEngineBytes; }

}
