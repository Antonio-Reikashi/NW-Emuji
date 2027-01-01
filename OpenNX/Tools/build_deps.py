#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds FFmpeg, the library NXCore links that its own build does not compile, as static iOS libraries.

  build_deps.py iphonesimulator|iphoneos --work DIR [--archives DIR] [--jobs N]

FFmpeg 8.1 (LGPL-2.1-or-later): libavcodec with the VP8 and VP9 decoders only, libavutil and libswscale. H.264 is
decoded by VideoToolbox; no decoder, parser or filter of a patent-pool format is built, and the configuration is checked
before compiling. The source is the pinned archive below: taken from --archives (default: OpenNX/Vendor/archives) when
present, else downloaded into it; either way the SHA-512 must match. The libraries go to WORK/deps/<sdk>.
"""
from pathlib import Path
import argparse, hashlib, re, shutil, subprocess, sys, tarfile, urllib.request

VENDOR = Path(__file__).resolve().parents[1] / 'Vendor/archives'
ARCHIVES = {
    'ffmpeg': ('ffmpeg-n8.1.tar.gz', 'https://github.com/FFmpeg/FFmpeg/archive/refs/tags/n8.1.tar.gz',
               '1dee3967057619dd7f2f78c63de85bb97af16c974bd9225c2336d42c7c8765c04f77490aac36af2daf953bc52c7faa37750a09'
               '265e133708f6a1709028573834'),
}
MINIMUM = '18.0'
FFMPEG = ['--disable-programs', '--disable-doc', '--disable-debug', '--disable-autodetect', '--disable-everything',
          '--disable-network', '--enable-static', '--disable-shared', '--enable-pic', '--enable-optimizations',
          '--enable-asm', '--disable-x86asm', '--disable-avdevice', '--disable-avformat', '--disable-avfilter',
          '--disable-swresample', '--enable-avcodec', '--enable-avutil', '--enable-swscale', '--enable-decoder=vp8,vp9']
ALLOWED = re.compile(r'CONFIG_VP[89]_(DECODER|PARSER)')


def run(command, cwd, log):
    with open(log, 'a') as handle:
        if subprocess.run([str(c) for c in command], cwd=cwd, stdout=handle, stderr=subprocess.STDOUT).returncode:
            sys.exit(f'build_deps: {command[0]} failed, see {log}')


def source(name, archives, work):
    file, url, digest = ARCHIVES[name]
    archive = archives / file
    if not archive.is_file():
        archives.mkdir(parents=True, exist_ok=True)
        print(f'downloading {url}', flush=True)
        with urllib.request.urlopen(url) as response, open(archive, 'wb') as out:
            shutil.copyfileobj(response, out)
    if hashlib.sha512(archive.read_bytes()).hexdigest() != digest:
        sys.exit(f'build_deps: {archive} does not match its pinned SHA-512')
    folder = work / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    with tarfile.open(archive) as tar:
        tar.extractall(folder, filter='data')
    return next(p for p in folder.iterdir() if p.is_dir())


def build_ffmpeg(tree, prefix, sdk, jobs, log):
    target = f'arm64-apple-ios{MINIMUM}' + ('-simulator' if sdk == 'iphonesimulator' else '')
    sysroot = subprocess.check_output(['xcrun', '-sdk', sdk, '--show-sdk-path'], text=True).strip()
    clang = subprocess.check_output(['xcrun', '-sdk', sdk, '-f', 'clang'], text=True).strip()
    build = tree.parent / 'build'
    build.mkdir()
    flags = f'--target={target} -mcpu=apple-a12 -isysroot {sysroot}'
    run([tree / 'configure', '--prefix=/ffmpeg', '--enable-cross-compile', '--target-os=darwin', '--arch=arm64',
         f'--cc={clang}', f'--sysroot={sysroot}', f'--extra-cflags={flags}', f'--extra-ldflags={flags}', *FFMPEG], build, log)
    config = (build / 'config.h').read_text()
    for licence in ('GPL', 'NONFREE', 'VERSION3'):
        if f'#define CONFIG_{licence} 0' not in config:
            sys.exit(f'build_deps: FFmpeg CONFIG_{licence} is on')
    parts = re.findall(r'^#define (CONFIG_\w+_(?:DECODER|ENCODER|PARSER|HWACCEL|DEMUXER|MUXER|PROTOCOL)) 1',
                       (build / 'config_components.h').read_text(), re.M)
    unexpected = [p for p in parts if not ALLOWED.fullmatch(p)]
    if unexpected:
        sys.exit('build_deps: unexpected FFmpeg components: ' + ', '.join(unexpected))
    run(['make', f'-j{jobs}'], build, log)
    run(['make', 'install', f'DESTDIR={prefix.parent}'], build, log)
    for pc in (prefix / 'lib/pkgconfig').glob('*.pc'):
        pc.write_text(re.sub(r'^prefix=.*$', f'prefix={prefix}', pc.read_text(), flags=re.M)
                      .replace('=/ffmpeg/', '=${prefix}/'))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('sdk', choices=['iphonesimulator', 'iphoneos'])
    p.add_argument('--work', type=Path, required=True)
    p.add_argument('--archives', type=Path, default=VENDOR)
    p.add_argument('--jobs', type=int, default=6)
    a = p.parse_args()
    work = a.work.resolve()
    deps = work / 'deps' / a.sdk
    stamp = deps / 'stamp'
    key = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    if stamp.is_file() and stamp.read_text() == key:
        print(f'{deps} ready')
        return
    shutil.rmtree(deps, ignore_errors=True)
    deps.mkdir(parents=True)
    log = work / f'deps-{a.sdk}.log'
    log.unlink(missing_ok=True)
    temporary = work / f'deps-work-{a.sdk}'
    build_ffmpeg(source('ffmpeg', a.archives.resolve(), temporary), deps / 'ffmpeg', a.sdk, a.jobs, log)
    for library in ('ffmpeg/lib/libavcodec.a', 'ffmpeg/lib/libavutil.a', 'ffmpeg/lib/libswscale.a'):
        if not (deps / library).is_file():
            sys.exit(f'build_deps: {deps / library} was not produced')
    shutil.rmtree(temporary)
    stamp.write_text(key)
    print(f'{deps} ready')


if __name__ == '__main__':
    main()
