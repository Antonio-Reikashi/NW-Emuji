#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the engine's FFmpeg 8.1 without the H.264, HEVC, AAC and other
patent-pool decoders, and lay it over a copy of the vcpkg installed tree.

H.264 and AAC are decoded by the system decoders (OfficialCodec/System). The
engine still uses FFmpeg for the MP4 demuxer, MP3 and Motion JPEG decoding,
the Motion JPEG encoder, swscale and swresample; nothing else is decoded or
encoded.

The source is the n8.1 archive pinned by the vcpkg port (SHA-512 checked), with
the port's patches applied in its order, configured with the port's options
for the slice plus the component selection below. The vcpkg installed tree
given with --base is copied to --out and its FFmpeg headers, libraries and
pkg-config files are replaced; pass --out to build_engine.py as
--vcpkg-installed.

  build_ffmpeg.py --slice iphonesimulator \\
      --vcpkg-root <vcpkg root> \\
      --base <vcpkg installed tree> \\
      --work /path/without/spaces --out /path/without/spaces/installed-iossim
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

ARCHIVE_SHA512 = ('1dee3967057619dd7f2f78c63de85bb97af16c974bd9225c2336d42c7c8765c04f77490aac36af2daf953bc52c7faa37750a09'
                  '265e133708f6a1709028573834')

DECODERS = ['mp3', 'mp3float', 'mjpeg']
ENCODERS = ['mjpeg']
PARSERS = ['aac', 'mpegaudio', 'mjpeg']
BSFS = ['mjpeg2jpeg']
DEMUXERS = ['mov']

SLICES = {
    'iphonesimulator': {'triplet': 'arm64-ios-simulator', 'target': 'arm64-apple-ios11.0-simulator',
                        'sdk': 'iphonesimulator'},
    'iphoneos': {'triplet': 'arm64-ios-wayfinder', 'target': 'arm64-apple-ios16.7', 'sdk': 'iphoneos'},
}

PORT_OPTIONS = [
    '--enable-pic', '--disable-doc', '--enable-runtime-cpudetect', '--disable-autodetect',
    '--enable-avfoundation', '--enable-coreimage', '--enable-videotoolbox',
    '--disable-ffmpeg', '--disable-ffplay', '--disable-ffprobe', '--enable-avcodec', '--disable-avdevice',
    '--enable-avformat', '--disable-avfilter', '--enable-swresample', '--enable-swscale',
    '--disable-alsa', '--disable-amf', '--disable-libaom', '--disable-libass', '--disable-avisynth',
    '--disable-bzlib', '--disable-libdav1d', '--disable-libfdk-aac', '--disable-libfontconfig',
    '--disable-libharfbuzz', '--disable-libfreetype', '--disable-libfribidi', '--disable-iconv',
    '--disable-libilbc', '--disable-lzma', '--disable-libmp3lame', '--disable-libmodplug', '--disable-cuda',
    '--disable-nvenc', '--disable-nvdec', '--disable-cuvid', '--disable-ffnvcodec', '--disable-opencl',
    '--disable-opengl', '--disable-libopenh264', '--disable-libopenjpeg', '--disable-libopenmpt',
    '--disable-openssl', '--disable-libopus', '--disable-sdl2', '--disable-libsnappy', '--disable-libsoxr',
    '--disable-libspeex', '--disable-libssh', '--disable-libtensorflow', '--disable-libtesseract',
    '--disable-libtheora', '--disable-libvorbis', '--disable-libvpx', '--disable-vulkan', '--disable-libwebp',
    '--disable-libx264', '--disable-libx265', '--disable-libxml2', '--disable-zlib', '--disable-libsrt',
    '--disable-libmfx', '--disable-vaapi', '--disable-libzmq', '--disable-librubberband',
    '--enable-cross-compile', '--enable-optimizations', '--arch=arm64', '--enable-asm', '--disable-x86asm',
]

LIBRARIES = ['libavcodec', 'libavformat', 'libavutil', 'libswresample', 'libswscale']


def log(*parts):
    print('[ffmpeg]', *parts, flush=True)


def run(cmd, **kw):
    log('$', ' '.join(str(c) for c in cmd))
    subprocess.run([str(c) for c in cmd], check=True, **kw)


def sha512(path):
    h = hashlib.sha512()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def port_patches(port):
    text = (port / 'portfile.cmake').read_text()
    block = re.search(r'PATCHES(.*?)\)', text, re.S).group(1)
    return [port / line.split('#')[0].strip() for line in block.splitlines() if line.split('#')[0].strip()]


def find_archive(vcpkg_root, explicit):
    candidates = [explicit] if explicit else list((vcpkg_root.parent / 'downloads').glob('ffmpeg-ffmpeg-n8.1*.tar.gz')) + \
        list((vcpkg_root / 'downloads').glob('ffmpeg-ffmpeg-n8.1*.tar.gz'))
    for path in candidates:
        if path and Path(path).is_file() and sha512(path) == ARCHIVE_SHA512:
            return Path(path)
    raise SystemExit('n8.1 source archive with the pinned SHA-512 not found; pass --archive')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--slice', choices=sorted(SLICES), default='iphonesimulator')
    p.add_argument('--vcpkg-root', type=Path, required=True)
    p.add_argument('--archive', type=Path)
    p.add_argument('--base', type=Path, required=True, help='vcpkg installed tree to copy')
    p.add_argument('--work', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--jobs', type=int, default=4)
    a = p.parse_args()
    info = SLICES[a.slice]
    work = a.work.resolve()
    if ' ' in str(work):
        raise SystemExit('FFmpeg does not build from a path with spaces')
    archive = find_archive(a.vcpkg_root, a.archive)
    src = work / f'src-{a.slice}'
    if src.exists():
        shutil.rmtree(src)
    src.mkdir(parents=True)
    with tarfile.open(archive) as tar:
        tar.extractall(src, filter='data')
    src = next(src.iterdir())
    for patch in port_patches(a.vcpkg_root / 'ports' / 'ffmpeg'):
        run(['git', 'apply', '--ignore-whitespace', '--whitespace=nowarn', '--verbose', patch], cwd=src,
            stdin=subprocess.DEVNULL)

    sysroot = subprocess.check_output(['xcrun', '--sdk', info['sdk'], '--show-sdk-path'], text=True).strip()
    build = work / f'build-{a.slice}'
    prefix = work / f'prefix-{a.slice}'
    for d in (build, prefix):
        if d.exists():
            shutil.rmtree(d)
        d.mkdir(parents=True)
    remap = f'-ffile-prefix-map={src}=ffmpeg-n8.1'
    options = [
        f'--prefix={prefix}', *PORT_OPTIONS,
        '--disable-decoders', *[f'--enable-decoder={d}' for d in DECODERS],
        '--disable-encoders', *[f'--enable-encoder={e}' for e in ENCODERS],
        '--disable-hwaccels',
        '--disable-parsers', *[f'--enable-parser={x}' for x in PARSERS],
        '--disable-bsfs', *[f'--enable-bsf={x}' for x in BSFS],
        '--disable-demuxers', *[f'--enable-demuxer={x}' for x in DEMUXERS],
        '--disable-muxers',
        '--cc=cc', '--cxx=c++', '--nm=nm', '--ar=ar', '--ranlib=ranlib', '--strip=strip',
        f'--extra-cflags=--target={info["target"]} -isysroot{sysroot} {remap}',
        f'--extra-ldflags=--target={info["target"]} -isysroot{sysroot}',
        '--pkg-config=pkg-config', '--pkg-config-flags=--static',
    ]
    run([src / 'configure', *options], cwd=build)
    run(['make', f'-j{a.jobs}'], cwd=build)
    run(['make', 'install'], cwd=build)

    config = (build / 'config.h').read_text() + (build / 'config_components.h').read_text()
    for decoder in ('H264', 'HEVC', 'AAC', 'AAC_FIXED', 'AAC_LATM', 'VVC', 'MPEG4', 'AC3', 'EAC3', 'DCA'):
        if re.search(rf'#define CONFIG_{decoder}_DECODER 1', config):
            raise SystemExit(f'{decoder} decoder still enabled')
    for parser in ('H264', 'HEVC', 'VVC'):
        if re.search(rf'#define CONFIG_{parser}_PARSER 1', config):
            raise SystemExit(f'{parser} parser still enabled')

    triplet = info['triplet']
    out = a.out.resolve()
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(a.base, out, symlinks=True)
    dest = out / triplet
    for lib in LIBRARIES:
        shutil.copy2(prefix / 'lib' / f'{lib}.a', dest / 'lib' / f'{lib}.a')
        shutil.copy2(prefix / 'lib' / 'pkgconfig' / f'{lib}.pc', dest / 'lib' / 'pkgconfig' / f'{lib}.pc')
        shutil.rmtree(dest / 'include' / lib, ignore_errors=True)
        shutil.copytree(prefix / 'include' / lib, dest / 'include' / lib)
    for lib in LIBRARIES:
        pc = dest / 'lib' / 'pkgconfig' / f'{lib}.pc'
        text = pc.read_text().replace(f'prefix={prefix}', 'prefix=${pcfiledir}/../..')
        pc.write_text(text)
    for lib in LIBRARIES:
        debug = dest / 'debug' / 'lib' / f'{lib}.a'
        if debug.parent.is_dir():
            shutil.copy2(prefix / 'lib' / f'{lib}.a', debug)
    (dest / 'share' / 'ffmpeg' / 'BUILD-NOTE.txt').write_text(
        'FFmpeg n8.1 built by OpenVita/Tools/build_ffmpeg.py.\n'
        f'Decoders: {", ".join(DECODERS)}. Encoders: {", ".join(ENCODERS)}. Parsers: {", ".join(PARSERS)}. '
        f'Bitstream filters: {", ".join(BSFS)}. Demuxers: {", ".join(DEMUXERS)}. No muxers or hardware accelerators.\n'
        'H.264 and AAC are decoded by the system decoders.\n')
    log('installed tree', out)


if __name__ == '__main__':
    sys.exit(main())
