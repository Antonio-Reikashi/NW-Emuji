#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""The libraries the PS Vita engine links from vcpkg (FFmpeg, OpenSSL, curl, zlib, Boost): their source archives,
the port recipes and the triplet they were built with, in OpenVita/Vendor/vcpkg for the Corresponding Source export.

  vcpkg_sources.py --collect --vcpkg ROOT --installed DIR --overlay-ports DIR --triplets DIR --downloads DIR
        records what an installed tree was built from: every installed port's recipe (overlay ports first), the
        triplet, the vcpkg revision, and each source archive with its SHA-512 (checked against the recipe)
  vcpkg_sources.py
        checks OpenVita/Vendor/vcpkg/archives against SOURCES.json and downloads any archive that is missing

The archives are those vcpkg itself fetched (vcpkg_from_github); OpenVita/Tools/build_ffmpeg.py builds the engine's
FFmpeg from the same FFmpeg archive and port patches.
"""
from pathlib import Path
import argparse, hashlib, json, re, shutil, subprocess, sys, urllib.request

OUT = Path(__file__).resolve().parents[1] / 'Vendor/vcpkg'


def sha512(path):
    digest = hashlib.sha512()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def collect(a):
    status = (a.installed / 'vcpkg/status').read_text()
    ports = sorted({m for m in re.findall(r'^Package: (\S+)$', status, re.M)})
    triplets = sorted({m for m in re.findall(r'^Architecture: (\S+)$', status, re.M)} - {'arm64-osx'})
    if OUT.exists():
        shutil.rmtree(OUT)
    (OUT / 'ports').mkdir(parents=True)
    (OUT / 'triplets').mkdir()
    (OUT / 'archives').mkdir()
    recipes = {}
    for port in ports:
        source = a.overlay_ports / port if (a.overlay_ports / port).is_dir() else a.vcpkg / 'ports' / port
        shutil.copytree(source, OUT / 'ports' / port)
        recipes[port] = source
    for triplet in triplets:
        shutil.copyfile(a.triplets / (triplet + '.cmake'), OUT / 'triplets' / (triplet + '.cmake'))
    archives = []
    for port, source in recipes.items():
        text = (source / 'portfile.cmake').read_text()
        repo = re.search(r'\bREPO\s+(\S+)', text)
        digest = re.search(r'\bSHA512\s+([0-9a-f]{128})', text)
        if not repo or not digest:
            continue
        prefix = repo.group(1).replace('/', '-') + '-'
        found = [p for p in a.downloads.glob(prefix + '*.tar.gz') if sha512(p) == digest.group(1)]
        if not found:
            sys.exit(f'vcpkg_sources: no archive of {port} with the SHA-512 of its recipe in {a.downloads}')
        archive = found[0]
        shutil.copyfile(archive, OUT / 'archives' / archive.name)
        ref = archive.name[len(prefix):-len('.tar.gz')]
        archives.append({'port': port, 'file': archive.name, 'url': f'https://github.com/{repo.group(1)}/archive/{ref}.tar.gz',
                         'sha512': digest.group(1)})
    revision = subprocess.run(['git', '-C', str(a.vcpkg), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
    (OUT / 'SOURCES.json').write_text(json.dumps({
        'vcpkg': {'url': 'https://github.com/microsoft/vcpkg', 'revision': revision},
        'triplets': triplets, 'ports': ports, 'overlayPorts': sorted(p for p in ports if (a.overlay_ports / p).is_dir()),
        'archives': sorted(archives, key=lambda x: x['file'])}, indent=1) + '\n')
    print(f'{OUT}: {len(ports)} ports, {len(archives)} archives, triplets {", ".join(triplets)}')


def verify():
    manifest = json.loads((OUT / 'SOURCES.json').read_text())
    for item in manifest['archives']:
        path = OUT / 'archives' / item['file']
        if not path.is_file():
            urllib.request.urlretrieve(item['url'], path)
        if sha512(path) != item['sha512']:
            sys.exit(f'vcpkg_sources: {path.name} does not match its SHA-512')
    print(f'{len(manifest["archives"])} archives verified')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--collect', action='store_true')
    for name in ('--vcpkg', '--installed', '--overlay-ports', '--triplets', '--downloads'):
        p.add_argument(name, type=Path)
    a = p.parse_args()
    collect(a) if a.collect else verify()
