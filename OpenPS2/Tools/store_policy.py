#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path

POLICY = """#ifndef NW_IOS_STATIC_EXECUTION
#define NW_IOS_STATIC_EXECUTION 0
#endif
"""

def _guard_function(text, signature, static_body):
    start=text.index(signature+"\n{")+len(signature+"\n{")
    end=text.index("\n}",start)
    body=text[start:end]
    marker="\n#if TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION\n"
    if body.startswith(marker):
        assert static_body in body, "Unexpected static execution stub: "+signature
        return text
    return text[:start]+marker+static_body+"\n#else"+body+"\n#endif"+text[end:]

def apply(root:Path):
    vendor=root/"Vendor/ARMSX2"
    cmake=vendor/"platforms/ios/CMakeLists.txt"
    text=cmake.read_text()
    marker="option(NW_IOS_STATIC_EXECUTION "
    if marker not in text:
        needle="\t# make pcsx2\n"
        assert text.count(needle)==1
        text=text.replace(needle,"""\toption(NW_IOS_STATIC_EXECUTION "Exclude development-JIT APIs and executable allocations" ON)
\tset_source_files_properties(
\t\t${ARMSX2_ROOT}/common/Darwin/DarwinMisc.cpp
\t\t${ARMSX2_ROOT}/common/Linux/LnxHostSys.cpp
\t\tTARGET_DIRECTORY common
\t\tPROPERTIES COMPILE_DEFINITIONS NW_IOS_STATIC_EXECUTION=$<BOOL:${NW_IOS_STATIC_EXECUTION}>)

"""+needle,1)
    cmake.write_text(text)
    path=vendor/"common/Darwin/DarwinMisc.cpp"
    text=path.read_text()
    if POLICY not in text:
        text=text.replace('#include <TargetConditionals.h>','#include <TargetConditionals.h>\n'+POLICY,1)
        text=text.replace('#if TARGET_OS_IPHONE\nextern "C" int csops','#if TARGET_OS_IPHONE && !NW_IOS_STATIC_EXECUTION\nextern "C" int csops',1)
        text=text.replace('#if TARGET_OS_IPHONE\nstatic void* s_legacy_code_base','#if TARGET_OS_IPHONE && !NW_IOS_STATIC_EXECUTION\nstatic void* s_legacy_code_base',1)
        text=text.replace('#if TARGET_OS_IPHONE\nstatic bool LegacyProtectCodeRange','#if TARGET_OS_IPHONE && !NW_IOS_STATIC_EXECUTION\nstatic bool LegacyProtectCodeRange',1)
        text=text.replace('#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR\nstatic bool HasTXM()','#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR && !NW_IOS_STATIC_EXECUTION\nstatic bool HasTXM()',1)
        text=text.replace('#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR\n__attribute__((noinline, optnone))','#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR && !NW_IOS_STATIC_EXECUTION\n__attribute__((noinline, optnone))',1)
        text=text.replace('int DarwinMisc::iPSX2_FORCE_EE_INTERP = 0;', 'int DarwinMisc::iPSX2_FORCE_EE_INTERP = (TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION) ? 1 : 0;',1)
    for signature,body in [
        ('void HostSys::BeginCodeWrite()', '\treturn;'),
        ('void HostSys::EndCodeWrite()', '\treturn;'),
        ('void HostSys::BeginCodeWriteRange(void* address, size_t size)', '\t(void)address; (void)size;\n\treturn;'),
        ('void HostSys::EndCodeWriteRange(void* address, size_t size)', '\t(void)address; (void)size;\n\treturn;'),
        ('bool DarwinMisc::IsJITAvailable()', '\treturn false;'),
        ('bool DarwinMisc::ValidateJITAlive()', '\treturn false;'),
        ('DarwinMisc::JitMode DarwinMisc::DetectJitMode()', '\ts_jit_mode = JitMode::Legacy;\n\ts_jit_mode_detected = true;\n\treturn s_jit_mode;'),
        ('void* DarwinMisc::MmapCodeDualMap(size_t size)', '\t(void)size;\n\terrno = EPERM;\n\treturn nullptr;'),
        ('void DarwinMisc::MunmapCodeDualMap(void* rx_ptr, size_t size)', '\t(void)rx_ptr; (void)size;\n\tg_code_rw_offset = 0; g_code_rw_base = 0; g_code_rw_size = 0;'),
        ('void DarwinMisc::LegacyEnsureExecutable()', '\treturn;'),
    ]:
        text=_guard_function(text,signature,body)
    path.write_text(text)

    path=vendor/"common/Linux/LnxHostSys.cpp"
    text=path.read_text()
    if POLICY not in text:
        text=text.replace('#include <TargetConditionals.h>','#include <TargetConditionals.h>\n'+POLICY,1)
        needle='\tconst u32 lnxmode = LinuxProt(mode);'
        assert text.count(needle)==1
        text=text.replace(needle,"""#if defined(__APPLE__) && TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION
\tif (mode.CanExecute())
\t\tpxFailRel("Static iOS execution forbids making data memory executable");
#endif
"""+needle,1)
        needle='\tconst uint lnxmode = LinuxProt(mode);'
        assert text.count(needle)==1
        text=text.replace(needle,"""#if defined(__APPLE__) && TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION
\tif (mode.CanExecute())
\t{
\t\terrno = EPERM;
\t\treturn nullptr;
\t}
#endif
"""+needle,1)
        needle='\tuint flags = MAP_ANONYMOUS | MAP_PRIVATE;'
        assert text.count(needle)==1
        text=text.replace(needle,"""#if defined(__APPLE__) && TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION
\tif (jit)
\t{
\t\terrno = EPERM;
\t\treturn nullptr;
\t}
#endif
"""+needle,1)
        text=text.replace('\tif (mode.CanExecute())\n\t\tlnxmode |= PROT_EXEC | PROT_READ;',"""#if !(defined(__APPLE__) && TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION)
\tif (mode.CanExecute())
\t\tlnxmode |= PROT_EXEC | PROT_READ;
#endif""",1)
        text=text.replace('#ifdef __APPLE__\n\tif (jit) {','#if defined(__APPLE__) && !(TARGET_OS_IPHONE && NW_IOS_STATIC_EXECUTION)\n\tif (jit) {',1)
    path.write_text(text)

if __name__ == "__main__":
    apply(Path(__file__).resolve().parents[1])
