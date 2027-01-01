#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds NXCore.xcframework, the Nintendo Switch engine of NW-Emuji (no JIT, unencrypted package containers only).

  build_engine.py [--engine TREE] [--work DIR] [--sdk iphoneos] [--sdk iphonesimulator] [--out DIR] [--jobs N] [--sideload-jit]

1. The source tree (OpenNX/Vendor/eden, or --engine) is copied to the work folder.
2. Tools/build_deps.py builds FFmpeg (VP8 and VP9 only) for each SDK.
3. CMake and Ninja build NXCore.framework for each SDK. The other dependencies are the packages pinned in
   cpmfile.json, taken from --packages (default OpenNX/Vendor/packages, or NW_NX_PACKAGES) or downloaded into it.
4. The slices are assembled into OUT/NXCore.xcframework with PROVENANCE.json. Default OUT: OpenPS2/Vendor/Prebuilt/Switch.

--sideload-jit builds the engine of the sideload edition (Tools/sideload_jit.py) for devices into
OpenPS2/Vendor/Prebuilt/Switch-Sideload.

Needs Xcode, CMake, Ninja and LLVM's clang (Homebrew "llvm"): the engine uses C++ library features of a newer libc++ than
Xcode's.
"""
from pathlib import Path
import argparse, hashlib, json, os, re, shutil, subprocess, sys

NX = Path(__file__).resolve().parents[1]
ROOT = NX.parent
SLICES = {'iphoneos': 'ios-arm64', 'iphonesimulator': 'ios-arm64-simulator'}
OPTIONS = ['ENABLE_QT=OFF', 'YUZU_CMD=OFF', 'YUZU_ROOM=OFF', 'YUZU_ROOM_STANDALONE=OFF', 'YUZU_TESTS=OFF', 'DYNARMIC_TESTS=OFF',
           'ENABLE_WERROR=OFF', 'ENABLE_LIBUSB=OFF', 'ENABLE_RESHADE=OFF', 'USE_DISCORD_PRESENCE=OFF', 'ENABLE_WIFI_SCAN=OFF',
           'ENABLE_CUBEB=OFF', 'YUZU_USE_BUNDLED_FFMPEG=OFF', 'YUZU_USE_EXTERNAL_FFMPEG=OFF',
           'YUZU_USE_BUNDLED_SDL3=OFF',
           'YUZU_USE_BUNDLED_MOLTENVK=OFF', 'YUZU_USE_BUNDLED_SIRIT=OFF', 'VulkanHeaders_FORCE_BUNDLED=ON',
           'VulkanUtilityLibraries_FORCE_BUNDLED=ON', 'NX_CORE_MOLTENVK=', 'CMAKE_SHARED_LINKER_FLAGS=-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const -Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring -Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab', 'NX_APP_FRAMEWORK=ON', 'NX_PACKAGE_TITLES=ON']
STAMP = 'PREPARED.json'


def run(command, log, **kwargs):
    print('>', log.name, flush=True)
    with open(log, 'w') as handle:
        if subprocess.run([str(c) for c in command], stdout=handle, stderr=subprocess.STDOUT, **kwargs).returncode:
            sys.exit(f'build_engine: {command[0]} failed, see {log}')


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def sync(stage, out):
    """Makes out a copy of stage; unchanged files are left alone. Returns (files, changed files)."""
    out.mkdir(parents=True, exist_ok=True)
    wanted = {p.relative_to(stage).as_posix() for p in stage.rglob('*') if p.is_file()}
    changed = 0
    for path in sorted(out.rglob('*'), reverse=True):
        if path.is_file() and path.relative_to(out).as_posix() not in wanted:
            path.unlink()
        elif path.is_dir() and not any(path.iterdir()):
            path.rmdir()
    for name in sorted(wanted):
        source, target = stage / name, out / name
        if target.is_file() and target.read_bytes() == source.read_bytes():
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        shutil.copymode(source, target)
        changed += 1
    return len(wanted), changed


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--engine', type=Path, default=NX / 'Vendor/eden')
    p.add_argument('--packages', type=Path, default=Path(os.environ.get('NW_NX_PACKAGES') or NX / 'Vendor/packages'))
    p.add_argument('--archives', type=Path, default=NX / 'Vendor/archives')
    p.add_argument('--work', type=Path, default=NX / 'Build' if ' ' not in str(NX) else Path.home() / 'Library/Caches/NXEmuji-Core')
    p.add_argument('--sdk', action='append', choices=list(SLICES))
    p.add_argument('--out', type=Path)
    p.add_argument('--sideload-jit', action='store_true', help='the engine of the sideload edition, devices only')
    p.add_argument('--jobs', type=int, default=6)
    p.add_argument('--llvm', type=Path, help='LLVM installation (default: brew --prefix llvm)')
    a = p.parse_args()
    if a.sideload_jit and (a.sdk or ['iphoneos']) != ['iphoneos']:
        sys.exit('build_engine: --sideload-jit is for devices only')
    sdks = ['iphoneos'] if a.sideload_jit else a.sdk or list(SLICES)
    flavour = '-sideload' if a.sideload_jit else ''
    work, packages = a.work.resolve(), a.packages.resolve()
    if ' ' in str(work):
        sys.exit('build_engine: --work must name a folder without spaces in its path')
    if not a.engine.is_dir():
        sys.exit(f'build_engine: no engine source in {a.engine}')
    llvm = a.llvm or Path(subprocess.check_output(['brew', '--prefix', 'llvm'], text=True).strip())
    work.mkdir(parents=True, exist_ok=True)
    source = work / f'src{flavour}'
    if not (a.engine / STAMP).is_file():
        sys.exit(f'build_engine: {a.engine} is not the source tree of the framework ({STAMP} is missing)')
    tree = a.engine.resolve()
    if a.sideload_jit:
        from sideload_jit import sideload_source
        tree = work / 'stage-source'
        shutil.rmtree(tree, ignore_errors=True)
        subprocess.run(['cp', '-cR', str(a.engine.resolve()), str(tree)], check=True)
        sideload_source(tree, sorted((packages / 'oaknut').iterdir())[-1])
    print('{} source files, {} changed'.format(*sync(tree, source)), flush=True)
    if a.sideload_jit:
        shutil.rmtree(tree)
    if ' ' in str(packages):
        sync(packages, work / 'packages')
        packages = work / 'packages'
    cache = source / '.cache/cpm'
    cache.parent.mkdir(exist_ok=True)
    if not cache.is_symlink() or Path(os.readlink(cache)) != packages:
        cache.unlink(missing_ok=True)
        cache.symlink_to(packages)
    shared = work / 'shared'
    shared.mkdir(exist_ok=True)
    metal = ROOT / 'OpenPS2/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal'
    for path in sorted([*metal.glob('NWFrame*'), *metal.glob('NWPacedPresent*'), *metal.glob('NWSystemInterpolation*')]):
        target = shared / path.name
        if not target.is_file() or target.read_bytes() != path.read_bytes():
            shutil.copyfile(path, target)
    frameworks = {}
    for sdk in sdks:
        subprocess.run([sys.executable, str(NX / 'Tools/build_deps.py'), sdk, '--work', str(work), '--archives', str(a.archives),
                        '--jobs', str(a.jobs)], check=True)
        deps, build = work / 'deps' / sdk, work / f'build-{sdk}{flavour}'
        builtins = Path(subprocess.check_output(['xcrun', 'clang', '-print-resource-dir'], text=True).strip()) / 'lib/darwin' / ('libclang_rt.iossim.a' if sdk == 'iphonesimulator' else 'libclang_rt.ios.a')
        prefixes = ' '.join(f'-ffile-prefix-map={old}={new}' for old, new in
                            ((source, 'NXEmuji-Core'), (build, 'build'), (packages, 'packages'), (deps, 'deps'), (shared, 'shared'),
                             (llvm, 'llvm'), (Path(os.path.realpath(llvm)), 'llvm')))
        command = ['cmake', '-S', source, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_SYSTEM_NAME=iOS',
                   f'-DCMAKE_OSX_SYSROOT={sdk}', '-DCMAKE_OSX_DEPLOYMENT_TARGET=18.0', '-DCMAKE_SYSTEM_PROCESSOR=arm64',
                   f'-DCMAKE_C_COMPILER={llvm}/bin/clang', f'-DCMAKE_CXX_COMPILER={llvm}/bin/clang++',
                   *[f'-DCMAKE_{language}_FLAGS=-mcpu=apple-a12 {prefixes}' for language in ('C', 'CXX', 'OBJC', 'OBJCXX')], '-DCMAKE_ASM_FLAGS=-mcpu=apple-a12',
                   '-DBOOST_CONTEXT_ARCHITECTURE=arm64', '-DBOOST_CONTEXT_ABI=aapcs', '-DBOOST_CONTEXT_BINARY_FORMAT=mach-o',
                   '-DBOOST_CONTEXT_ASSEMBLER=gas', f'-DCPM_SOURCE_CACHE={packages}',
                   f'-DCMAKE_FIND_ROOT_PATH={deps}/ffmpeg', f'-DNW_FRAMEGEN_DIR={shared}',
                   *['-D' + (f'{o} {builtins}' if o.startswith('CMAKE_SHARED_LINKER_FLAGS=') else o) for o in OPTIONS]]
        environment = dict(os.environ, PKG_CONFIG_LIBDIR=str(deps / 'ffmpeg/lib/pkgconfig'))
        environment.pop('CPM_SOURCE_CACHE', None)
        run(command, work / f'configure-{sdk}{flavour}.log', env=environment)
        run(['cmake', '--build', build, '--target', 'NXCore', '--parallel', a.jobs], work / f'build-{sdk}{flavour}.log', env=environment)
        frameworks[sdk] = next(build.glob('src/nx_core/NXCore.framework'))
    stage = work / 'stage'
    shutil.rmtree(stage, ignore_errors=True)
    stage.mkdir()
    arguments = []
    for sdk, framework in frameworks.items():
        copy = stage / sdk / 'NXCore.framework'
        shutil.copytree(framework, copy, symlinks=True)
        subprocess.run(['xcrun', 'strip', '-x', str(copy / 'NXCore')], check=True, stderr=subprocess.DEVNULL)
        arguments += ['-framework', str(copy)]
    run(['xcodebuild', '-create-xcframework', *arguments, '-output', stage / 'NXCore.xcframework'], work / 'xcframework.log')
    prepared = json.loads((source / STAMP).read_text())
    out = a.out or ROOT / 'OpenPS2/Vendor/Prebuilt' / ('Switch-Sideload' if a.sideload_jit else 'Switch')
    out.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(out / 'NXCore.xcframework', ignore_errors=True)
    shutil.copytree(stage / 'NXCore.xcframework', out / 'NXCore.xcframework', symlinks=True)
    provenance = {'engine': 'NXCore', 'unencryptedOnly': True, 'jit': a.sideload_jit, 'upstream': json.loads((NX / 'provenance.json').read_text())['upstream'],
                  'source': {key: prepared[key] for key in ('upstream', 'engineSHA256')}, 'script': 'OpenNX/Tools/build_engine.py',
                  'slices': {SLICES[sdk]: {'sha256': sha256(out / 'NXCore.xcframework' / SLICES[sdk] / 'NXCore.framework/NXCore')}
                             for sdk in frameworks}}
    (out / 'PROVENANCE.json').write_text(json.dumps(provenance, indent=2) + '\n')
    shutil.rmtree(stage)
    print(out / 'NXCore.xcframework')


if __name__ == '__main__':
    main()
