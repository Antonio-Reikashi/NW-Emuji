#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "src/vice")
ENGINE = os.path.join(ROOT, "engine")


TARGETS = {
    "macos": ("macosx", "arm64-apple-macos13.0"),
    "ios": ("iphoneos", "arm64-apple-ios18.0"),
    "iossim": ("iphonesimulator", "arm64-apple-ios18.0-simulator"),
}

INCLUDES = """
vice/src/arch/headless vice/src vice/src/arch/shared vice/src/sid vice/src/c64
vice/src/c64/cart vice/src/core vice/src/core/rtc vice/src/datasette vice/src/diag
vice/src/drive vice/src/drive/iec vice/src/drive/iec/c64exp vice/src/drive/ieee
vice/src/drive/tcbm vice/src/fsdevice vice/src/imagecontents vice/src/joyport
vice/src/lib/p64 vice/src/lib vice/src/monitor vice/src/printerdrv vice/src/raster
vice/src/rs232drv vice/src/rtc vice/src/samplerdrv vice/src/tape vice/src/tapeport
vice/src/userport vice/src/vdrive vice/src/viciisc vice/src/video
vice/src/arch/shared/hotkeys vice/src/arch/shared/socketdrv vice/src/gfxoutputdrv
""".split()


def run(args, **kw):
    r = subprocess.run(args, **kw)
    if r.returncode:
        sys.exit(r.returncode)
    return r


def prepare():
    patched = os.path.join(ROOT, "build/patched")
    patches = sorted(p for p in os.listdir(os.path.join(ROOT, "patches")) if p.endswith(".patch"))
    stamp = os.path.join(ROOT, "build/patched.stamp")
    newest = max([os.path.getmtime(os.path.join(ROOT, "patches", p)) for p in patches] + [0])
    if os.path.exists(stamp) and os.path.getmtime(stamp) > newest:
        return patched
    shutil.rmtree(patched, ignore_errors=True)
    os.makedirs(os.path.dirname(patched), exist_ok=True)
    run(["cp", "-Rc", os.path.join(SRC, "vice/src"), patched + ".tmp"])
    os.makedirs(os.path.join(patched, "vice"))
    os.rename(patched + ".tmp", os.path.join(patched, "vice/src"))
    text = open(os.path.join(patched, "vice/src/debug.h.in")).read().replace("@DEBUGBUILD@", "0")
    open(os.path.join(patched, "vice/src/debug.h"), "w").write(text)
    for p in patches:
        run(["patch", "-s", "-p1", "-d", patched, "-i", os.path.join(ROOT, "patches", p)])
    open(stamp, "w").close()
    return patched


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("target", choices=list(TARGETS), nargs="?", default="macos")
    ap.add_argument("--sanitize", action="store_true")
    ap.add_argument("--profile", choices=["generate", "use"])
    ap.add_argument("--sampling", type=int, default=2)
    ap.add_argument("--fast-core", action="store_true")
    ap.add_argument("--keep-going", action="store_true")
    ap.add_argument("--vectorize", action="store_true")
    a = ap.parse_args()
    prepare()
    patched = "build/patched"
    sdk, triple = TARGETS[a.target]
    sysroot = subprocess.check_output(["xcrun", "--sdk", sdk, "--show-sdk-path"], text=True).strip()
    cc = subprocess.check_output(["xcrun", "--sdk", sdk, "-f", "clang"], text=True).strip()
    name = (a.target if sdk == "macosx" else sdk) + ("-san" if a.sanitize else "") + ("-gen" if a.profile == "generate" else "")
    if a.fast_core:
        name += "-x64"
    if a.vectorize:
        name += "-vec"
    out = os.path.join("build", name)
    os.chdir(ROOT)
    os.makedirs(out, exist_ok=True)
    base = ["-target", triple, "-isysroot", sysroot, "-DNDEBUG", "-D__X64__" if a.fast_core else "-D__X64SC__", "-DHAVE_CONFIG_H",
            "-fvisibility=hidden", "-ffunction-sections", "-fno-common", "-fno-strict-aliasing", "-fwrapv", "-fwrapv-pointer",
            "-fno-math-errno", "-ffp-contract=off", "-gline-tables-only", "-Wno-everything", "-fmacro-prefix-map=" + ROOT + "=c64", "-fdebug-prefix-map=" + ROOT + "=c64",
            "-Werror=implicit-function-declaration", "-Werror=return-type", "-Werror=int-conversion"]
    if a.sanitize:
        base += ["-O1", "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-DNW_SANITIZE=1",
                 "-fno-sanitize=alignment,function,pointer-overflow"]
    else:
        base += ["-O2"]
    if not a.vectorize:
        base += ["-fno-vectorize"]
    if a.profile == "generate":
        base += ["-fprofile-generate"]
    prof = "engine/pgo.profdata"
    if not a.sanitize and a.profile != "generate" and os.path.exists(prof):
        base += ["-fprofile-use=" + prof]
    inc = ["-Iengine/include", "-Iengine/arch", "-I../common"]
    inc += ["-I" + os.path.join(patched, d.replace("viciisc", "vicii") if a.fast_core else d) for d in INCLUDES]
    if a.fast_core:
        inc.append("-I" + os.path.join(patched, "vice/src/c64dtv"))
    shim = ["-include", "engine/include/nw_shim.h"]
    q = lambda xs: " ".join(x.replace("$", "$$").replace(" ", "$ ") for x in xs)
    lines = ["builddir = " + out, "cflags = " + q(base + ["-std=gnu11"] + inc + shim),
             "xflags = " + q(base + ["-std=gnu++17", "-fno-threadsafe-statics", "-DNEW_8580_FILTER=1", "-fno-c++-static-destructors", "-fno-exceptions", "-fno-rtti"] + inc),
             "cc = " + q([cc]),
             "rule c", "  command = $cc $cflags -MMD -MF $out.d -c $in -o $out", "  depfile = $out.d", "  deps = gcc",
             "  description = CC $in",
             "rule m", "  command = $cc $cflags -DNW_SHIM_IMPLEMENTATION=1 -MMD -MF $out.d -c $in -o $out", "  depfile = $out.d", "  deps = gcc",
             "  description = CC $in",
             "rule w", "  command = $cc $cflags -DNW_SAMPLING=%d -MMD -MF $out.d -c $in -o $out" % a.sampling, "  depfile = $out.d", "  deps = gcc",
             "  description = CC $in",
             "rule x", "  command = $cc -x c++ $xflags -MMD -MF $out.d -c $in -o $out", "  depfile = $out.d", "  deps = gcc",
             "  description = CXX $in",
             "rule v", "  command = $cc -x c++ $xflags -fvectorize -MMD -MF $out.d -c $in -o $out", "  depfile = $out.d", "  deps = gcc",
             "  description = CXX $in"]
    objs = []
    files = [os.path.join(patched, l.strip()) for l in open(os.path.join(ENGINE, "files.txt")) if l.strip()]
    if a.fast_core:
        swap = {"c64cpusc.c": "c64cpu.c", "c64memsc.c": "c64mem.c", "c64scmodel.c": "c64model.c"}
        files = [os.path.join(os.path.dirname(f), swap.get(os.path.basename(f), os.path.basename(f))) for f in files if "/viciisc/" not in f]
        names = "badline color draw fetch irq mem phi1 resources snapshot sprites stubs timing".split()
        files += [os.path.join(patched, "vice/src/vicii/vicii-%s.c" % n) for n in names] + [os.path.join(patched, "vice/src/vicii/vicii.c"), os.path.join(patched, "vice/src/dma.c")]
        files += [os.path.join(patched, "vice/src/raster", f) for f in sorted(os.listdir(os.path.join(patched, "vice/src/raster"))) if f.endswith(".c")]
        files = sorted(set(files))
    own = [os.path.join("engine/arch", f) for f in sorted(os.listdir(os.path.join(ENGINE, "arch"))) if f.endswith((".c", ".cc"))]
    for f in files + own:
        rel = f.replace("/", "_")
        o = os.path.join(out, "obj", rel + ".o")
        rule = "m" if f.endswith("/nwmem.c") else "w" if f.endswith("/nwc64.c") else "c" if f.endswith(".c") else "v" if f.endswith("/resid/sid.cc") else "x"
        lines.append("build %s: %s %s | %s" % (q([o]), rule, q([f]), "engine/include/config.h engine/include/nw_shim.h engine/pgo.profdata"))
        objs.append(o)
    lines.append("build all: phony " + q(objs))
    lines.append("default all")
    open(os.path.join(out, "build.ninja"), "w").write("\n".join(lines) + "\n")
    filelist = os.path.join(out, "objs.txt")
    open(filelist, "w").write("\n".join(objs) + "\n")
    r = subprocess.run(["ninja", "-f", os.path.join(out, "build.ninja"), "-j6", "--quiet"] + (["-k", "0"] if a.keep_going else []))
    if r.returncode:
        sys.exit(r.returncode)
    final = os.path.join(out, "NWComputerC64.o")
    plat = {"macos": ("macos", "13.0"), "ios": ("ios", "18.0"), "iossim": ("ios-simulator", "18.0")}[a.target]
    sdkver = subprocess.check_output(["xcrun", "--sdk", sdk, "--show-sdk-version"], text=True).strip()
    run([cc.replace("clang", "ld"), "-r", "-arch", "arm64", "-platform_version", plat[0], plat[1], sdkver,
         "-syslibroot", sysroot, "-exported_symbol", "_NWComputerC64", "-filelist", filelist,
         "-rename_section", "__DATA", "__data", "__DATA", "__nwc64_data",
         "-rename_section", "__DATA", "__common", "__DATA", "__nwc64_bss",
         "-rename_section", "__DATA", "__bss", "__DATA", "__nwc64_bss",
         "-o", final])
    print(final)


main()
