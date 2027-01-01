#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds NWMetalDriver.framework, the Vulkan driver over Metal of the Nintendo Switch and PS Vita engines, for iPhone.

  metal_driver_build.py [--out DIR] [--work DIR] [--jobs N]
  metal_driver_build.py --check

Source: OpenPS2/MetalDriver, with SPIRV-Cross and the Vulkan headers of OpenPS2/Vendor. Nothing is downloaded. Needs
Xcode with the iOS SDK, CMake and Ninja. Default OUT: OpenPS2/Vendor/Prebuilt/Switch, where CMake/Switch.cmake embeds
the framework in device builds. Next to it, METAL-DRIVER.json records the sources and the binary; --check says whether
the framework in OUT was made from the sources in the tree.
"""
from pathlib import Path
import argparse, hashlib, json, os, shutil, subprocess, sys

P = Path(__file__).resolve().parents[1]
DRIVER = P / 'MetalDriver'
SPIRV, VULKAN = P / 'Vendor/SPIRV-Cross', P / 'Vendor/Vulkan-Headers'
NAME = 'NWMetalDriver.framework'
RECEIPT = 'METAL-DRIVER.json'


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def sources():
    """The files the framework is made from, relative to OpenPS2 (tests and notes of the driver are not among them)."""
    own = [p for p in DRIVER.iterdir() if p.is_file() and (p.name == 'CMakeLists.txt' or p.suffix in ('.mm', '.h', '.inc', '.metal'))]
    cross = [p for p in SPIRV.iterdir() if p.suffix in ('.cpp', '.hpp', '.h')]
    return sorted(p.relative_to(P).as_posix() for p in [*own, *cross, *(VULKAN / 'include').rglob('*.h')])


def digest():
    total = hashlib.sha256()
    for name in sources():
        total.update(name.encode() + b'\0' + hashlib.sha256((P / name).read_bytes()).digest())
    return total.hexdigest()


def problems(out):
    """Why the framework in out is not the one the tree makes; empty when it is."""
    receipt, binary = out / RECEIPT, out / NAME / 'NWMetalDriver'
    if not receipt.is_file() or not binary.is_file():
        return [f'{out} has no {RECEIPT} or no {NAME}']
    recorded, found = json.loads(receipt.read_text()), []
    if recorded['sourceSHA256'] != digest():
        found.append('the sources of the Metal driver changed after the framework was built')
    if recorded['binarySHA256'] != sha256(binary):
        found.append('the framework is not the one the receipt describes')
    return found


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('--out', type=Path, default=P / 'Vendor/Prebuilt/Switch')
    a.add_argument('--work', type=Path, default=Path.home() / 'Library/Caches/NWMetalDriverBuild')
    a.add_argument('--jobs', type=int, default=os.cpu_count())
    a.add_argument('--check', action='store_true')
    a = a.parse_args()
    if a.check:
        found = problems(a.out)
        print('\n'.join(found) or f'PASS {NAME}: made from the sources in the tree')
        return bool(found)
    work = a.work.resolve()
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    subprocess.run(['cmake', '-G', 'Ninja', '-S', DRIVER, '-B', work, '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_SYSTEM_NAME=iOS',
                    '-DCMAKE_OSX_SYSROOT=iphoneos', '-DCMAKE_OSX_ARCHITECTURES=arm64', '-DCMAKE_OSX_DEPLOYMENT_TARGET=18.0',
                    *[f'-DCMAKE_{language}_FLAGS=-mcpu=apple-a12' for language in ('C', 'CXX', 'OBJCXX')],
                    '-DNWVK_SHARED=ON', f'-DNWVK_VULKAN_INCLUDE={VULKAN / "include"}', f'-DNWVK_SPIRV_CROSS={SPIRV}'], check=True)
    subprocess.run(['ninja', '-C', work, '-j', str(a.jobs)], check=True)
    a.out.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(a.out / NAME, ignore_errors=True)
    shutil.copytree(work / NAME, a.out / NAME, symlinks=True)
    pins = {n: json.loads((f / 'provenance.json').read_text()) for n, f in (('SPIRV-Cross', SPIRV), ('Vulkan-Headers', VULKAN))}
    (a.out / RECEIPT).write_text(json.dumps({
        'component': NAME, 'license': 'GPL-3.0-or-later', 'script': 'OpenPS2/Tools/metal_driver_build.py',
        'sources': 'OpenPS2/MetalDriver, OpenPS2/Vendor/SPIRV-Cross, OpenPS2/Vendor/Vulkan-Headers', 'sourceSHA256': digest(),
        'dependencies': {n: {k: d[k] for k in ('source', 'revision', 'tag', 'license')} for n, d in pins.items()},
        'binarySHA256': sha256(a.out / NAME / 'NWMetalDriver')}, indent=2) + '\n')
    shutil.rmtree(work)
    print(a.out / NAME)


if __name__ == '__main__':
    sys.exit(main())
