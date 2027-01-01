#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / 'OpenPS2/Tools'))
from dynarmic_pool import growing_cache, movable_code, quick_translation, sub, use_pool


def sideload_source(prepared, source=ROOT / 'Build/Source-Sideload'):
    shutil.rmtree(source, ignore_errors=True)
    subprocess.run(['cp', '-cR', prepared, source], check=True)
    for name in ('dynarmic', 'oaknut'):
        link = source / 'externals' / name
        target = link.resolve()
        link.unlink()
        subprocess.run(['cp', '-cR', target, link], check=True)
    use_pool(source / 'externals/dynarmic', source / 'externals/oaknut/include/oaknut/code_block.hpp')
    growing_cache(source / 'externals/dynarmic')
    movable_code(source / 'externals/dynarmic', source / 'externals/oaknut/include/oaknut/code_block.hpp')
    quick_translation(source / 'externals/dynarmic')
    sub(source/'externals/dynarmic/src/dynarmic/CMakeLists.txt',[("elseif (APPLE)\n    find_path(MACH_EXC_DEFS_DIR","elseif (APPLE AND NW_SIDELOAD_JIT)\n    target_sources(dynarmic PRIVATE backend/exception_handler_generic.cpp)\nelseif (APPLE)\n    find_path(MACH_EXC_DEFS_DIR",1)])
    sub(source/'src/core/arm/dynarmic/arm_dynarmic.cpp',[
    ("    auto new_jit = MakeJit();\n","""    EvictJits(MaxPageTables - 1);
    std::unique_ptr<Dynarmic::A32::Jit> new_jit;
    try {
        new_jit = MakeJit();
    } catch (const std::bad_alloc&) {
        jit = nullptr;
        EvictJits(0);
        new_jit = MakeJit();
    }
""",1),
    ("std::unique_ptr<Dynarmic::A32::Jit> ARM_Dynarmic::MakeJit() {\n","""void ARM_Dynarmic::EvictJits(std::size_t keep) {
    for (auto it = jits.begin(); it != jits.end() && jits.size() > keep;) {
        if (it->second.get() == jit || it->second->IsExecuting()) {
            ++it;
        } else {
            it = jits.erase(it);
        }
    }
}

std::unique_ptr<Dynarmic::A32::Jit> ARM_Dynarmic::MakeJit() {
""",1),
    ("    config.define_unpredictable_behaviour = true;\n","    config.define_unpredictable_behaviour = true;\n    config.code_cache_size = CodeCacheSize;\n    config.code_cache_limit = CodeCacheLimit;\n",1)])
    sub(source/'src/core/arm/dynarmic/arm_dynarmic.h',[("    std::unique_ptr<Dynarmic::A32::Jit> MakeJit();\n","    std::unique_ptr<Dynarmic::A32::Jit> MakeJit();\n    void EvictJits(std::size_t keep);\n    static constexpr std::size_t CodeCacheSize = 8 * 1024 * 1024;\n    static constexpr std::size_t CodeCacheLimit = 32 * 1024 * 1024;\n    static constexpr std::size_t MaxPageTables = 2;\n",1)])
    sub(source/'src/video_core/shader/shader_jit_a64_compiler.cpp',[("    std::memcpy(code_mem->ptr(), code_vec.data()","    std::memcpy(code_mem->wptr(), code_vec.data()",1)])
    sub(source/'src/video_core/shader/shader_jit.h',[("    std::unordered_map<u64, std::unique_ptr<JitShader>> cache;\n","    std::unordered_map<u64, std::unique_ptr<JitShader>> cache;\n    InterpreterEngine interpreter;\n",1),('#include "video_core/shader/shader.h"\n','#include "video_core/shader/shader.h"\n#include "video_core/shader/shader_interpreter.h"\n',1)])
    sub(source/'src/video_core/shader/shader_jit.cpp',[
    ("        shader->Compile(&setup.GetProgramCode(), &setup.GetSwizzleData());\n","        try {\n            shader->Compile(&setup.GetProgramCode(), &setup.GetSwizzleData());\n        } catch (const std::bad_alloc&) {\n            shader.reset();\n        }\n",1),
    ("    ASSERT(setup.cached_shader != nullptr);\n","    if (!setup.cached_shader) {\n        interpreter.Run(setup, state);\n        return;\n    }\n",1),
    ('#include "common/assert.h"\n','#include <new>\n#include "common/assert.h"\n',1)])
    return source
