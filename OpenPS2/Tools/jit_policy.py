#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path

def apply(root:Path):
    vendor=root/'Vendor/ARMSX2'
    scene=vendor/'platforms/ios/Runtime/SceneDelegate.mm'
    text=scene.read_text()
    old='    DarwinMisc::iPSX2_FORCE_EE_INTERP = 1;'
    new='''#if !NW_PLAYER_DEVELOPMENT_JIT || TARGET_OS_SIMULATOR
    DarwinMisc::iPSX2_FORCE_EE_INTERP = 1;
#endif'''
    if new not in text and old in text:text=text.replace(old,new,1)
    assert new in text,'Unknown interpreter policy hook'
    protocol='''#if NW_PLAYER_DEVELOPMENT_JIT && !TARGET_OS_SIMULATOR
    if ([[NSProcessInfo processInfo].arguments containsObject:@"--nw-jit-game"])
        setenv("ARMSX2_JIT_PROTOCOL", "universal", 1);
#endif
'''
    if 'setenv("ARMSX2_JIT_PROTOCOL", "universal", 1);' not in text:
        text=text.replace(new,protocol+new,1)
    if '#import "NWJIT.h"' not in text:
        text='#import "NWJIT.h"\n'+text
    marker='        const bool cpuInitOk = VMManager::Internal::CPUThreadInitialize();'
    if 'NWJITPublishMemoryState(cpuInitOk' not in text:
        assert marker in text
        text=text.replace(marker,marker+'\n        NWJITPublishMemoryState(cpuInitOk && SysMemory::HasCodeMemory(), !DarwinMisc::iPSX2_FORCE_EE_INTERP);',1)
    marker='                        VMManager::Internal::CPUThreadShutdown();'
    if 'NWJITPublishMemoryState(NO, NO)' not in text:
        assert marker in text
        text=text.replace(marker,'                        NWJITPublishMemoryState(NO, NO);\n'+marker,1)
    scene.write_text(text)
    launcher = vendor/'platforms/ios/Swift/Gameplay/EmulatorBridge.swift'
    source = launcher.read_text()
    guards = [
        ('    static func open(reason: String = "manual", completion: ((Bool) -> Void)? = nil) {',
         '        guard NWJITDevelopmentBuild() else {\n            completion?(false)\n            return\n        }'),
        ('    static func autoOpenIfNeeded(reason: String) {',
         '        guard NWJITDevelopmentBuild() else { return }'),
    ]
    for signature, guard in guards:
        if signature+'\n'+guard not in source:
            assert source.count(signature) == 1, 'Upstream StikDebug hook changed'
            source = source.replace(signature, signature+'\n'+guard, 1)
    launcher.write_text(source)
    allocator=vendor/'common/Darwin/DarwinMisc.cpp'
    text=allocator.read_text()
    if 'txm_universal_sigtrap' not in text:
        start=text.index('\t\telse // universal protocol\n')
        end=text.index('\n\t\tif (!brk_ok)',start)
        text=text[:start]+'''\t\telse // universal protocol
\t\t{
\t\t\tstd::fprintf(stderr, "@@JIT_ALLOC@@ txm_register_universal_begin rx=%p size=0x%zx\\n", rx_ptr, size);
\t\t\tstd::fflush(stderr);
\t\t\tif (sigsetjmp(s_alloc_brk_jmp, 1) == 0)
\t\t\t{
\t\t\t\tJIT26PrepareRegion(rx_ptr, size);
\t\t\t\tstd::fprintf(stderr, "@@JIT_ALLOC@@ txm_register_universal_ok\\n");
\t\t\t\tstd::fflush(stderr);
\t\t\t\tJIT26Detach();
\t\t\t\tbrk_ok = true;
\t\t\t\tstd::fprintf(stderr, "@@JIT_ALLOC@@ txm_detach_ok\\n");
\t\t\t\tstd::fflush(stderr);
\t\t\t}
\t\t\telse
\t\t\t{
\t\t\t\tstd::fprintf(stderr, "@@JIT_ALLOC@@ txm_universal_sigtrap\\n");
\t\t\t\tstd::fflush(stderr);
\t\t\t}
\t\t}'''+text[end:]
    allocator.write_text(text)

if __name__=='__main__':apply(Path(__file__).resolve().parents[1])
