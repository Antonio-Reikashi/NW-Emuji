// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWJITPool.h"
#include "NWJITPoolTable.h"

#include <TargetConditionals.h>
#include <atomic>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>

#if NW_SIDELOAD_JIT
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>
#endif

namespace {

[[maybe_unused]] constexpr size_t kPage = 16 * 1024;

#if NW_SIDELOAD_JIT
std::atomic<int> g_state{NWJITStateWaiting};
#else
[[maybe_unused]] std::atomic<int> g_state{NWJITStateUnavailableBuild};
#endif
std::mutex g_lock;
const char *g_error = "";
uint8_t *g_rx = nullptr;
size_t g_size = 0;
[[maybe_unused]] ptrdiff_t g_rwOffset = 0;
std::map<size_t, size_t> g_free;

#if NW_SIDELOAD_JIT

constexpr uint32_t kTrap = 0xD4200000u;

size_t RoundUp(size_t n) { return (n + kPage - 1) & ~(kPage - 1); }

void Fail(const char *why) {
    g_error = why;
    g_state.store(NWJITStateFailed, std::memory_order_release);
}

extern "C" int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);

#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
volatile sig_atomic_t g_trapMissed = 0;

constexpr uint32_t kDebuggerCall = 0xD4200000u | (0xF00Du << 5);

void TrapStep(int, siginfo_t *, void *context) {
    auto *uc = static_cast<ucontext_t *>(context);
    if (*reinterpret_cast<const uint32_t *>(uc->uc_mcontext->__ss.__pc) != kDebuggerCall) {
        signal(SIGTRAP, SIG_DFL);
        return;
    }
    uc->uc_mcontext->__ss.__pc += 4;
    g_trapMissed = 1;
}

__attribute__((noinline)) void *DebuggerCall(uint64_t command, void *a, size_t b) {
    register uint64_t x0 asm("x0") = reinterpret_cast<uint64_t>(a);
    register uint64_t x1 asm("x1") = b;
    register uint64_t x16 asm("x16") = command;
    asm volatile("brk #0xf00d" : "+r"(x0) : "r"(x1), "r"(x16) : "memory");
    return reinterpret_cast<void *>(x0);
}

bool GuardedDebuggerCall(uint64_t command, void *a, size_t b, void **result) {
    struct sigaction step = {}, previous = {};
    step.sa_sigaction = TrapStep;
    step.sa_flags = SA_SIGINFO;
    sigemptyset(&step.sa_mask);
    g_trapMissed = 0;
    sigaction(SIGTRAP, &step, &previous);
    void *r = DebuggerCall(command, a, b);
    sigaction(SIGTRAP, &previous, nullptr);
    if (result) *result = r;
    return !g_trapMissed;
}
#endif

bool AliasWritable(uint8_t *rx, size_t size) {
    vm_address_t rw = 0;
    vm_prot_t cur = 0, max = 0;
    const kern_return_t kr = vm_remap(mach_task_self(), &rw, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
                                      reinterpret_cast<vm_address_t>(rx), false, &cur, &max, VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) return false;
    if (mprotect(reinterpret_cast<void *>(rw), size, PROT_READ | PROT_WRITE) != 0) {
        vm_deallocate(mach_task_self(), rw, size);
        return false;
    }
    g_rwOffset = reinterpret_cast<uint8_t *>(rw) - rx;
    return true;
}

void FillTraps(uint8_t *rw, size_t size) {
    auto *words = reinterpret_cast<uint32_t *>(rw);
    for (size_t i = 0; i < size / 4; ++i) words[i] = kTrap;
}

bool SelfTest() {
    NWJITLease lease;
    if (!NWJITPoolLease(kPage, &lease)) return false;
    const uint32_t code[] = {0x52800540u, 0xD65F03C0u};
    std::memcpy(lease.rw, code, sizeof(code));
    NWJITFlush(lease.rx, sizeof(code));
    const int value = reinterpret_cast<int (*)()>(lease.rx)();
    NWJITPoolRelease(&lease);
    return value == 42;
}

#endif

}

extern "C" {

NWJITState NWJITCurrentState(void) {
#if NW_SIDELOAD_JIT
    return static_cast<NWJITState>(g_state.load(std::memory_order_acquire));
#else
    return NWJITStateUnavailableBuild;
#endif
}

const char *NWJITLastError(void) { return g_error; }

bool NWJITDebuggerAttached(void) {
#if NW_SIDELOAD_JIT
    kinfo_proc info = {};
    size_t size = sizeof(info);
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    return sysctl(mib, 4, &info, &size, nullptr, 0) == 0 && (info.kp_proc.p_flag & P_TRACED) != 0;
#else
    return false;
#endif
}

bool NWJITProcessDebugged(void) {
#if NW_SIDELOAD_JIT
    uint32_t flags = 0;
    return csops(getpid(), 0, &flags, sizeof(flags)) == 0 && (flags & 0x10000000u) != 0;
#else
    return false;
#endif
}

bool NWJITPoolCreate(size_t bytes, bool detachWhenDone) {
#if NW_SIDELOAD_JIT
    std::unique_lock<std::mutex> guard(g_lock);
    if (g_rx) return g_state.load() == NWJITStateActive;
    g_state.store(NWJITStatePreparing, std::memory_order_release);
    const size_t size = RoundUp(bytes);
    void *rx = mmap(nullptr, size, PROT_READ | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (rx == MAP_FAILED) {
        Fail("mmap");
        return false;
    }
#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
    void *answer = nullptr;
    if (!GuardedDebuggerCall(1, rx, size, &answer)) {
        munmap(rx, size);
        Fail("no-debugger");
        return false;
    }
    if (answer != rx) {
        munmap(rx, size);
        Fail("prepare-refused");
        if (detachWhenDone) GuardedDebuggerCall(0, nullptr, 0, nullptr);
        return false;
    }
#endif
    if (!AliasWritable(static_cast<uint8_t *>(rx), size)) {
        munmap(rx, size);
        Fail("remap");
        return false;
    }
#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
    if (detachWhenDone) GuardedDebuggerCall(0, nullptr, 0, nullptr);
#else
    (void)detachWhenDone;
#endif
    g_rx = static_cast<uint8_t *>(rx);
    g_size = size;
    g_free.clear();
    g_free[0] = size;
    g_state.store(NWJITStateActive, std::memory_order_release);
    guard.unlock();
    const bool ok = SelfTest();
    if (!ok) Fail("self-test");
    return ok;
#else
    (void)bytes;
    (void)detachWhenDone;
    return false;
#endif
}

bool NWJITPoolLease(size_t bytes, NWJITLease *out) {
#if NW_SIDELOAD_JIT
    if (g_state.load(std::memory_order_acquire) != NWJITStateActive || !out) return false;
    const size_t size = RoundUp(bytes);
    std::lock_guard<std::mutex> guard(g_lock);
    for (auto it = g_free.begin(); it != g_free.end(); ++it) {
        if (it->second < size) continue;
        const size_t offset = it->first, rest = it->second - size;
        g_free.erase(it);
        if (rest) g_free[offset + size] = rest;
        out->rx = g_rx + offset;
        out->rw = g_rx + offset + g_rwOffset;
        out->size = size;
        return true;
    }
#else
    (void)bytes;
    (void)out;
#endif
    return false;
}

void NWJITPoolRelease(const NWJITLease *lease) {
#if NW_SIDELOAD_JIT
    if (!lease || !lease->rx || !NWJITPoolContains(lease->rx, lease->size)) return;
    FillTraps(lease->rw, lease->size);
    NWJITFlush(lease->rx, lease->size);
    std::lock_guard<std::mutex> guard(g_lock);
    size_t offset = lease->rx - g_rx, size = lease->size;
    auto next = g_free.lower_bound(offset);
    if (next != g_free.end() && next->first == offset + size) {
        size += next->second;
        next = g_free.erase(next);
    }
    if (next != g_free.begin()) {
        auto prev = std::prev(next);
        if (prev->first + prev->second == offset) {
            prev->second += size;
            return;
        }
    }
    g_free[offset] = size;
#else
    (void)lease;
#endif
}

size_t NWJITPoolFreeBytes(void) {
    std::lock_guard<std::mutex> guard(g_lock);
    size_t total = 0;
    for (const auto &range : g_free) total += range.second;
    return total;
}

bool NWJITPoolContains(const void *rx, size_t bytes) {
    const auto *p = static_cast<const uint8_t *>(rx);
    return g_rx && p >= g_rx && bytes <= g_size && p <= g_rx + (g_size - bytes);
}

void NWJITFlush(const void *rx, size_t bytes) {
#if NW_SIDELOAD_JIT
    sys_icache_invalidate(const_cast<void *>(rx), bytes);
#else
    (void)rx;
    (void)bytes;
#endif
}

const NWJITPoolTable *NWJITPoolTableForEngines(void) {
    static const NWJITPoolTable table = {sizeof(NWJITPoolTable), NWJITCurrentState, NWJITPoolLease,
                                         NWJITPoolRelease,       NWJITPoolFreeBytes, NWJITFlush};
    return &table;
}

}
