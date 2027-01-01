// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWJITPoolTable.h"

#include <cpu/impl/dynarmic_cpu.h>
#include <cpu/disasm/functions.h>

#include <atomic>
#include <libkern/OSCacheControl.h>
#include <new>

namespace {
std::atomic<const NWJITPoolTable*> g_table{nullptr};
std::atomic<bool> g_used{false};
constexpr size_t kReserveBytes = 32u << 20;
const NWJITPoolTable* table() { return g_table.load(std::memory_order_acquire); }
}

bool nw_recompiler_drop_oldest();

extern "C" {

__attribute__((visibility("default"))) void NWVitaInstallJITPool(const NWJITPoolTable* t) {
    if (t && t->size >= sizeof(NWJITPoolTable)) g_table.store(t, std::memory_order_release);
}
__attribute__((visibility("default"))) bool NWVitaUsesJIT(void) { return g_used.load(std::memory_order_relaxed); }

NWJITState NWJITCurrentState(void) { return table() ? table()->state() : NWJITStateUnavailableBuild; }
bool NWJITPoolLease(size_t bytes, NWJITLease* out) {
    if (!table()) return false;
    while (!table()->lease(bytes, out)) {
        if (!nw_recompiler_drop_oldest()) return false;
    }
    return true;
}
void NWJITPoolRelease(const NWJITLease* lease) { if (table() && lease && lease->rx) table()->release(lease); }
size_t NWJITPoolFreeBytes(void) { return table() ? table()->freeBytes() : 0; }
void NWJITFlush(const void* rx, size_t bytes) { sys_icache_invalidate(const_cast<void*>(rx), bytes); }

}

CPUStatePtr nw_recompiler_cpu(MemState& mem, SceUID thread_id, std::size_t processor_id, bool optimize) {
    if (NWJITCurrentState() != NWJITStateActive) return nullptr;
    while (NWJITPoolFreeBytes() < kReserveBytes) {
        if (!nw_recompiler_drop_oldest()) return nullptr;
    }
    try {
        CPUStatePtr cpu = std::make_unique<DynarmicCPU>(mem, thread_id, processor_id, optimize);
        if (!init(cpu->disasm)) return nullptr;
        g_used.store(true, std::memory_order_relaxed);
        return cpu;
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
