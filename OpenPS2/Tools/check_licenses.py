#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that the credits agree with what the app ships.

  python3 OpenPS2/Tools/check_licenses.py [--app path/to/Emuji.app] [--android path/to/Android]

Without --app: Resources/Licenses/components.json, its texts/ folder, the credits in Shell/ShellSettings.swift and
their localized strings must agree. With --app, the built bundle is checked too: the manifest and every text are in
<app>/Licenses, every listed file is in the bundle, every listed library is found in its binary (nm/strings marker),
and every top-level item of the bundle is accounted for by the manifest. With --android, every licence text named
by the Android credits (assets/licenses/*.json) must exist. Exit status 1 on any failure.
"""
from pathlib import Path
import argparse, os, fnmatch, hashlib, json, plistlib, re, subprocess, sys

PS2 = Path(__file__).resolve().parents[1]
LICENSES = PS2 / 'Resources/Licenses'
MANIFEST = LICENSES / 'components.json'
CHECKS = Path(__file__).resolve().parent / 'license_checks.json'
ABOUT = PS2 / 'Shell/ShellSettings.swift'
STRINGS = PS2 / 'Vendor/ARMSX2/platforms/ios/assets/resources/Localizable.xcstrings'
LANGUAGES = ['de', 'en', 'es', 'fr', 'it', 'ja', 'ko', 'pt', 'zh-Hans']
ABOUT_STRINGS = ['Testi completi delle licenze', 'Motori di emulazione', 'Componenti nostri', 'Musica']
REQUIRED = ['id', 'name', 'group', 'kind', 'spdx', 'holders', 'url', 'about', 'bundled', 'where', 'variants']

sys.path.insert(0, str(Path(__file__).resolve().parent))
import variant  # noqa: E402

failures, warnings = [], []


def fail(message):
    failures.append(message)


def warn(message):
    warnings.append(message)


def load_manifest():
    doc = json.loads(MANIFEST.read_text(encoding='utf-8'))
    checks = json.loads(CHECKS.read_text(encoding='utf-8'))
    doc['appFiles'] = checks['appFiles']
    for c in doc['components']:
        extra = checks['components'].get(c['id'])
        if extra is None:
            fail(f"{c['id']}: missing from license_checks.json")
            continue
        c.update(extra)
    for cid in set(checks['components']) - {c['id'] for c in doc['components']}:
        fail(f'license_checks.json: {cid} is not in components.json')
    return doc


def check_manifest(doc):
    groups = {g['id'] for g in doc['groups']}
    seen = set()
    for c in doc['components']:
        missing = [k for k in REQUIRED if k not in c]
        if missing:
            fail(f"{c.get('id', '?')}: missing fields {missing}")
            continue
        if c['id'] in seen:
            fail(f"{c['id']}: duplicate id")
        seen.add(c['id'])
        if c['group'] not in groups:
            fail(f"{c['id']}: unknown group {c['group']}")
        if not c['spdx'].strip():
            fail(f"{c['id']}: empty SPDX expression")
        if c.get('marker'):
            try:
                re.compile(c['marker'])
            except re.error as error:
                fail(f"{c['id']}: bad marker {c['marker']!r}: {error}")
        text = c.get('text')
        if c['bundled'] and not text and not c.get('textGap'):
            fail(f"{c['id']}: shipped without a licence text and without a recorded textGap")
        if text and c.get('textRoot') != 'bundle' and not (LICENSES / text).is_file():
            fail(f"{c['id']}: {text} missing from {LICENSES}")
        for source in c.get('textSources', []):
            if not (PS2.parent / source).exists():
                fail(f"{c['id']}: text source {source} no longer exists")
        if c.get('textGap'):
            warn(f"text gap  {c['id']}: {c['textGap']}")
    referenced = {c['text'] for c in doc['components'] if c.get('text') and c.get('textRoot') != 'bundle'}
    for path in sorted((LICENSES / 'texts').glob('*')):
        if 'texts/' + path.name not in referenced:
            fail(f'texts/{path.name} is not referenced by any component')


def swift_rows(source, name):
    """The ShellAboutView.engine(...) rows of one computed property of ShellAboutView."""
    match = re.search(r'private var ' + name + r': \[Component\] \{(.*?)\n    \}\n', source, re.S)
    if not match:
        fail(f'ShellSettings.swift: ShellAboutView.{name} not found')
        return []
    body, rows, call = match.group(1), [], 'ShellAboutView.engine('
    start = body.find(call)
    while start >= 0:
        i, depth, quoted = start + len(call), 1, False
        while i < len(body) and depth:
            ch = body[i]
            if quoted:
                quoted = not (ch == '"' and body[i - 1] != '\\')
            elif ch == '"':
                quoted = True
            elif ch in '()':
                depth += 1 if ch == '(' else -1
            i += 1
        args = body[start + len(call):i - 1]
        rows.append([v.replace('\\"', '"') for v in re.findall(r'"((?:[^"\\]|\\.)*)"', args)])
        start = body.find(call, i)
    return rows


def check_about(doc, switch=True):
    source = variant.resolve(ABOUT.read_text(encoding='utf-8'), switch)
    about = source[source.find('struct ShellAboutView'):]
    if 'ShellAboutView.item(' in about:
        fail('ShellSettings.swift: libraries are listed by hand again (ShellAboutView.item); they must come from '
             'Licenses/components.json')
    if 'ShellLicenseManifest.shippedEntries' not in about:
        fail('ShellSettings.swift: ShellLicenseManifest no longer reads the generated list (Shell/ShellLicenseData.swift)')
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import license_manifest
    generated = license_manifest.TARGET if switch else license_manifest.VARIANT_TARGET
    if not generated.is_file() or generated.read_text(encoding='utf-8') != license_manifest.swift(doc, switch=switch):
        fail(f'{generated.relative_to(PS2)} differs from Resources/Licenses/components.json (Tools/license_manifest.py)')
    if not switch:
        doc = variant.prune(doc)
    for group in ['engines', 'own']:
        rows = swift_rows(about, group) + (swift_rows(about, 'optionalEngines') + swift_rows(about, 'retroEngines') if group == 'engines' else [])
        listed = [c for c in doc['components'] if c['group'] == group]
        if len(rows) != len(listed):
            fail(f'About {group}: {len(rows)} rows in Swift, {len(listed)} in components.json')
        for row, c in zip(rows, listed):
            expected = [c['name'], row[1] if len(row) > 1 else '', c['spdx'], c['holders'], c['url']]
            if row != expected:
                fail(f"About {group}: Swift row {row} differs from components.json {expected}")
    strings = json.loads(STRINGS.read_text(encoding='utf-8'))['strings']
    keys = ABOUT_STRINGS + [g['title'] for g in doc['groups'] if g.get('localized')]
    for key in keys:
        entry = strings.get(key)
        if not entry:
            fail(f'Localizable.xcstrings: "{key}" missing')
            continue
        have = set(entry.get('localizations', {}))
        if set(LANGUAGES) - have:
            fail(f'Localizable.xcstrings: "{key}" lacks {sorted(set(LANGUAGES) - have)}')


def binary_text(path, cache={}):
    if path not in cache:
        named = path
        if os.environ.get('NW_SYMBOLS'):
            uuid = subprocess.run(['dwarfdump', '--uuid', str(path)], capture_output=True, text=True).stdout.split()[1:2]
            copy = Path(os.environ['NW_SYMBOLS'], *uuid, path.name)
            named = copy if uuid and copy.is_file() else path
        nm = subprocess.run(['nm', '-a', str(named)], capture_output=True, text=True, errors='replace').stdout
        strings = subprocess.run(['strings', '-a', str(path)], capture_output=True, text=True, errors='replace').stdout
        demangled = subprocess.run(['c++filt'], input=nm, capture_output=True, text=True, errors='replace').stdout
        cache[path] = (demangled + '\n' + strings, nm.count('\n'))
    return cache[path]


def check_app(doc, app, require_retro=False, switch=True):
    if not (app / 'Info.plist').is_file():
        fail(f'{app}: not an app bundle')
        return
    info = plistlib.loads((app / 'Info.plist').read_bytes())
    decrypted_only = info.get('NWDecryptedOnly') is True
    embedded = {p.stem for p in (app / 'Frameworks').glob('*.framework')}
    print(f'app: {app}\n  decrypted-only: {decrypted_only}; frameworks: {", ".join(sorted(embedded)) or "none"}')

    shipped = app / 'Licenses'
    removed = set() if switch else set(variant.dropped_texts(json.loads(MANIFEST.read_text(encoding='utf-8'))))
    source_files = {p.relative_to(LICENSES).as_posix(): p for p in LICENSES.rglob('*') if p.is_file() and p != MANIFEST and p.relative_to(LICENSES).as_posix() not in removed}
    manifest_digest = hashlib.sha256(MANIFEST.read_bytes()).digest()
    for item in app.rglob('*'):
        if item.is_file() and not item.is_symlink() and item.stat().st_size == MANIFEST.stat().st_size \
                and hashlib.sha256(item.read_bytes()).digest() == manifest_digest:
            fail(f'app: {item.relative_to(app)} ships the licence manifest as a data file')
    app_files = {p.relative_to(shipped).as_posix(): p for p in shipped.rglob('*') if p.is_file()} if shipped.is_dir() else {}
    for rel in sorted(set(source_files) - set(app_files)):
        fail(f'app: Licenses/{rel} missing')
    for rel in sorted(set(app_files) - set(source_files)):
        fail(f'app: Licenses/{rel} is not in Resources/Licenses (stale)')
    for rel in sorted(set(source_files) & set(app_files)):
        if hashlib.sha256(source_files[rel].read_bytes()).digest() != hashlib.sha256(app_files[rel].read_bytes()).digest():
            fail(f'app: Licenses/{rel} differs from Resources/Licenses')

    published = (PS2.parent / 'SOURCE-MANIFEST.json').is_file()
    present, skipped = 0, []
    retro_built = (app / 'dmg_boot.bin').exists() or (app / 'openbios-unbranded.bin').exists()
    if require_retro and not retro_built:
        fail('app: the unified release requires the native retro collection')
    for c in doc['components']:
        if not c['bundled']:
            continue
        if c.get('group') == 'retro' or (c.get('group') == 'engines' and c['id'] in ('sameboy', 'skyemu', 'ares')):
            if not retro_built:
                stray = [w for w in c['where'] if (app / w).exists() and w != info['CFBundleExecutable'] and not w.startswith('Frameworks/')]
                for binary in [b for b in c.get('markerBinaries', []) if (app / b).is_file()]:
                    if c.get('marker') and re.search(c['marker'], binary_text(app / binary)[0]):
                        stray.append(binary)
                if stray:
                    fail(f"{c['id']}: {stray} shipped while the retro collection is not built")
                skipped.append(f"{c['id']} (retro collection not built)")
                continue
        frameworks = c.get('frameworks') or []
        if frameworks and not set(frameworks) & embedded:
            skipped.append(f"{c['id']} (no {'/'.join(frameworks)})")
            continue
        if c.get('textRoot') == 'bundle' and not (app / c['text']).is_file():
            stray = [w for w in c['where'] if (app / w).exists()]
            if stray:
                fail(f"{c['id']}: {stray} shipped without {c['text']}")
            skipped.append(f"{c['id']} (not in this build)")
            continue
        binaries = [b for b in c.get('markerBinaries', []) if (app / b).is_file()]
        if decrypted_only and 'decrypted-only' in c.get('absentIn', []):
            for binary in binaries:
                text, _ = binary_text(app / binary)
                if re.search(c['marker'], text):
                    fail(f"{c['id']}: listed as absent from decrypted-only builds but found in {binary}")
            skipped.append(f"{c['id']} (absent in decrypted-only)")
            continue
        present += 1
        if c.get('text'):
            where = app / c['text'] if c.get('textRoot') == 'bundle' else shipped / c['text']
            if not where.is_file():
                fail(f"{c['id']}: licence text {c['text']} not in the app")
        for path in c['where']:
            if path.startswith('Frameworks/') and path.split('/')[1].removesuffix('.framework') not in embedded:
                continue
            if path.startswith('Demos/') and not (PS2 / 'Resources' / path).is_file():
                skipped.append(f"{c['id']}: {path} (demo package not built)")
                continue
            if path.startswith('Computers/') and published and not (PS2 / 'Resources' / path).is_file():
                skipped.append(f"{c['id']}: {path} (system file not in the published source)")
                continue
            if not (app / path).exists():
                fail(f"{c['id']}: {path} not in the app")
        for binary in binaries:
            text, symbols = binary_text(app / binary)
            if not re.search(c['marker'], text):
                (warn if symbols < 1000 else fail)(
                    f"{c['id']}: marker {c['marker']!r} not found in {binary} (listed but apparently not shipped)")
    print(f'  components shipped by this build: {present}; not in it: {len(skipped)}')
    for item in skipped:
        print('    -', item)

    known = {f for c in doc['components'] for f in c.get('frameworks', [])}
    for framework in sorted(embedded - known):
        fail(f'app: Frameworks/{framework}.framework is not in components.json')

    main_text = binary_text(app / info['CFBundleExecutable']) if (app / info['CFBundleExecutable']).exists() else ''
    retro_ids = {'sameboy', 'skyemu', 'ares'}
    listed = {c['id'].split('-')[0] for c in doc['components']}
    if ('GB_init' in main_text or 'NWCollectionCore' in main_text) and not retro_ids & listed:
        fail('app: the retro collection is compiled in but its cores are not in components.json')

    patterns = [f['pattern'] for f in doc['appFiles']]
    roots = {w.split('/')[0] for c in doc['components'] for w in c['where']}
    for item in sorted(p.name for p in app.iterdir()):
        if item in roots or any(fnmatch.fnmatch(item, p) for p in patterns):
            continue
        fail(f'app: {item} is in the bundle but not in components.json (component or appFiles)')


def check_android(root):
    count = 0
    for manifest in sorted(root.glob('*/src/main/assets/licenses/*.json')):
        assets = manifest.parent.parent
        doc = json.loads(manifest.read_text(encoding='utf-8'))
        for section in ('engines', 'own', 'libraries', 'assets'):
            for entry in doc.get(section, []):
                text = entry.get('text')
                if text:
                    count += 1
                    if not (assets / text).is_file():
                        fail(f'android {manifest.relative_to(root)}: {entry["name"]}: {text} missing')
    print(f'android: {count} licence texts referenced')


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--app', type=Path, help='built Emuji.app to check as well')
    parser.add_argument('--android', type=Path, help='the Android project directory')
    parser.add_argument('--no-switch', action='store_true', help='the build leaves the Nintendo Switch engine out')
    parser.add_argument('--quiet', action='store_true', help='do not print the notes')
    parser.add_argument('--require-retro', action='store_true', help='fail if the unified retro collection is missing')
    args = parser.parse_args()
    if args.require_retro and not args.app:
        parser.error('--require-retro needs --app')
    doc = load_manifest()
    switch = not args.no_switch
    if args.app and (args.app / 'Info.plist').is_file():
        recorded = plistlib.loads((args.app / 'Info.plist').read_bytes()).get('NWSwitch')
        if recorded is False:
            switch = False
        elif recorded is True and args.no_switch:
            fail('app: Info.plist NWSwitch is true but the check was asked for a build without Switch')
    check_manifest(doc)
    check_about(doc, switch)
    if not switch:
        doc = variant.prune(doc)
    print(f"manifest: {len(doc['components'])} components, {len(list((LICENSES / 'texts').glob('*.txt')))} texts")
    if args.app:
        check_app(doc, args.app.resolve(), args.require_retro, switch)
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        if (Path(__file__).resolve().parent / 'private_guard.py').is_file():
            import private_guard
            failures.extend('component that must not be in the app: ' + hit
                            for hit in private_guard.scan_paths([args.app.resolve()]))
    if args.android:
        check_android(args.android.resolve())
    if warnings and not args.quiet:
        print(f'{len(warnings)} notes:')
        for item in warnings:
            print('  ' + item)
    if failures:
        print(f'FAIL ({len(failures)}):')
        for item in failures:
            print('  ' + item)
        return 1
    print('PASS')
    return 0


if __name__ == '__main__':
    sys.exit(main())
