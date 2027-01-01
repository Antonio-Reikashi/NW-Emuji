// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWDiagnostics.h"
#include "NWStopRecord.h"

#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#if NW_DIAG_CORE_TYPES
extern "C" int proc_pidinfo(int pid, int flavor, uint64_t arg, void *buffer, int buffersize);
#endif

namespace {

std::atomic<int64_t> g_counters[NWDiagCounterCount];
int64_t g_counterBase[NWDiagCounterCount];

constexpr uint32_t kFrameSlots = 1024;
float g_frameMs[kFrameSlots];
std::atomic<uint64_t> g_frameWritten{0};
std::atomic<uint64_t> g_lastFrameTicks{0};
uint64_t g_frameRead = 0;
std::atomic<uint64_t> g_frameTotal{0};

struct Named {
    char kind[48];
    char name[64];
    uint32_t count;
};
std::mutex g_namesLock;
std::vector<Named> g_names;
constexpr size_t kMaxNames = 128;

double TicksToMs() {
    static const double scale = [] {
        mach_timebase_info_data_t base{};
        mach_timebase_info(&base);
        return double(base.numer) / double(base.denom) / 1e6;
    }();
    return scale;
}

void CopyCut(char *to, size_t capacity, const char *from) {
    size_t n = 0;
    if (from)
        while (from[n] && n + 1 < capacity)
            n++;
    if (n)
        memcpy(to, from, n);
    to[n] = 0;
}

struct ThreadBase {
    double cpuMs = 0, performanceMs = 0;
    uint64_t performanceCycles = 0;
};
std::unordered_map<uint64_t, ThreadBase> g_threadBase;
double g_performanceGHz = -1;
uint64_t g_threadsReadTicks = 0;
mach_port_t g_mainThread = MACH_PORT_NULL;
__attribute__((constructor)) void RememberMainThread() { g_mainThread = mach_thread_self(); }

bool ReadMemory(uintptr_t address, void *to, size_t length) {
    vm_size_t got = 0;
    return address && vm_read_overwrite(mach_task_self(), vm_address_t(address), vm_size_t(length), vm_address_t(to), &got) == KERN_SUCCESS &&
           got == length;
}

ptrdiff_t QueueLabelOffset() {
    static const ptrdiff_t offset = [] {
        static const char probe[] = "nw.diagnostics.probe";
        dispatch_queue_t queue = dispatch_queue_create(probe, DISPATCH_QUEUE_SERIAL);
        const uintptr_t label = uintptr_t(dispatch_queue_get_label(queue));
        const uintptr_t *words = static_cast<const uintptr_t *>((__bridge const void *)queue);
        ptrdiff_t found = -1;
        for (int i = 1; i < 24 && found < 0; i++)
            if (words[i] == label)
                found = ptrdiff_t(i * sizeof(uintptr_t));
        (void)queue;
        return found;
    }();
    return offset;
}

bool QueueLabel(uint64_t queueSlot, char *to, size_t capacity) {
    const ptrdiff_t offset = QueueLabelOffset();
    uintptr_t queue = 0, label = 0;
    if (offset < 0 || !ReadMemory(uintptr_t(queueSlot), &queue, sizeof(queue)) || !queue ||
        !ReadMemory(queue + uintptr_t(offset), &label, sizeof(label)) || !label)
        return false;
    char text[48] = {};
    const size_t page = size_t(vm_page_size);
    const size_t length = std::min(sizeof(text) - 1, page - (label % page));
    if (!ReadMemory(label, text, length))
        return false;
    text[sizeof(text) - 1] = 0;
    const char *shown = strncmp(text, "com.apple.root.", 15) ? text : text + 10;
    size_t n = 0;
    while (shown[n] && n + 1 < capacity) {
        const char c = shown[n];
        if (c < 0x21 || c > 0x7e)
            return n > 0 ? (to[n] = 0, true) : false;
        to[n] = c;
        n++;
    }
    to[n] = 0;
    return n > 0;
}

const char *SchedulingClass(int32_t policy, int32_t priority) {
    if (policy != POLICY_TIMESHARE)
        return "rt";
    return priority >= 47 ? "ui" : priority >= 37 ? "in" : priority >= 31 ? "df" : priority >= 20 ? "ut" : "bg";
}

#if NW_DIAG_CORE_TYPES
double PerformanceCoreMs(uint64_t threadID, uint64_t *cycles) {
    struct Header { uint16_t len, reserved0; uint32_t reserved1; };
    struct Record { uint64_t instructions, cycles, userTime, systemTime, energy; };
    alignas(8) unsigned char buffer[sizeof(Header) + 4 * sizeof(Record)] = {};
    const int bytes = proc_pidinfo(getpid(), 34, threadID, buffer, sizeof(buffer));
    if (bytes < int(sizeof(Header) + sizeof(Record)))
        return -1;
    Record r;
    memcpy(&r, buffer + sizeof(Header), sizeof(r));
    *cycles = r.cycles;
    return double(r.userTime + r.systemTime) * TicksToMs();
}
#endif

}

extern "C" void NWDiagCount(NWDiagCounter counter, int64_t delta) {
    if (unsigned(counter) < unsigned(NWDiagCounterCount))
        g_counters[counter].fetch_add(delta, std::memory_order_relaxed);
}

extern "C" void NWDiagName(const char *kind, const char *name) {
    if (!kind || !name || !*name)
        return;
    std::lock_guard<std::mutex> lock(g_namesLock);
    for (Named &n : g_names) {
        if (!strncmp(n.kind, kind, sizeof(n.kind) - 1) && !strncmp(n.name, name, sizeof(n.name) - 1)) {
            n.count++;
            return;
        }
    }
    if (g_names.size() >= kMaxNames)
        return;
    Named n{};
    CopyCut(n.kind, sizeof(n.kind), kind);
    CopyCut(n.name, sizeof(n.name), name);
    n.count = 1;
    g_names.push_back(n);
}

extern "C" void NWDiagFrame(void) {
    const uint64_t now = mach_absolute_time();
    g_frameTotal.fetch_add(1, std::memory_order_relaxed);
    const uint64_t previous = g_lastFrameTicks.exchange(now, std::memory_order_relaxed);
    if (!previous || now <= previous)
        return;
    const float ms = float(double(now - previous) * TicksToMs());
    if (ms > 2000.0f)
        return;
    const uint64_t slot = g_frameWritten.load(std::memory_order_relaxed);
    g_frameMs[slot % kFrameSlots] = ms;
    g_frameWritten.store(slot + 1, std::memory_order_release);
}

extern "C" int NWDiagPercentiles(const float *values, int count, float *p50, float *p95, float *maxMs) {
    if (!values || count <= 0)
        return 0;
    std::vector<float> sorted(values, values + count);
    std::sort(sorted.begin(), sorted.end());
    auto at = [&](double q) { return sorted[size_t(std::clamp(int(std::ceil(q * count)) - 1, 0, count - 1))]; };
    if (p50) *p50 = at(0.5);
    if (p95) *p95 = at(0.95);
    if (maxMs) *maxMs = sorted.back();
    return count;
}

extern "C" int NWDiagReadFrameTimes(float *p50, float *p95, float *maxMs) {
    const uint64_t written = g_frameWritten.load(std::memory_order_acquire);
    if (written <= g_frameRead)
        return 0;
    uint64_t from = std::max(g_frameRead, written > kFrameSlots ? written - kFrameSlots : 0);
    std::vector<float> window;
    window.reserve(size_t(written - from));
    for (uint64_t i = from; i < written; i++)
        window.push_back(g_frameMs[i % kFrameSlots]);
    g_frameRead = written;
    return NWDiagPercentiles(window.data(), int(window.size()), p50, p95, maxMs);
}

extern "C" uint64_t NWDiagFrameCount(void) { return g_frameTotal.load(std::memory_order_relaxed); }

extern "C" void NWDiagReadCounters(int64_t *values, int count) {
    for (int i = 0; i < count && i < NWDiagCounterCount; i++)
        values[i] = g_counters[i].load(std::memory_order_relaxed) - g_counterBase[i];
}

extern "C" int NWDiagCopyNames(char *buffer, int capacity) {
    if (!buffer || capacity <= 0)
        return 0;
    std::lock_guard<std::mutex> lock(g_namesLock);
    int used = 0;
    buffer[0] = 0;
    for (const Named &n : g_names) {
        const int wrote = snprintf(buffer + used, size_t(capacity - used), "%s\t%s\t%u\n", n.kind, n.name, n.count);
        if (wrote < 0 || wrote >= capacity - used)
            break;
        used += wrote;
    }
    return used;
}

extern "C" void NWDiagBeginSession(void) {
    for (int i = 0; i < NWDiagCounterCount; i++)
        g_counterBase[i] = g_counters[i].load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_namesLock);
        g_names.clear();
    }
    g_lastFrameTicks.store(0, std::memory_order_relaxed);
    g_frameRead = g_frameWritten.load(std::memory_order_acquire);
}

extern "C" int NWDiagReadThreads(NWDiagThreadTime *rows, int capacity, double *totalMs) {
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (totalMs)
        *totalMs = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS)
        return 0;
    const uint64_t nowTicks = mach_absolute_time();
    const double elapsedMs = g_threadsReadTicks && nowTicks > g_threadsReadTicks ? double(nowTicks - g_threadsReadTicks) * TicksToMs() : 0;
    const double perSecond = elapsedMs > 0 ? 1000.0 / elapsedMs : 0;
    std::unordered_map<uint64_t, ThreadBase> now;
    now.reserve(count);
    std::vector<NWDiagThreadTime> grouped;
    double clockMs = 0, clockCycles = 0;
    for (mach_msg_type_number_t i = 0; i < count; i++) {
        thread_identifier_info_data_t ident{};
        mach_msg_type_number_t identCount = THREAD_IDENTIFIER_INFO_COUNT;
        thread_extended_info_data_t extended{};
        mach_msg_type_number_t extendedCount = THREAD_EXTENDED_INFO_COUNT;
        if (thread_info(threads[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&ident, &identCount) == KERN_SUCCESS &&
            thread_info(threads[i], THREAD_EXTENDED_INFO, (thread_info_t)&extended, &extendedCount) == KERN_SUCCESS) {
            ThreadBase t;
            t.cpuMs = double(extended.pth_user_time + extended.pth_system_time) / 1e6;
#if NW_DIAG_CORE_TYPES
            t.performanceMs = PerformanceCoreMs(ident.thread_id, &t.performanceCycles);
#else
            t.performanceMs = -1;
#endif
            now[ident.thread_id] = t;
            const auto old = g_threadBase.find(ident.thread_id);
            const bool fresh = old == g_threadBase.end();
            const double delta = fresh ? std::min(t.cpuMs, elapsedMs) : std::max(0.0, t.cpuMs - old->second.cpuMs);
            const double deltaP = t.performanceMs < 0 ? -1
                                  : fresh ? std::min(t.performanceMs, delta)
                                          : std::max(0.0, t.performanceMs - old->second.performanceMs);
            if (!fresh && deltaP > 0 && t.performanceCycles > old->second.performanceCycles) {
                clockMs += deltaP;
                clockCycles += double(t.performanceCycles - old->second.performanceCycles);
            }
            const double rate = delta * perSecond;
            if (rate > 0.05) {
                char name[32] = "";
                if (threads[i] == g_mainThread)
                    strcpy(name, "main");
                else if (extended.pth_name[0])
                    CopyCut(name, sizeof(name), extended.pth_name);
                else {
                    char label[28];
                    if (QueueLabel(ident.dispatch_qaddr, label, sizeof(label)))
                        snprintf(name, sizeof(name), "gcd:%s", label);
                    else
                        snprintf(name, sizeof(name), "unnamed:%s", SchedulingClass(extended.pth_policy, extended.pth_priority));
                }
                auto same = std::find_if(grouped.begin(), grouped.end(), [&](const NWDiagThreadTime &r) { return !strcmp(r.name, name); });
                if (same == grouped.end()) {
                    NWDiagThreadTime row{};
                    CopyCut(row.name, sizeof(row.name), name);
                    row.cpuMs = rate;
                    row.performanceMs = deltaP < 0 ? -1 : deltaP * perSecond;
                    grouped.push_back(row);
                } else {
                    same->cpuMs += rate;
                    if (same->performanceMs >= 0 && deltaP >= 0)
                        same->performanceMs += deltaP * perSecond;
                }
                if (totalMs)
                    *totalMs += rate;
            }
        }
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)threads, count * sizeof(thread_act_t));
    g_performanceGHz = clockMs > 1 ? clockCycles / clockMs / 1e6 : -1;
    g_threadBase.swap(now);
    g_threadsReadTicks = nowTicks;
    std::sort(grouped.begin(), grouped.end(), [](const NWDiagThreadTime &a, const NWDiagThreadTime &b) { return a.cpuMs > b.cpuMs; });
    const int n = std::min(capacity, int(grouped.size()));
    for (int i = 0; i < n; i++)
        rows[i] = grouped[size_t(i)];
    return n;
}

extern "C" double NWDiagPerformanceGHz(void) { return g_performanceGHz; }

extern "C" uint64_t NWDiagThreadCPUMicros(void) {
    thread_basic_info_data_t basic{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(pthread_mach_thread_np(pthread_self()), THREAD_BASIC_INFO, (thread_info_t)&basic, &count) != KERN_SUCCESS)
        return 0;
    return uint64_t(basic.user_time.seconds + basic.system_time.seconds) * 1000000u +
           uint64_t(basic.user_time.microseconds + basic.system_time.microseconds);
}

extern "C" double NWDiagFootprintMB(void) {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) != KERN_SUCCESS)
        return -1;
    return double(info.phys_footprint) / 1048576.0;
}

@implementation NWDiagnosticsSink
+ (void)count:(uint32_t)counter delta:(int64_t)delta { NWDiagCount(NWDiagCounter(counter), delta); }
+ (void)name:(const char *)name kind:(const char *)kind { NWDiagName(kind, name); }
+ (void)frame { NWDiagFrame(); }
@end

namespace {

struct Crumb {
    uint32_t session, console, phase, lastEvent, samples, flags, entries;
    int32_t signal;
    uint64_t frames, start, unixSeconds;
};
Crumb g_crumb;
uint8_t g_pad[NWDiagCrumbBytes];
volatile int g_crumbFd = -1;
volatile int g_chunkFd = -1;
uint8_t *g_marker = nullptr;
size_t g_markerLength = 0, g_markerCapacity = 0;
double g_msPerTick = 0;
volatile sig_atomic_t g_recorded = 0;
pthread_key_t g_nested;
std::atomic<bool> g_nestedReady{false};
constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGABRT};
struct sigaction g_previous[NSIG];
NSUncaughtExceptionHandler *g_previousException = nullptr;
bool g_exceptionInstalled = false;

enum : uint32_t { FlagHandler = 1, FlagException = 2, FlagChained = 4 };

void Put32(uint8_t *at, uint32_t v) { for (int i = 0; i < 4; i++) at[i] = uint8_t(v >> (8 * i)); }
void Put64(uint8_t *at, uint64_t v) { for (int i = 0; i < 8; i++) at[i] = uint8_t(v >> (8 * i)); }

void WriteCrumb() {
    const int fd = g_crumbFd;
    if (fd < 0)
        return;
    uint8_t out[NWDiagCrumbBytes] = {'N', 'W', 'B', 'C', NWDiagCrumbVersion, 0};
    out[6] = uint8_t(g_crumb.console);
    out[7] = uint8_t(g_crumb.phase);
    Put32(out + 8, g_crumb.lastEvent);
    Put32(out + 12, uint32_t(g_crumb.signal));
    Put64(out + 16, g_crumb.frames);
    Put64(out + 24, g_crumb.start ? uint64_t(double(mach_absolute_time() - g_crumb.start) * g_msPerTick) : 0);
    Put64(out + 32, g_crumb.unixSeconds);
    Put32(out + 40, g_crumb.session);
    Put32(out + 44, g_crumb.samples);
    Put32(out + 48, g_crumb.flags);
    Put32(out + 52, g_crumb.entries);
    for (int i = 0; i < NWDiagCrumbBytes; i++)
        out[i] ^= g_pad[i];
    (void)!pwrite(fd, out, sizeof(out), 0);
}

void Record(int signal, uint32_t flags) {
    g_crumb.signal = signal;
    g_crumb.flags |= flags;
    g_crumb.entries++;
    g_crumb.unixSeconds = uint64_t(time(nullptr));
    if (!g_recorded) {
        g_recorded = 1;
        const int fd = g_chunkFd;
        if (fd >= 0 && g_marker && g_markerLength)
            (void)!write(fd, g_marker, g_markerLength);
    }
    WriteCrumb();
}

void Handler(int signal, siginfo_t *info, void *context);

bool IsOurs(const struct sigaction &action) {
    return (action.sa_flags & SA_SIGINFO) && action.sa_sigaction == Handler;
}

void UseDefault(int signal) {
    struct sigaction fallback {};
    fallback.sa_handler = SIG_DFL;
    sigemptyset(&fallback.sa_mask);
    sigaction(signal, &fallback, nullptr);
}

uintptr_t TrapAddress(int signal, const siginfo_t *info, const void *context) {
#if defined(__arm64__)
    if ((signal != SIGTRAP && signal != SIGILL) || !info || info->si_pid != 0 || !context)
        return 0;
    const auto *machine = static_cast<const ucontext_t *>(context)->uc_mcontext;
    if (!machine)
        return 0;
    constexpr uint32_t kUnknownInstruction = 0x00, kBreakpointInstruction = 0x3C;
    if ((machine->__es.__esr >> 26) != (signal == SIGTRAP ? kBreakpointInstruction : kUnknownInstruction))
        return 0;
    return uintptr_t(__darwin_arm_thread_state64_get_pc(machine->__ss));
#else
    return 0;
#endif
}

uint32_t InstructionAt(uintptr_t address) { return address ? *reinterpret_cast<const volatile uint32_t *>(address) : 0; }

bool Nested() { return g_nestedReady.load(std::memory_order_acquire) && pthread_getspecific(g_nested); }

void SetNested(bool nested) {
    if (g_nestedReady.load(std::memory_order_acquire))
        pthread_setspecific(g_nested, nested ? &g_nested : nullptr);
}

void Handler(int signal, siginfo_t *info, void *context) {
    const int savedError = errno;
    const uintptr_t trap = TrapAddress(signal, info, context);
    const struct sigaction previous = g_previous[signal];
    const bool function = (previous.sa_flags & SA_SIGINFO) ? previous.sa_sigaction != nullptr
                          : (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN);
    if (function && !Nested()) {
        const uint32_t instruction = InstructionAt(trap);
        SetNested(true);
        if (previous.sa_flags & SA_SIGINFO)
            previous.sa_sigaction(signal, info, context);
        else
            previous.sa_handler(signal);
        SetNested(false);
        struct sigaction now;
        if (sigaction(signal, nullptr, &now) == 0 && IsOurs(now)) {
            if (!trap || TrapAddress(signal, info, context) != trap || InstructionAt(trap) != instruction) {
                errno = savedError;
                return;
            }
            UseDefault(signal);
        }
        NWStopNoteSignal(signal, context);
        Record(signal, FlagHandler | FlagChained);
        return;
    }
    NWStopNoteSignal(signal, context);
    Record(signal, FlagHandler);
    UseDefault(signal);
    if (signal == SIGABRT || (signal == SIGTRAP && !trap))
        raise(signal);
}

void Exception(NSException *exception) {
    uintptr_t addresses[NWStopFrames];
    int count = 0;
    for (NSNumber *address in exception.callStackReturnAddresses) {
        if (count == NWStopFrames)
            break;
        addresses[count++] = address.unsignedLongValue;
    }
    NWStopNoteException(exception.name.UTF8String, addresses, count);
    Record(-1, FlagException);
    if (g_previousException)
        g_previousException(exception);
}

}

extern "C" void NWDiagCrumbBegin(uint32_t session, uint32_t console, const char *path, uint8_t *pad) {
    mach_timebase_info_data_t base{};
    mach_timebase_info(&base);
    g_msPerTick = double(base.numer) / double(base.denom) / 1e6;
    NWDiagCrumbEnd();
    arc4random_buf(g_pad, sizeof(g_pad));
    if (pad)
        memcpy(pad, g_pad, sizeof(g_pad));
    g_crumb = Crumb{};
    g_crumb.session = session;
    g_crumb.console = console;
    g_crumb.phase = NWDiagPhaseBooting;
    g_crumb.start = mach_absolute_time();
    g_crumb.unixSeconds = uint64_t(time(nullptr));
    g_recorded = 0;
    g_crumbFd = path ? open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    WriteCrumb();
}

extern "C" void NWDiagCrumbSetPhase(NWDiagPhase phase) { g_crumb.phase = uint32_t(phase); }
extern "C" void NWDiagCrumbSetEvent(uint32_t code) { g_crumb.lastEvent = code; }
extern "C" void NWDiagCrumbSetFrames(uint64_t frames) { g_crumb.frames = frames; }

extern "C" void NWDiagCrumbTick(uint32_t samples) {
    g_crumb.samples = samples;
    g_crumb.unixSeconds = uint64_t(time(nullptr));
    WriteCrumb();
}

extern "C" void NWDiagCrumbEnd(void) {
    const int fd = g_crumbFd;
    g_crumbFd = -1;
    g_chunkFd = -1;
    if (fd >= 0) {
        char path[PATH_MAX] = "";
        if (fcntl(fd, F_GETPATH, path) == 0 && path[0])
            unlink(path);
        close(fd);
    }
}

extern "C" void NWDiagCrashTarget(int fd, const void *marker, size_t length) {
    if (marker && length) {
        if (length > g_markerCapacity) {
            uint8_t *bigger = static_cast<uint8_t *>(malloc(length));
            if (!bigger)
                return;
            g_markerCapacity = length;
            memcpy(bigger, marker, length);
            g_marker = bigger;
        } else {
            memcpy(g_marker, marker, length);
        }
        g_markerLength = length;
    }
    g_chunkFd = fd;
}

extern "C" void NWDiagInstallCrashHandlers(void) {
    static const bool keyed = pthread_key_create(&g_nested, nullptr) == 0;
    g_nestedReady.store(keyed, std::memory_order_release);
    for (int signal : kSignals) {
        struct sigaction current;
        if (sigaction(signal, nullptr, &current) != 0 || IsOurs(current))
            continue;
        g_previous[signal] = current;
        struct sigaction mine {};
        mine.sa_sigaction = Handler;
        mine.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&mine.sa_mask);
        sigaction(signal, &mine, nullptr);
    }
    if (!g_exceptionInstalled || NSGetUncaughtExceptionHandler() != Exception) {
        NSUncaughtExceptionHandler *current = NSGetUncaughtExceptionHandler();
        if (current != Exception)
            g_previousException = current;
        NSSetUncaughtExceptionHandler(Exception);
        g_exceptionInstalled = true;
    }
}

extern "C" int NWDiagReadCrumbFile(const char *path, uint8_t *out) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    const ssize_t got = read(fd, out, NWDiagCrumbBytes);
    close(fd);
    return got == NWDiagCrumbBytes ? 1 : 0;
}

extern "C" void NWDiagDevCrash(int kind) {
    if (kind == 2)
        abort();
    volatile int *nowhere = reinterpret_cast<volatile int *>(uintptr_t(8));
    *nowhere = 1;
}
