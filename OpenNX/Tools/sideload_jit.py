#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / 'OpenPS2/Tools'))
from dynarmic_pool import sub, use_pool

LOOP = '''    HaltReason {0}(){1} {{
        HaltReason hr;
        do {{
            hr = {0}UntilHalt();
        }} while (std::exchange(cache_was_full, false) && hr == HaltReason::CacheInvalidation);
        return hr;
    }}

    HaltReason {0}UntilHalt() {{
'''


def sleep_in_waits(dynarmic):
    code = dynarmic / 'src/dynarmic'
    shutil.copy2(ROOT / 'Sideload/guest_runs.h', code / 'interface/guest_runs.h')
    for name in ('waiting_runner.h', 'a64_waiting_runner.h', 'a32_waiting_runner.h'):
        shutil.copy2(ROOT / 'Sideload' / name, code / 'backend' / name)
    for arch in ('A64', 'A32'):
        sub(code / f'interface/{arch}/config.h', [
            (f'namespace Dynarmic {{\nnamespace {arch} {{\n', f'namespace Dynarmic {{\nnamespace Backend {{\nstruct GuestRuns;\n}}\n\nnamespace {arch} {{\n', 1),
            ('    bool watched_reads_direct = false;\n', '    bool watched_reads_direct = false;\n    Backend::GuestRuns* guest_runs = nullptr;\n', 1)])
    interp = code / 'backend/interp'
    sub(interp / 'a32_interface.cpp', [
        ('    conf.watched_reads_direct = a32.watched_reads_direct;\n', '    conf.watched_reads_direct = a32.watched_reads_direct;\n    conf.guest_runs = a32.guest_runs;\n', 1)])
    sub(interp / 'loop_wait.cpp', [
        ('#include "dynarmic/common/atomic.h"\n', '#include "dynarmic/common/atomic.h"\n#include "dynarmic/interface/guest_runs.h"\n', 1),
        ('            for (Watched& w : engines) {\n', '            for (Watched& w : engines) {\n                if (const GuestRuns* const runs = w.state->conf->guest_runs; runs && __atomic_load_n(&runs->running, __ATOMIC_RELAXED)) {\n                    last_busy = now;\n                    runs->look(runs->runner);\n                }\n', 1)])
    sub(interp / 'engine.cpp', [
        ('#include "dynarmic/common/atomic.h"\n', '#include "dynarmic/common/atomic.h"\n#include "dynarmic/interface/guest_runs.h"\n', 1),
        ('    const u64 host_fpcr = ReadHostFPCR();\n    WriteHostFPCR(s.fpcr);\n\n    bool run = true;\n', '    const bool only_waits = s.conf->guest_runs && loop_wait && !single_step;\n    if (only_waits) {\n        Atomic::Or(halt_reason, look_request);\n    }\n\n    const u64 host_fpcr = ReadHostFPCR();\n    WriteHostFPCR(s.fpcr);\n\n    bool run = true;\n', 1),
        ('        if (halt != 0) {\n            break;\n        }\n        if (s.cycle_counting && s.ticks <= 0) {\n',
         '        if (halt != 0) {\n            break;\n        }\n        if (only_waits) {\n            const bool begins = s.conf->guest_runs->clock_wait && s.executed_instructions - started_at < first_instructions;\n'
         '            if (!begins && !loop_wait->Looking() && !InCounterPoll(&s)) {\n                break;\n            }\n            Atomic::Or(halt_reason, look_request);\n        }\n'
         '        if (s.cycle_counting && s.ticks <= 0) {\n', 1),
        ('    if (loop_wait) {\n        loop_wait->Stop();\n    }\n    WriteHostFPCR(host_fpcr);\n', '    if (loop_wait) {\n        loop_wait->Stop();\n    }\n    if (only_waits) {\n        EndCounterPoll(&s);\n    }\n    WriteHostFPCR(host_fpcr);\n', 1),
        ('    const bool only_waits =', '    constexpr u64 first_instructions = 1024;\n    const u64 started_at = s.executed_instructions;\n    const bool only_waits =', 1)])
    sub(interp / 'counter_poll.h', [
        ('bool InPacedWait(const State* s);\n', 'bool InPacedWait(const State* s);\n\nbool InCounterPoll(const State* s);\n\nvoid EndCounterPoll(State* s);\n', 1)])
    sub(interp / 'counter_poll.cpp', [
        ('#include "dynarmic/backend/interp/interp.h"\n', '#include "dynarmic/backend/interp/code_cache.h"\n#include "dynarmic/backend/interp/interp.h"\n', 1),
        ('bool SleepInCounterPoll(State* s, u64 value) {\n',
         'bool InCounterPoll(const State* s) {\n    return s->poll.begin_ns != 0 && s->executed_instructions - s->poll.counts <= max_instructions_between_reads;\n}\n\n'
         'void EndCounterPoll(State* s) {\n    CounterPoll& poll = s->poll;\n    if (poll.begin_ns != 0 && poll.last_ns - poll.begin_ns > min_paced_wait_ns) {\n        poll.ends.Ended(poll.link, poll.last_ns);\n    }\n    poll.begin_ns = 0;\n}\n\n'
         'bool SleepInCounterPoll(State* s, u64 value) {\n', 1),
        ('    if (Atomic::Load(&s->halt_word) == 0) {\n', '    const u32 pending = Atomic::Load(&s->halt_word);\n    if (pending == 0 || (s->conf->guest_runs && pending == look_request)) {\n', 1),
        ('const_cast<u32*>(&s->halt_word), 0, sizeof(u32), OS_SYNC_WAIT', 'const_cast<u32*>(&s->halt_word), pending, sizeof(u32), OS_SYNC_WAIT', 1)])
    arm64 = code / 'backend/arm64'
    sub(arm64 / 'a64_address_space.cpp', [
        ('    prelude_info.get_cntpct = EmitCallTrampoline<&A64::UserCallbacks::GetCNTPCT>(code, conf.callbacks);\n',
         '    prelude_info.get_cntpct = conf.guest_runs ? EmitClockTrampoline(code, conf.guest_runs) : EmitCallTrampoline<&A64::UserCallbacks::GetCNTPCT>(code, conf.callbacks);\n', 1),
        ('template<auto mfp, typename T>\nstatic void* EmitWrappedReadCallTrampoline(',
         'static void* EmitClockTrampoline(oaknut::CodeGenerator& code, GuestRuns* runs) {\n    using namespace oaknut::util;\n    oaknut::Label l_addr, l_runs;\n    void* target = code.xptr<void*>();\n'
         '    code.LDR(X0, l_runs);\n    code.LDR(Xscratch0, l_addr);\n    code.BR(Xscratch0);\n    code.align(8);\n    code.l(l_runs);\n    code.dx(std::bit_cast<u64>(runs));\n    code.l(l_addr);\n'
         '    code.dx(std::bit_cast<u64>(&ReadGuestClock<A64::UserCallbacks>));\n    return target;\n}\n\ntemplate<auto mfp, typename T>\nstatic void* EmitWrappedReadCallTrampoline(', 1),
        ('#include "dynarmic/interface/exclusive_monitor.h"\n', '#include "dynarmic/interface/exclusive_monitor.h"\n#include "dynarmic/interface/guest_runs.h"\n', 1)])


def sideload_source(source, oaknut):
    source = Path(source)
    dynarmic = source / 'src/dynarmic'
    headers = dynarmic / 'pool/include'
    shutil.rmtree(dynarmic / 'pool', ignore_errors=True)
    shutil.copytree(Path(oaknut) / 'include', headers)
    for name in ('NWJITPool.h', 'NWJITPoolTable.h'):
        shutil.copy2(ROOT.parent / 'OpenPS2/Sources/NWJIT' / name, headers / name)
    use_pool(dynarmic, headers / 'oaknut/code_block.hpp')

    arm64 = dynarmic / 'src/dynarmic/backend/arm64'
    sub(arm64 / 'address_space.h', [
        ('    void ClearCache();\nprotected:\n', '    void ClearCache();\n\n    bool TakeOverflow() {\n        return std::exchange(overflowed, false);\n    }\n\n    void StopWhenFull(volatile u32* reason) {\n        stop_reason = reason;\n    }\n\nprotected:\n', 1),
        ('    const std::size_t code_cache_size;\n', '    const std::size_t code_cache_size;\n    bool overflowed = false;\n    volatile u32* stop_reason = nullptr;\n', 1),
        ('#include <optional>\n', '#include <optional>\n#include <utility>\n', 1)])
    sub(arm64 / 'address_space.cpp', [
        ('    if (GetRemainingSize() < 1024 * 1024) {\n        ClearCache();\n    }\n',
         '    if (GetRemainingSize() < 2 * 1024 * 1024 && !overflowed) {\n        overflowed = true;\n        Atomic::Or(stop_reason, static_cast<u32>(HaltReason::CacheInvalidation));\n    }\n'
         '    if (GetRemainingSize() < 256 * 1024) {\n        ClearCache();\n    }\n', 1),
        ('#include "dynarmic/common/cast_util.h"\n', '#include "dynarmic/common/atomic.h"\n#include "dynarmic/common/cast_util.h"\n', 1)])
    sub(arm64 / 'address_space.cpp', [
        ('                LinkBlockLinks(block_info.entry_point, target_ptr, relocation_iter->second);\n            }\n\n'
         '            mem.invalidate(reinterpret_cast<u32*>(block_info.entry_point), block_info.size);\n',
         '                LinkBlockLinks(block_info.entry_point, target_ptr, relocation_iter->second);\n'
         '                for (const auto& [offset, type] : relocation_iter->second) {\n'
         '                    mem.invalidate(reinterpret_cast<u32*>(block_info.entry_point + offset), type == BlockRelocationType::Branch ? 4 : 8);\n'
         '                }\n            }\n', 1)])
    sub(arm64 / 'emit_arm64.cpp', [('        reg_alloc.AssertAllUnlocked();\n', '', 1)])
    for name in ('a64_address_space.cpp', 'a32_address_space.cpp'):
        sub(arm64 / name, [('    mem.invalidate_all();\n', '    mem.invalidate(mem.ptr(), static_cast<std::size_t>(prelude_info.end_of_prelude));\n', 1)])
    for name in ('arm_dynarmic_64.cpp', 'arm_dynarmic_32.cpp'):
        sub(source / 'src/core/arm/dynarmic' / name, [('    // Unsafe optimizations\n', '    config.optimizations |= Dynarmic::OptimizationFlag::DisableVerification;\n\n    // Unsafe optimizations\n', 1)])
    for name, override in (('a64_interface.cpp', ''), ('a32_interface.cpp', ' override')):
        path = arm64 / name
        sub(path, [
            ('            , core(conf) {}\n', '            , core(conf) {\n        current_address_space.StopWhenFull(&halt_reason);\n    }\n', 1),
            (f'    HaltReason Run(){override} {{\n', LOOP.format('Run', override), 1),
            (f'    HaltReason Step(){override} {{\n', LOOP.format('Step', override), 1),
            ('            ClearHalt(HaltReason::CacheInvalidation);\n\n', '            ClearHalt(HaltReason::CacheInvalidation);\n\n            if (current_address_space.TakeOverflow()) {\n                cache_was_full = true;\n                invalidate_entire_cache = true;\n            }\n\n', 1),
            ('    bool invalidate_entire_cache = false;\n', '    bool invalidate_entire_cache = false;\n    bool cache_was_full = false;\n', 1),
            ('#include <mutex>\n', '#include <mutex>\n#include <utility>\n', 1)])

    cmake = dynarmic / 'src/dynarmic/CMakeLists.txt'
    sub(cmake, [
        ('    if (NOT IOS)\n        target_link_libraries(dynarmic PRIVATE merry::oaknut)\n',
         '    if (TRUE)\n        target_include_directories(dynarmic BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../pool/include)\n        target_compile_definitions(dynarmic PRIVATE NW_SIDELOAD_JIT=1)\n        target_sources(dynarmic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../pool/NWPoolClient.cpp)\n', 1),
        ('elseif (APPLE)\n    find_path(MACH_EXC_DEFS_DIR', 'elseif (APPLE)\n    target_sources(dynarmic PRIVATE backend/exception_handler_generic.cpp)\nelseif (FALSE)\n    find_path(MACH_EXC_DEFS_DIR', 1)])
    sub(dynarmic / 'CMakeLists.txt', [('if (ARCHITECTURE_arm64 AND NOT IOS)\n', 'if (FALSE)\n', 1)])
    (dynarmic / 'pool/NWPoolClient.cpp').write_text('''// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWJITPoolTable.h"

#include <atomic>
#include <libkern/OSCacheControl.h>

namespace {
std::atomic<const NWJITPoolTable*> pool{nullptr};
constexpr std::size_t kEngineBytes = 224u << 20;
}

bool NWUseJITPool(const NWJITPoolTable* table) {
    if (!table || table->size < sizeof(NWJITPoolTable)) return false;
    pool.store(table, std::memory_order_release);
    return true;
}
bool NWJITPoolUsable() { return NWJITCurrentState() == NWJITStateActive && NWJITPoolFreeBytes() >= kEngineBytes; }

extern "C" {
NWJITState NWJITCurrentState(void) { auto* t = pool.load(std::memory_order_acquire); return t ? t->state() : NWJITStateUnavailableBuild; }
bool NWJITPoolLease(size_t bytes, NWJITLease* out) { auto* t = pool.load(std::memory_order_acquire); return t && t->lease(bytes, out); }
void NWJITPoolRelease(const NWJITLease* lease) { auto* t = pool.load(std::memory_order_acquire); if (t && lease && lease->rx) t->release(lease); }
size_t NWJITPoolFreeBytes(void) { auto* t = pool.load(std::memory_order_acquire); return t ? t->freeBytes() : 0; }
void NWJITFlush(const void* rx, size_t bytes) { sys_icache_invalidate(const_cast<void*>(rx), bytes); }
}
''')
    sleep_in_waits(dynarmic)
    retry = '''        for (UserConfig smaller = conf; smaller.code_cache_size >= 4 * 1024 * 1024; smaller.code_cache_size /= 2) {
            try {
                return Backend::MakeA%sSleepingRunner(smaller, conf);
            } catch (const std::bad_alloc&) {
            }
        }
'''
    sub(dynarmic / 'src/dynarmic/backend/a64_jit.cpp', [
        ('            : runner{conf.use_interpreter || Backend::interpreter_override.load(std::memory_order_relaxed)\n                         ? Backend::MakeA64InterpreterRunner(conf)\n                         : Backend::MakeA64JitRunner(conf)} {}\n',
         '            : runner{Make(conf)} {}\n\n    static std::unique_ptr<Backend::A64Runner> Make(const UserConfig& conf) {\n        if (!conf.use_interpreter && !Backend::InterpreterOverride()) {\n' + (retry % '64').replace('        ', '            ', 1).replace('\n        ', '\n            ') + '        }\n        return Backend::MakeA64InterpreterRunner(conf);\n    }\n', 1),
        ('#include <memory>\n', '#include <memory>\n#include <new>\n', 1),
        ('#include "dynarmic/backend/a64_runner.h"\n', '#include "dynarmic/backend/a64_waiting_runner.h"\n', 1)])
    sub(dynarmic / 'src/dynarmic/backend/a32_jit.cpp', [
        ('        return Backend::MakeA32JitRunner(conf);\n', retry % '32', 1),
        ('#include <memory>\n', '#include <memory>\n#include <new>\n', 1),
        ('#include "dynarmic/backend/a32_runner.h"\n', '#include "dynarmic/backend/a32_waiting_runner.h"\n', 1)])

    for name in ('32', '64'):
        sub(source / f'src/core/arm/dynarmic/arm_dynarmic_{name}.cpp', [
            ('    config.code_cache_size = std::uint32_t(128_MiB);\n', '    config.code_cache_size = std::uint32_t(48_MiB);\n', 1),
            ('        config.code_cache_size = std::uint32_t(8_MiB);\n', '        config.code_cache_size = std::uint32_t(4_MiB);\n', 1)])
    sub(source / 'src/common/settings.cpp', [
        ('    if (values.cpu_backend.GetValue() == CpuBackend::Interpreter)\n        return false;\n', '    if (values.cpu_backend.GetValue() != CpuBackend::Nce)\n        return false;\n', 1)])
    core = source / 'src/nx_core'
    sub(core / 'nx_core.cpp', [
        ('    return process && Settings::values.cpu_backend.GetValue() == Settings::CpuBackend::Interpreter;\n', '    return process && Settings::values.cpu_backend.GetValue() != Settings::CpuBackend::Nce;\n', 1),
        ('    Settings::values.cpu_backend.SetValue(Settings::CpuBackend::Interpreter);\n', '    Settings::values.cpu_backend.SetValue(NWJITPoolUsable() ? Settings::CpuBackend::Dynarmic : Settings::CpuBackend::Interpreter);\n', 1),
        ('int nxc_create(const nxc_options* options) {\n', 'int nxc_use_jit_pool(const void* table) {\n    return NWUseJITPool(static_cast<const NWJITPoolTable*>(table)) ? NXC_OK : NXC_E_UNSUPPORTED;\n}\n\nint nxc_uses_jit(void) {\n    return Current() && Settings::values.cpu_backend.GetValue() == Settings::CpuBackend::Dynarmic;\n}\n\nint nxc_create(const nxc_options* options) {\n', 1),
        ('#include "nx_core/nx_core.h"\n', '#include "nx_core/nx_core.h"\nstruct NWJITPoolTable;\nbool NWUseJITPool(const NWJITPoolTable* table);\nbool NWJITPoolUsable();\n', 1)])
    sub(core / 'nx_core.h', [('int nxc_create(const nxc_options* options);\n', 'int nxc_use_jit_pool(const void* table);\nint nxc_uses_jit(void);\n\nint nxc_create(const nxc_options* options);\n', 1)])
    sub(core / 'exports.txt', [('_nxc_create\n', '_nxc_create\n_nxc_use_jit_pool\n_nxc_uses_jit\n', 1)])
    return source


if __name__ == '__main__':
    sideload_source(sys.argv[1], sys.argv[2])
