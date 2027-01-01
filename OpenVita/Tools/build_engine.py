#!/usr/bin/env python3
"""Build NWOfficialVitaEngine.framework for iOS from the pinned upstream tree.

The source is the upstream revision named in EngineBuild/flags.json, exported
from Vendor/Vita3K (copied as it is when Vendor/Vita3K has no git metadata, as
in a source export), prepared in this order:

  upstream-excluded.json                   upstream files removed first: GPL-2.0-only
                                           code that the iOS engine replaces
  patches/engine/decrypted-only.strip.json hash-checked deletion of the key tables and
                                           the code using them
  patches/engine/ios-engine.patch          iOS host, renderer and loader changes
  patches/engine/replacements.patch        independent replacements for the excluded files
  patches/engine/decrypted-only.patch      unencrypted software only
  patches/fixes/*.patch                    game fixes on top (skip with --no-fixes)
  patches/cpu/series                       interpreter changes on OfficialCPU
  patches/cpu-fixes/*.patch                interpreter fixes on top (skip with --no-fixes)

The engine loads unencrypted software only; --variant decrypted is the only
variant.

cpu-expected.json pins the interpreter tree after patches/cpu/series, before
the interpreter fixes, so --no-fixes still reproduces the recorded build.

Third-party submodules are taken from --deps (one checkout per submodule,
verified against the commit pinned in EngineBuild/submodules.json, which
matches the upstream tree). vcpkg, MoltenVK and the FFmpeg private headers are
binary/host inputs and are passed in as paths. FFmpeg is built without its
H.264/AAC/HEVC decoders by Tools/build_ffmpeg.py (H.264 and AAC decode through
OfficialCodec/System); the iphonesimulator default uses its output, and an
iphoneos tree is made the same way with --slice iphoneos. Host paths are mapped out of
the binary (-ffile-prefix-map, -oso_prefix).

Typical use:
  build_engine.py --slice iphoneos --variant decrypted --install
  build_engine.py --slice iphonesimulator --variant decrypted --install
"""
import argparse
import hashlib
import json
import os
import plistlib
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import store_source_strip  # noqa: E402

OPENVITA = Path(__file__).resolve().parents[1]
NX = OPENVITA.parent
ENGINE_BUILD = OPENVITA / 'EngineBuild'
UPSTREAM = OPENVITA / 'Vendor' / 'Vita3K'
CPU_BASE = OPENVITA / 'OfficialCPU'
EXCLUDED = ENGINE_BUILD / 'upstream-excluded.json'
SUBMODULES = ENGINE_BUILD / 'submodules.json'
PREBUILT = NX / 'OpenPS2' / 'Vendor' / 'Prebuilt'
CACHES = Path.home() / 'Library' / 'Caches'

DEFAULT_HOST = {
    'iphonesimulator': {
        'vcpkg_root': CACHES / 'NWVitaFullPort-20261116' / 'vcpkg',
        'vcpkg_installed': CACHES / 'NWVitaSystemCodec' / 'installed-iossim',
        'vcpkg_triplets': CACHES / 'NWVitaWorker-device' / 'device-cache' / 'triplets',
    },
    'iphoneos': {
        'vcpkg_root': CACHES / 'NWVitaWorker-device' / 'device-cache' / 'vcpkg',
        'vcpkg_installed': CACHES / 'NWVitaSystemCodec' / 'installed-ios',
        'vcpkg_triplets': CACHES / 'NWVitaWorker-device' / 'device-cache' / 'triplets',
    },
}
DEFAULT_DEPS = CACHES / 'NWVitaWorker-device' / 'device-cache' / 'dependencies'
DEFAULT_FFMPEG_PRIVATE = CACHES / 'NWVitaWorker-device' / 'device-cache' / 'codec' / 'include'
MOLTENVK = NX / 'Open3DS' / 'Vendor' / 'MoltenVK-1.4.1' / 'MoltenVK' / 'MoltenVK'

FRAMEWORK = 'NWOfficialVitaEngine.framework'
BUNDLE_ID = 'com.nihongowayfinder.engine.vita.official'

PUBLIC_HEADERS = {
    'NWOfficialApple.h': 'OfficialHost/NWOfficialApple.h',
    'NWOfficialConfig.h': 'OfficialHost/NWOfficialConfig.h',
    'NWOfficialConfigFields.h': 'OfficialHost/NWOfficialConfigFields.h',
    'NWOfficialEnergy.h': 'OfficialHost/NWOfficialEnergy.h',
    'NWOfficialGraphics.h': 'OfficialHost/NWOfficialGraphics.h',
    'NWOfficialThermal.h': 'OfficialHost/NWOfficialThermal.h',
    'NWOfficialTouchSurface.h': 'OfficialHost/NWOfficialTouchSurface.h',
    'NWOfficialVita.h': 'OfficialHost/NWOfficialVita.h',
    'NWOfficialVitaInternal.h': 'OfficialHost/NWOfficialVitaInternal.h',
    'NWVitaMetalView.h': 'OfficialGPU/NWVitaMetalView.h',
}


def log(*parts):
    print('[engine]', *parts, flush=True)
STATE_SERIES = {'8fe4e0e459c9': '3040f258c151', 'f04ffd429a57': '3040f258c151', 'cbde5b31b532': '3040f258c151', '2d8aa26f8899': '3040f258c151', '4a42e526b28c': '3d61e1998c88', '23714f37532f': 'cfe13f09e3c2'}


def run(cmd, **kw):
    log('$', ' '.join(str(c) for c in cmd))
    subprocess.run([str(c) for c in cmd], check=True, **kw)


def out(cmd, **kw):
    return subprocess.check_output([str(c) for c in cmd], text=True, **kw).strip()


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def patch_series(variant, fixes):
    engine = ENGINE_BUILD / 'patches' / 'engine'
    series = [engine / 'ios-engine.patch', engine / 'replacements.patch']
    if variant == 'decrypted':
        series.append(engine / 'decrypted-only.patch')
    if fixes:
        series += sorted((ENGINE_BUILD / 'patches' / 'fixes').glob('*.patch'))
    return series


def cpu_series():
    cpu = ENGINE_BUILD / 'patches' / 'cpu'
    names = [l.strip() for l in (cpu / 'series').read_text().splitlines()]
    return [cpu / n for n in names if n and not n.startswith('#')]


def stamp_of(items):
    h = hashlib.sha256()
    for item in items:
        h.update(str(item).encode())
        if isinstance(item, Path) and item.is_file():
            h.update(sha256(item).encode())
    return h.hexdigest()


def source_filters(variant):
    """Files that select or remove upstream content before the patches."""
    filters = [EXCLUDED]
    if variant == 'decrypted':
        filters.append(store_source_strip.MANIFEST)
    return filters


def submodules(revision):
    pinned = [(item['path'], item['commit']) for item in json.loads(SUBMODULES.read_text())['submodules']]
    if (UPSTREAM / '.git').exists():
        entries = []
        for line in out(['git', '-C', UPSTREAM, 'ls-tree', '-r', revision]).splitlines():
            meta, path = line.split('\t', 1)
            mode, kind, commit = meta.split()
            if kind == 'commit':
                entries.append((path, commit))
        if sorted(entries) != sorted(pinned):
            raise SystemExit(f'{SUBMODULES} does not match the submodules of {revision}')
    return pinned


def prepare_index(git, variant):
    """The source filters for a git index that holds the pinned upstream tree (read-tree), before the
    patches are applied with git apply --cached: excluded files dropped, key ranges stripped."""
    import tempfile
    def run_git(*args, data=None):
        with tempfile.TemporaryDirectory() as empty:
            return subprocess.run([*map(str, git), '--work-tree', empty, *args], input=data, capture_output=True,
                                  check=True).stdout
    listed = run_git('ls-files', '-z', '--', *json.loads(EXCLUDED.read_text())['paths']).split(b'\0')
    names = [name.decode() for name in listed if name]
    if names:
        run_git('update-index', '--force-remove', '--', *names)
    if variant == 'decrypted':
        for entry in store_source_strip.entries():
            stripped = store_source_strip.strip_bytes(run_git('show', ':' + entry['path']), entry)
            blob = run_git('hash-object', '-w', '--stdin', data=stripped).decode().strip()
            run_git('update-index', '--cacheinfo', f"100644,{blob},{entry['path']}")


def copy_upstream(revision, dest):
    if (UPSTREAM / '.git').exists():
        archive = subprocess.Popen(['git', '-C', str(UPSTREAM), 'archive', '--format=tar', revision], stdout=subprocess.PIPE)
        subprocess.run(['tar', 'xf', '-', '-C', str(dest)], stdin=archive.stdout, check=True)
        if archive.wait() != 0:
            raise SystemExit('git archive failed')
        return
    log('no git metadata in', UPSTREAM, '- copying the tree as the pinned revision')
    shutil.copytree(UPSTREAM, dest, dirs_exist_ok=True, symlinks=True)


def remove_excluded(dest):
    for relative in json.loads(EXCLUDED.read_text())['paths']:
        path = dest / relative
        if path.is_dir() and not path.is_symlink():
            shutil.rmtree(path)
        elif path.exists() or path.is_symlink():
            path.unlink()


def prepare_source(work, revision, variant, fixes, deps):
    dest = work / f'src-{variant}'
    series = patch_series(variant, fixes)
    stamp = stamp_of([revision, *source_filters(variant), *series])
    stamp_file = work / f'src-{variant}.stamp'
    if dest.is_dir() and stamp_file.is_file() and stamp_file.read_text() == stamp:
        log('source up to date:', dest)
        return dest
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    copy_upstream(revision, dest)
    present = []
    for path, commit in submodules(revision):
        checkout = deps / Path(path).name
        if (checkout / '.git').exists():
            have = out(['git', '-C', checkout, 'rev-parse', 'HEAD'])
            if have != commit:
                raise SystemExit(f'{checkout} is at {have}, upstream expects {commit}')
        elif checkout.is_dir():
            log('no git metadata in', checkout, '- assuming the pinned commit', commit[:12])
        elif not (UPSTREAM / '.git').exists():
            log('not in this source release, as the build does not read it:', path)
            continue
        else:
            raise SystemExit(f'missing submodule checkout {checkout} ({path} at {commit})')
        link = dest / path
        if link.is_symlink():
            link.unlink()
        elif link.exists():
            shutil.rmtree(link)
        link.symlink_to(checkout)
        present.append(path)
    if not (dest / '.gitmodules').exists():
        (dest / '.gitmodules').write_text(''.join(f'[submodule "{p}"]\n\tpath = {p}\n' for p in present))
    if variant == 'decrypted':
        for relative in store_source_strip.apply(dest):
            log('stripped', relative)
    remove_excluded(dest)
    for patch in series:
        run(['git', 'apply', '--whitespace=nowarn', '-p1', patch], cwd=dest)
    (dest / '.nw-official-source-pin').write_text(revision + '\n')
    stamp_file.write_text(stamp)
    return dest


def prepare_cpu(work, fixes):
    dest = work / 'cpu'
    series = cpu_series()
    cpu_fixes = sorted((ENGINE_BUILD / 'patches' / 'cpu-fixes').glob('*.patch')) if fixes else []
    stamp = stamp_of([*(sorted(p for p in (CPU_BASE / 'src').rglob('*') if p.is_file())),
                      *(sorted(p for p in (CPU_BASE / 'include').rglob('*') if p.is_file())), *series, *cpu_fixes])
    stamp_file = work / 'cpu.stamp'
    if dest.is_dir() and stamp_file.is_file() and stamp_file.read_text() == stamp:
        log('cpu source up to date:', dest)
        return dest
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    for sub in ('include', 'src'):
        shutil.copytree(CPU_BASE / sub, dest / sub)
    for patch in series:
        run(['git', 'apply', '--whitespace=nowarn', '-p1', patch], cwd=dest)
    expected = ENGINE_BUILD / 'cpu-expected.json'
    if expected.is_file():
        bad = [rel for rel, digest in json.loads(expected.read_text()).items()
               if not (dest / rel).is_file() or sha256(dest / rel) != digest]
        if bad:
            raise SystemExit('cpu tree does not match cpu-expected.json: ' + ', '.join(bad))
    for patch in cpu_fixes:
        run(['git', 'apply', '--whitespace=nowarn', '-p1', patch], cwd=dest)
    stamp_file.write_text(stamp)
    return dest


def cmake_flags(args, cpu):
    """Return the effective CMake definitions and the host paths substituted into them."""
    doc = json.loads((ENGINE_BUILD / 'flags.json').read_text())
    host = DEFAULT_HOST[args.slice]
    values = {
        'OPENVITA': str(OPENVITA),
        'CPU_SOURCE': str(cpu),
        'MOLTENVK': str(args.moltenvk),
        'FFMPEG_PRIVATE_INCLUDE': str(args.ffmpeg_private),
        'VCPKG_ROOT': str(args.vcpkg_root or host['vcpkg_root']),
        'VCPKG_INSTALLED': str(args.vcpkg_installed or host['vcpkg_installed']),
        'VCPKG_TRIPLETS': str(args.vcpkg_triplets or host['vcpkg_triplets']),
        'WORK': str(args.work.resolve()),
        'DEPS': str(args.deps),
    }
    flags = dict(doc['flags'][args.slice])
    decrypted_only = args.variant == 'decrypted'
    flags['NWVITA_DECRYPTED_ONLY'] = 'ON' if decrypted_only else 'OFF'
    if decrypted_only and not args.no_fixes:
        flags['NWVITA_EXPERIMENTAL_FIRMWARE_HLE'] = 'ON'
        flags['NWVITA_EXPERIMENTAL_OFFLINE_HTTP_SSL'] = 'ON'

    effective = {}
    for key, value in flags.items():
        for name, sub in values.items():
            value = value.replace('${' + name + '}', sub)
        effective[key] = value
    work = values['WORK']
    prefixes = [(work, 'nwvita'), (OPENVITA, 'OpenVita'), (args.deps, 'deps'), (args.ffmpeg_private, 'ffmpeg-private'),
                (Path(values['VCPKG_INSTALLED']), 'vcpkg-installed'), (Path(values['VCPKG_ROOT']), 'vcpkg'),
                (args.moltenvk, 'MoltenVK')]
    def quoted(flag):
        return f'"{flag}"' if ' ' in flag else flag
    remap = ' '.join(quoted(f'-ffile-prefix-map={path}={name}') for path, name in prefixes)
    for key in ('CMAKE_C_FLAGS', 'CMAKE_CXX_FLAGS', 'CMAKE_OBJC_FLAGS', 'CMAKE_OBJCXX_FLAGS'):
        effective[key] = (effective.get(key, '') + ' ' + remap).strip()
    effective['CMAKE_SHARED_LINKER_FLAGS'] = (effective.get('CMAKE_SHARED_LINKER_FLAGS', '') + ' '
                                              + quoted(f'-Wl,-oso_prefix,{work}/')).strip()
    series = [*patch_series(args.variant, not args.no_fixes), *cpu_series(),
              *(sorted((ENGINE_BUILD / 'patches' / 'cpu-fixes').glob('*.patch')) if not args.no_fixes else [])]
    digest = hashlib.sha256(doc['upstream']['revision'].encode())
    for patch in series:
        digest.update(str(patch.relative_to(ENGINE_BUILD)).encode())
        digest.update(sha256(patch).encode())
    effective['NWVITA_STATE_SERIES'] = STATE_SERIES.get(digest.hexdigest()[:12], digest.hexdigest()[:12])
    for define in args.define:
        key, _, value = define.partition('=')
        effective[key] = value
    return effective, values


def configure(args, src, cpu, build):
    flags, _ = cmake_flags(args, cpu)
    build.mkdir(parents=True, exist_ok=True)
    run(['cmake', '-G', 'Ninja', '-S', src, '-B', build, *[f'-D{k}={v}' for k, v in flags.items()]])


def install(args, build, record):
    product = build / 'vita3k' / FRAMEWORK
    root = PREBUILT / ('Vita-DecryptedOnly' if args.variant == 'decrypted' else 'Vita')
    target = root / args.slice / FRAMEWORK
    if not target.is_dir():
        shutil.copytree(product, target)
    source_tree = args.work.resolve() / f'src-{args.variant}'
    (root / 'include').mkdir(exist_ok=True)
    (root / 'Resources' / 'fonts').mkdir(parents=True, exist_ok=True)
    for name in ('data', 'icons'):
        if not (root / 'Resources' / name).is_dir():
            shutil.copytree(source_tree / ('data' if name == 'data' else 'vita3k/icons'), root / 'Resources' / name)
    if not (root / 'Resources' / 'COPYING.txt').is_file():
        shutil.copy2(source_tree / 'COPYING.txt', root / 'Resources' / 'COPYING.txt')
    for font in sorted((ENGINE_BUILD / 'fonts').glob('NotoSansJP-*.otf')):
        if not (root / 'Resources' / 'fonts' / font.name).is_file():
            shutil.copy2(font, root / 'Resources' / 'fonts' / font.name)
    if not (root / 'PROVENANCE.json').is_file():
        (root / 'PROVENANCE.json').write_text('{}\n')
    binary = target / 'NWOfficialVitaEngine'
    shutil.copy2(product / 'NWOfficialVitaEngine', binary)
    os.chmod(binary, 0o755)
    signature = target / '_CodeSignature'
    if signature.exists():
        shutil.rmtree(signature)
    if args.slice == 'iphonesimulator':
        run(['codesign', '--force', '--sign', '-', '--identifier', BUNDLE_ID, '--timestamp=none', target])
    for name, rel in PUBLIC_HEADERS.items():
        source = OPENVITA / rel
        variant_header = ENGINE_BUILD / 'headers' / args.variant / name
        if variant_header.is_file():
            source = variant_header
        shutil.copy2(source, root / 'include' / name)
    fonts = root / 'Resources' / 'fonts'
    for old in fonts.glob('*.otf'):
        old.unlink()
    for name in ('NotoSansJP-Regular.otf', 'EmujiSansLatin-Bold.otf'):
        shutil.copy2(ENGINE_BUILD / 'fonts' / name, fonts / name)
    shutil.copy2(ENGINE_BUILD / 'fonts' / 'NOTICE.txt', fonts / 'NOTICE.txt')
    shutil.copy2(ENGINE_BUILD / 'fonts' / 'OFL-NotoSansJP.txt', fonts / 'OFL.txt')
    shutil.copy2(ENGINE_BUILD / 'fonts' / 'OFL-NotoSansKR.txt', fonts / 'OFL-NotoSansKR.txt')
    source = args.work.resolve() / f'src-{args.variant}' / 'vita3k' / 'shaders-builtin'
    shutil.copytree(source, root / 'Resources' / 'shaders-builtin', dirs_exist_ok=True)
    shutil.rmtree(root / 'Resources' / 'shaders-builtin' / 'overlay', ignore_errors=True)
    shutil.rmtree(root / 'Resources' / 'shaders-builtin' / 'opengl', ignore_errors=True)
    uuid = out(['dwarfdump', '--uuid', binary]).split()[1]
    update_provenance(root, args.slice, dict(record, uuid=uuid))
    log('installed', target, 'uuid', uuid)


def build_record(args, revision, cpu):
    """What went into one slice: patch series in order, with hashes, and the effective CMake flags."""
    flags, values = cmake_flags(args, cpu)
    substitutions = sorted(((sub, '${' + name + '}') for name, sub in values.items() if sub), key=lambda s: -len(s[0]))
    home = str(Path.home())
    def portable(value):
        for sub, name in substitutions:
            value = value.replace(sub, name)
        return value.replace(home, '~')
    def listed(patches):
        return [{'patch': str(p.relative_to(OPENVITA)), 'sha256': sha256(p)} for p in patches]
    cpu_fixes = sorted((ENGINE_BUILD / 'patches' / 'cpu-fixes').glob('*.patch')) if not args.no_fixes else []
    return {
        'upstreamRevision': revision,
        'variant': args.variant,
        'fixes': not args.no_fixes,
        'sourceFilters': [{'file': str(f.relative_to(OPENVITA)), 'sha256': sha256(f)} for f in source_filters(args.variant)],
        'engineSeries': listed(patch_series(args.variant, not args.no_fixes)),
        'cpuSeries': listed([*cpu_series(), *cpu_fixes]),
        'cmake': {key: portable(value) for key, value in flags.items()},
        'moltenvk': ('official 1.4.1 (Open3DS/Vendor/MoltenVK-1.4.1)' if args.moltenvk.resolve() == MOLTENVK.resolve()
                     else '1.4.1 with ' + ', '.join(f'{p.name} {sha256(p)}' for p in sorted((ENGINE_BUILD / 'moltenvk').glob('*.patch')))
                     + ' (OpenVita/Tools/build_moltenvk.py)'),
    }


def describe(slices, uuids, decrypted_only):
    """Round and composition, generated from the slice records."""
    def series_key(record):
        return json.dumps([record['engineSeries'], record['cpuSeries'], record['cmake'].get('NWVITA_EXPERIMENTAL_FIRMWARE_HLE')])
    records = list(slices.values())
    first = records[0]
    fixes = [Path(e['patch']).name for e in first['engineSeries'] if '/fixes/' in e['patch']]
    last = fixes[-1].split('-', 1)[0] if fixes else 'none'
    engine = [Path(e['patch']).stem for e in first['engineSeries'] if '/engine/' in e['patch']]
    defines = {k: first['cmake'][k] for k in ('NWVITA_DECRYPTED_ONLY', 'NWVITA_EXPERIMENTAL_FIRMWARE_HLE',
                                              'NWVITA_EXPERIMENTAL_OFFLINE_HTTP_SSL') if k in first['cmake']}
    uniform = all(series_key(r) == series_key(first) for r in records) and set(uuids) <= set(slices)
    round_name = ('decrypted' if decrypted_only else 'normal') + '-fixes-' + last
    if not uniform:
        round_name += '-mixed-slices'
    composition = (f"Upstream Vita3K {first['upstreamRevision'][:12]} with {', '.join(engine)}, "
                   f"{len(fixes)} fix patches" + (f" ({fixes[0].split('-', 1)[0]} to {last})" if fixes else '')
                   + f" and {len(first['cpuSeries'])} interpreter patches; "
                   + ', '.join(f'{k}={v}' for k, v in defines.items())
                   + ('.' if uniform else '. The slices differ or one has no build record; see slices.'))
    return round_name, composition, defines


SUPERSEDED = ('round', 'composition', 'cpuPatches', 'roundIntegrationPatch', 'sourcePatch', 'flags',
              'dialogLanguagePatches', 'noJITSymbols', 'buildDefines')


def update_provenance(root, slice_name, record):
    path = root / 'PROVENANCE.json'
    doc = json.loads(path.read_text())
    for key in SUPERSEDED:
        doc.pop(key, None)
    doc.setdefault('uuids', {})[slice_name] = record['uuid']
    slices = doc.setdefault('slices', {})
    slices[slice_name] = record
    decrypted_only = record['variant'] == 'decrypted'
    doc['decryptedOnly'] = decrypted_only
    doc['upstreamRevision'] = record['upstreamRevision']
    doc['round'], doc['composition'], doc['buildDefines'] = describe(slices, doc['uuids'], decrypted_only)
    doc['deviceUnsigned'] = True
    doc['simulatorAdhocSigned'] = True
    hashes = {}
    for f in sorted(root.rglob('*')):
        if f.is_file() and f.name != 'PROVENANCE.json' and f.name != '.DS_Store':
            hashes[str(f.relative_to(root))] = sha256(f)
    doc['sha256'] = hashes
    doc['engineBuild'] = {
        'script': 'OpenVita/Tools/build_engine.py',
        'flags': 'OpenVita/EngineBuild/flags.json',
    }
    path.write_text(json.dumps(doc, indent=2, ensure_ascii=False) + '\n')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--slice', choices=['iphonesimulator', 'iphoneos'], default='iphonesimulator')
    p.add_argument('--variant', choices=['decrypted'], default='decrypted')
    p.add_argument('--work', type=Path, default=Path(os.environ.get('NWVITA_ENGINE_WORK', CACHES / 'NWVitaEngineBuild')))
    p.add_argument('--deps', type=Path, default=DEFAULT_DEPS, help='one checkout per upstream submodule')
    p.add_argument('--ffmpeg-private', type=Path, default=DEFAULT_FFMPEG_PRIVATE, help='FFmpeg private headers (libavcodec)')
    p.add_argument('--vcpkg-root', type=Path)
    p.add_argument('--vcpkg-installed', type=Path)
    p.add_argument('--vcpkg-triplets', type=Path)
    p.add_argument('--moltenvk', type=Path, default=MOLTENVK,
                   help='MoltenVK package folder (include/ and static/MoltenVK.xcframework) made by build_moltenvk.py; '
                        'required for iphoneos, where overlapping programmable blending needs its patches')
    p.add_argument('--define', action='append', default=[], help='extra CMake definition, NAME=VALUE')
    p.add_argument('--no-fixes', action='store_true', help='build without patches/fixes (parity with the recorded build)')
    p.add_argument('--jobs', type=int, default=4)
    p.add_argument('--prepare-only', action='store_true')
    p.add_argument('--sideload-jit', action='store_true', help='sideload edition: recompiler through the shared pool, --install puts it in Vendor/Prebuilt/Vita-Sideload')
    p.add_argument('--install', action='store_true', help='copy the framework and headers into OpenPS2/Vendor/Prebuilt and refresh PROVENANCE.json')
    args = p.parse_args()

    if args.slice == 'iphoneos':
        library = args.moltenvk / 'static' / 'MoltenVK.xcframework' / 'ios-arm64' / 'libMoltenVK.a'
        if not library.is_file() or b'MVK_FRAMEBUFFER_FETCH_INPUTS' not in library.read_bytes():
            raise SystemExit(f'{library} lacks tile-read-input-attachments.patch: build it with '
                             'OpenVita/Tools/build_moltenvk.py and pass its folder with --moltenvk')
    doc = json.loads((ENGINE_BUILD / 'flags.json').read_text())
    revision = doc['upstream']['revision']
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    src = prepare_source(work, revision, args.variant, not args.no_fixes, args.deps)
    cpu = prepare_cpu(work, not args.no_fixes)
    suffix = ''
    if args.sideload_jit:
        import sideload_jit
        suffix = '-sideload'
        src = sideload_jit.sideload_source(src, work / f'src-{args.variant}{suffix}')
        args.define += ['NW_SIDELOAD_JIT=ON', f'NWVITA_RECOMPILER_SOURCE={sideload_jit.sideload_recompiler(work)}']
    if args.prepare_only:
        return
    build = work / f'build-{args.slice}-{args.variant}{suffix}'
    configure(args, src, cpu, build)
    run(['cmake', '--build', build, '--target', doc['target'], '--', f'-j{args.jobs}'])
    product = build / 'vita3k' / FRAMEWORK / 'NWOfficialVitaEngine'
    log('built', product, sha256(product))
    if args.install and args.sideload_jit:
        target = PREBUILT / 'Vita-Sideload' / args.slice / FRAMEWORK
        shutil.rmtree(target, ignore_errors=True)
        shutil.copytree(build / 'vita3k' / FRAMEWORK, target)
        log('installed', target)
    elif args.install:
        install(args, build, build_record(args, revision, cpu))


if __name__ == '__main__':
    sys.exit(main())
