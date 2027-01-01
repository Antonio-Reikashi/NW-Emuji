#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the MoltenVK linked into the PS Vita engine.

MoltenVK 1.4.1 (Apache-2.0, KhronosGroup/MoltenVK tag v1.4.1) with the changes
in OpenVita/EngineBuild/moltenvk:

  tile-read-input-attachments.patch  subpasses whose input attachment N is
      their own color attachment N read it from tile memory (Metal
      framebuffer fetch) on Apple GPUs, and a by-region barrier between color
      writes and those reads no longer ends the Metal render pass.
      MVK_FRAMEBUFFER_FETCH_INPUTS=0 in the environment restores the stock
      path. The Simulator slice always takes the stock path.
  deployment-targets.patch  iOS 15.0 / macOS 12.0 minimum deployment targets,
      the lowest the current Xcode accepts.
  concurrent-shader-libraries.patch  a pipeline cache no longer compiles
      every stored MSL library when it is created: each library is compiled
      the first time a pipeline uses it, once, under a lock of its own. A
      cache miss converts SPIR-V to MSL outside the cache lock, so pipelines
      created on several threads convert and compile at the same time.

The library is built with MVK_XCODE_26=0, the SDK feature level of the
official 1.4.1 release. The result goes to --out with the layout
build_engine.py expects (include/ and static/MoltenVK.xcframework):

  build_moltenvk.py --work /path/without/spaces --out <folder>
  build_engine.py ... --moltenvk <folder>
"""
import argparse
import shutil
import subprocess
from pathlib import Path

URL = 'https://github.com/KhronosGroup/MoltenVK'
TAG = 'v1.4.1'
COMMIT = 'db445ff2042d9ce348c439ad8451112f354b8d2a'
PATCHES = Path(__file__).resolve().parents[1] / 'EngineBuild' / 'moltenvk'
SERIES = ['deployment-targets.patch', 'tile-read-input-attachments.patch', 'concurrent-shader-libraries.patch']


def run(cmd, cwd=None):
    print('+', ' '.join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], cwd=cwd, check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--work', type=Path, required=True, help='scratch folder (source checkout and build)')
    p.add_argument('--out', type=Path, required=True, help='destination of include/ and static/')
    p.add_argument('--targets', default='ios iossim', help='make targets (default: ios iossim)')
    args = p.parse_args()

    src = args.work.resolve() / 'MoltenVK'
    if not src.exists():
        run(['git', 'clone', '--branch', TAG, '--depth', '1', URL, src])
        head = subprocess.run(['git', 'rev-parse', 'HEAD'], cwd=src, check=True,
                              capture_output=True, text=True).stdout.strip()
        if head != COMMIT:
            raise SystemExit(f'{TAG} resolves to {head}, expected {COMMIT}')
        for name in SERIES:
            run(['git', 'apply', '-p1', PATCHES / name], cwd=src)
    platforms = ['--' + t for t in args.targets.split()]
    run(['./fetchDependencies', *platforms], cwd=src)
    for target in args.targets.split():
        run(['make', target, 'MVK_XCODE_26=0'], cwd=src)

    package = src / 'Package' / 'Release' / 'MoltenVK'
    out = args.out.resolve()
    for part in ('include', 'static'):
        if (out / part).exists():
            shutil.rmtree(out / part)
        shutil.copytree(package / part, out / part, symlinks=True)
    shutil.copy2(src / 'LICENSE', out / 'LICENSE')
    print(out)


if __name__ == '__main__':
    main()
