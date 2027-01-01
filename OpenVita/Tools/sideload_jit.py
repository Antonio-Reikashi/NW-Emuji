#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import re, shutil, subprocess, sys
from pathlib import Path

OPENVITA = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(OPENVITA.parent / 'OpenPS2/Tools'))
from dynarmic_pool import growing_cache, movable_code, private_reservations, quick_translation, sub, use_pool


def clone(source, target):
    shutil.rmtree(target, ignore_errors=True)
    subprocess.run(['cp', '-cR', source, target], check=True)
    return target


def sideload_recompiler(work):
    target = clone(OPENVITA / 'OfficialCPU/Dependencies/dynarmic-official', work / 'recompiler')
    use_pool(target, target / 'externals/oaknut/include/oaknut/code_block.hpp')
    growing_cache(target)
    movable_code(target, target / 'externals/oaknut/include/oaknut/code_block.hpp')
    quick_translation(target)
    private_reservations(target)
    shutil.copy2(OPENVITA / 'OfficialCPU/Recompiler/exception_handler_engine.cpp', target / 'src/dynarmic/backend')
    return target


def sideload_source(prepared, target):
    source = clone(prepared, target)
    sub(source / 'vita3k/cpu/src/cpu.cpp', [
        ('#include <util/types.h>\n', '#include <util/types.h>\n\n#if NW_SIDELOAD_JIT\n'
         'CPUStatePtr nw_recompiler_cpu(MemState& mem, SceUID thread_id, std::size_t processor_id, bool optimize);\n#endif\n', 1),
        ('#ifdef OPENVITA_OFFICIAL_INTERPRETER\n#if defined(NWVITA_CPU_PRIVATE_CERTIFIED)',
         '#if NW_SIDELOAD_JIT\n    if (CPUStatePtr cpu = nw_recompiler_cpu(mem, thread_id, processor_id, cpu_opt))\n        return cpu;\n#endif\n'
         '#ifdef OPENVITA_OFFICIAL_INTERPRETER\n#if defined(NWVITA_CPU_PRIVATE_CERTIFIED)', 1)])
    shutil.copy2(OPENVITA / 'OfficialCPU/Recompiler/recompiler_shelf.inc', source / 'vita3k/cpu/src')
    processor = source / 'vita3k/cpu/src/dynarmic_cpu.cpp'
    text = processor.read_text()
    start, end = text.index('class ArmDynarmicCallback : '), text.index('static Dynarmic::ExclusiveMonitor shared_monitor')
    text = text[:start] + re.sub(r'\bcpu\.(?=\w)', 'cpu->', text[start:end]) + text[end:]
    processor.write_text(text)
    sub(processor, [
        ('    DynarmicCPU &cpu;\n', '    DynarmicCPU *cpu;\n', 1),
        ('        : cpu(cpu) {}\n', '        : cpu(&cpu) {}\n\n    void use(DynarmicCPU &owner) {\n        cpu = &owner;\n    }\n', 1),
        ('shared_monitor(MAX_CORE_COUNT);\n', 'shared_monitor(256);\n', 1),
        ('    config.processor_id = processor_id;\n', '    config.processor_id = slot;\n', 1),
        ('shared_monitor.ClearProcessor(processor_id);', 'shared_monitor.ClearProcessor(slot);', 1),
        ('    jit = make_jit();\n}\n\nDynarmicCPU::~DynarmicCPU() = default;\n', '    @\n', 1),
        ('    jit = make_jit();\n', '    replace_jit();\n', 2),
        ('    config.enable_cycle_counting = false;\n', '    config.enable_cycle_counting = false;\n'
         '    config.code_cache_size = 1024 * 1024;\n    config.code_cache_limit = 32 * 1024 * 1024;\n', 1)])
    text = processor.read_text()
    start = text.index('DynarmicCPU::DynarmicCPU(')
    processor.write_text(text[:start] + '#include "recompiler_shelf.inc"\n' + text[text.index('    @\n') + len('    @\n'):])
    sub(source / 'vita3k/cpu/include/cpu/impl/dynarmic_cpu.h', [
        ('    bool cpu_opt;\n', '    bool cpu_opt;\n    std::size_t slot = 0;\n    Address entry;\n    std::uint64_t generation;\n', 1),
        ('    std::unique_ptr<Dynarmic::A32::Jit> make_jit();\n', '    std::unique_ptr<Dynarmic::A32::Jit> make_jit();\n    void replace_jit();\n', 1)])
    sub(source / 'vita3k/kernel/src/kernel.cpp', [
        ('void KernelState::invalidate_jit_cache(Address start, size_t length) {\n', '#if NW_SIDELOAD_JIT\n'
         'void nw_recompiler_entry(Address entry);\nvoid nw_recompiler_clear();\n'
         'void nw_recompiler_invalidate(Address start, size_t length);\n#endif\n\n'
         'void KernelState::invalidate_jit_cache(Address start, size_t length) {\n#if NW_SIDELOAD_JIT\n'
         '    nw_recompiler_invalidate(start, length);\n#endif\n', 1),
        ('    CPUStatePtr cpu = init_cpu(', '#if NW_SIDELOAD_JIT\n    nw_recompiler_entry(entry_point);\n#endif\n    CPUStatePtr cpu = init_cpu(', 1),
        ('    corenum_allocator.alloc.reset();\n', '#if NW_SIDELOAD_JIT\n    nw_recompiler_clear();\n#endif\n\n    corenum_allocator.alloc.reset();\n', 1)])
    sub(source / 'vita3k/mem/src/mem.cpp', [
        ('static void signal_handler(int sig, siginfo_t *info, void *uct) noexcept {\n', '#if NW_SIDELOAD_JIT\n'
         'bool nw_recompiler_fault(unsigned long long *pc) noexcept;\n#endif\n'
         'static void signal_handler(int sig, siginfo_t *info, void *uct) noexcept {\n', 1),
        ('is_writing)) {\n            return;\n        }\n    }\n\n    LOG_CRITICAL("Unhandled access to 0x{:X}", reinterpret_cast<uintptr_t>(info->si_addr));\n    raise(',
         'is_writing)) {\n            return;\n        }\n#if NW_SIDELOAD_JIT\n        if (nw_recompiler_fault(&context->uc_mcontext->__ss.__pc)) {\n            return;\n        }\n#endif\n    }\n\n'
         '    LOG_CRITICAL("Unhandled access to 0x{:X}", reinterpret_cast<uintptr_t>(info->si_addr));\n    raise(', 1)])
    return source
