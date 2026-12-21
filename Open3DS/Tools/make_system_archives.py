#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the system archives the 3DS engine serves when a title asks for one that is not installed.

  python3 Open3DS/Tools/make_system_archives.py            rebuild Open3DS/SystemArchives/*.romfs
  python3 Open3DS/Tools/make_system_archives.py --check    rebuild into a temporary folder and compare
  python3 Open3DS/Tools/make_system_archives.py --headers DIR   write the C headers the engine compiles

Each archive is the level-3 RomFS image of the title's content, as FileSys::NCCHArchive returns it:

  shared_font.romfs    0004009B00014002  cbf_std.bcfnt.lz: Emuji Sans (Tools/make_emuji_sans.swift), LZ11
  ng_word_list.romfs   000400DB00010302  0.txt .. 16.txt, one UTF-16 pattern list per language, and version.dat
  country_list.romfs   0004009B00010402  <region>/country_LZ.bin and <region>/<country>_LZ.bin, LZ11

The country and state codes, the console regions they belong to and each country's default state come from the
engine's CFG service (src/core/hle/service/cfg/cfg.cpp), so a console configured by the engine always finds its
own entry. Country names: Sources/country-names.tsv (Unicode CLDR, Tools/cldr_country_names.swift). States:
Sources/states.tsv (the prefectures of Japan, ISO 3166-2:JP); other countries have one state named after them.

There is no Mii archive: a title that asks for it gets the same "not found" result as for any title that is not
installed.
"""
from pathlib import Path
import argparse, hashlib, json, re, subprocess, sys, tempfile, unicodedata

OPEN3DS = Path(__file__).resolve().parents[1]
OUT = OPEN3DS / 'SystemArchives'
SOURCES = OUT / 'Sources'
NOTO = OPEN3DS.parent / 'OpenPlayer/Resources/PGFSources/NotoSansJP-Medium.otf'
CFG = OPEN3DS / 'Vendor/Azahar/src/core/hle/service/cfg/cfg.cpp'
FONT_TOOL = OPEN3DS / 'Tools/make_emuji_sans.swift'

ARCHIVES = {
    'shared_font': ('EMUJI_SHARED_FONT_DATA', 'shared_font.romfs'),
    'ng_word_list': ('EMUJI_NG_WORD_LIST_DATA', 'ng_word_list.romfs'),
    'country_list': ('EMUJI_COUNTRY_LIST_DATA', 'country_list.romfs'),
}


def lz11(data):
    assert len(data) < 1 << 24
    out = bytearray([0x11, len(data) & 0xFF, (len(data) >> 8) & 0xFF, (len(data) >> 16) & 0xFF])
    heads = {}
    position, n = 0, len(data)

    def matching(start, at, limit):
        good, probe = 3, 3
        while good < limit:
            probe = min(good * 2, limit)
            if data[start:start + probe] != data[at:at + probe]:
                break
            good = probe
        else:
            return good
        while probe - good > 1:
            middle = (good + probe) // 2
            if data[start:start + middle] == data[at:at + middle]:
                good = middle
            else:
                probe = middle
        return good

    def longest(at):
        best_length, best_distance = 0, 0
        limit = min(n - at, 0x10110)
        for start in reversed(heads.get(data[at:at + 3], ())):
            distance = at - start
            if distance > 0x1000:
                break
            length = matching(start, at, limit)
            if length > best_length:
                best_length, best_distance = length, distance
                if length == limit:
                    break
        return best_length, best_distance

    def remember(at):
        if at + 3 <= n:
            chain = heads.setdefault(data[at:at + 3], [])
            chain.append(at)
            if len(chain) > 48:
                del chain[:16]

    while position < n:
        flags_at = len(out)
        out.append(0)
        for bit in range(8):
            if position >= n:
                break
            length, distance = longest(position) if position + 3 <= n else (0, 0)
            if length >= 3:
                out[flags_at] |= 0x80 >> bit
                d = distance - 1
                if length <= 0x10:
                    out += bytes([((length - 1) << 4) | (d >> 8), d & 0xFF])
                elif length <= 0x110:
                    l = length - 0x11
                    out += bytes([l >> 4, ((l & 0xF) << 4) | (d >> 8), d & 0xFF])
                else:
                    l = length - 0x111
                    out += bytes([0x10 | (l >> 12), (l >> 4) & 0xFF, ((l & 0xF) << 4) | (d >> 8), d & 0xFF])
                for k in range(position, position + length, 1 if length < 64 else 16):
                    remember(k)
                position += length
            else:
                remember(position)
                out.append(data[position])
                position += 1
    while len(out) % 4:
        out.append(0)
    return bytes(out)


def unlz11(data):
    assert data[0] == 0x11
    size = int.from_bytes(data[1:4], 'little')
    out, at = bytearray(), 4
    while len(out) < size:
        flags = data[at]
        at += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if not flags & (0x80 >> bit):
                out.append(data[at])
                at += 1
                continue
            kind = data[at] >> 4
            if kind == 0:
                length = ((data[at] & 0xF) << 4 | data[at + 1] >> 4) + 0x11
                distance = ((data[at + 1] & 0xF) << 8 | data[at + 2]) + 1
                at += 3
            elif kind == 1:
                length = ((data[at] & 0xF) << 12 | data[at + 1] << 4 | data[at + 2] >> 4) + 0x111
                distance = ((data[at + 2] & 0xF) << 8 | data[at + 3]) + 1
                at += 4
            else:
                length = kind + 1
                distance = ((data[at] & 0xF) << 8 | data[at + 1]) + 1
                at += 2
            for _ in range(length):
                out.append(out[-distance])
    return bytes(out[:size])


def name_hash(name, parent):
    value = parent ^ 123456789
    encoded = name.encode('utf-16-le')
    for unit in (int.from_bytes(encoded[i:i + 2], 'little') for i in range(0, len(encoded), 2)):
        value = ((value >> 5) | (value << 27)) & 0xFFFFFFFF
        value ^= unit
    return value


def bucket_count(entries):
    if entries < 3:
        return 3
    if entries < 19:
        return entries | 1
    while any(entries % p == 0 for p in (2, 3, 5, 7, 11, 13, 17)):
        entries += 1
    return entries


def romfs(files):
    """files: {'dir/name': bytes}. Directories and files are listed in name order."""
    tree = {'': {'dirs': [], 'files': []}}
    for path in sorted(files):
        parts = path.split('/')
        for depth in range(1, len(parts)):
            folder, parent = '/'.join(parts[:depth]), '/'.join(parts[:depth - 1])
            if folder not in tree:
                tree[folder] = {'dirs': [], 'files': []}
                tree[parent]['dirs'].append(folder)
        tree['/'.join(parts[:-1])]['files'].append(path)
    order, queue = [], ['']
    while queue:
        folder = queue.pop(0)
        order.append(folder)
        queue += sorted(tree[folder]['dirs'])
    base = lambda p: p.rsplit('/', 1)[-1]
    padded = lambda s: (len(s.encode('utf-16-le')) + 3) & ~3

    dir_offset, at = {}, 0
    for folder in order:
        dir_offset[folder] = at
        at += 0x18 + padded(base(folder) if folder else '')
    file_list = [f for folder in order for f in sorted(tree[folder]['files'])]
    file_offset, at = {}, 0
    for path in file_list:
        file_offset[path] = at
        at += 0x20 + padded(base(path))

    INVALID = 0xFFFFFFFF
    dir_buckets = [INVALID] * bucket_count(len(order))
    dir_table = bytearray()
    for folder in order:
        parent = folder.rsplit('/', 1)[0] if '/' in folder else ''
        siblings = sorted(tree[parent]['dirs']) if folder else []
        following = siblings[siblings.index(folder) + 1] if folder and siblings.index(folder) + 1 < len(siblings) else None
        children = sorted(tree[folder]['dirs'])
        own = sorted(tree[folder]['files'])
        name = base(folder) if folder else ''
        bucket = name_hash(name, dir_offset[parent]) % len(dir_buckets)
        entry = [dir_offset[parent], dir_offset[following] if following is not None else INVALID,
                 dir_offset[children[0]] if children else INVALID, file_offset[own[0]] if own else INVALID,
                 dir_buckets[bucket], len(name.encode('utf-16-le'))]
        dir_buckets[bucket] = dir_offset[folder]
        encoded = name.encode('utf-16-le')
        dir_table += b''.join(v.to_bytes(4, 'little') for v in entry) + encoded + bytes(padded(name) - len(encoded))

    file_buckets = [INVALID] * bucket_count(len(file_list))
    file_table, data, data_at = bytearray(), bytearray(), {}
    for path in file_list:
        data_at[path] = len(data)
        data += files[path]
        data += bytes(-len(data) % 16)
    for path in file_list:
        folder = path.rsplit('/', 1)[0] if '/' in path else ''
        own = sorted(tree[folder]['files'])
        following = own[own.index(path) + 1] if own.index(path) + 1 < len(own) else None
        name = base(path)
        bucket = name_hash(name, dir_offset[folder]) % len(file_buckets)
        encoded = name.encode('utf-16-le')
        file_table += (dir_offset[folder].to_bytes(4, 'little') +
                       (file_offset[following] if following else INVALID).to_bytes(4, 'little') +
                       data_at[path].to_bytes(8, 'little') + len(files[path]).to_bytes(8, 'little') +
                       file_buckets[bucket].to_bytes(4, 'little') + len(encoded).to_bytes(4, 'little') +
                       encoded + bytes(padded(name) - len(encoded)))
        file_buckets[bucket] = file_offset[path]

    header_length = 0x28
    dir_hash_at = header_length
    dir_meta_at = dir_hash_at + 4 * len(dir_buckets)
    file_hash_at = dir_meta_at + len(dir_table)
    file_meta_at = file_hash_at + 4 * len(file_buckets)
    data_offset = (file_meta_at + len(file_table) + 15) & ~15
    header = [header_length, dir_hash_at, 4 * len(dir_buckets), dir_meta_at, len(dir_table),
              file_hash_at, 4 * len(file_buckets), file_meta_at, len(file_table), data_offset]
    image = bytearray(b''.join(v.to_bytes(4, 'little') for v in header))
    image += b''.join(v.to_bytes(4, 'little') for v in dir_buckets) + dir_table
    image += b''.join(v.to_bytes(4, 'little') for v in file_buckets) + file_table
    image += bytes(data_offset - len(image)) + data
    return bytes(image)


def romfs_lookup(image, path):
    """Finds a file the way nn::fs does, through the hash tables. Returns its bytes or None."""
    u32 = lambda at: int.from_bytes(image[at:at + 4], 'little')
    dir_hash, dir_hash_len, dir_meta = u32(4), u32(8), u32(12)
    file_hash, file_hash_len, file_meta, data = u32(20), u32(24), u32(28), u32(36)
    current = 0
    parts = path.split('/')
    for folder in parts[:-1]:
        at = u32(dir_hash + 4 * (name_hash(folder, current) % (dir_hash_len // 4)))
        while at != 0xFFFFFFFF:
            entry = dir_meta + at
            if u32(entry) == current and image[entry + 0x18:entry + 0x18 + u32(entry + 20)].decode('utf-16-le') == folder:
                break
            at = u32(entry + 16)
        if at == 0xFFFFFFFF:
            return None
        current = at
    at = u32(file_hash + 4 * (name_hash(parts[-1], current) % (file_hash_len // 4)))
    while at != 0xFFFFFFFF:
        entry = file_meta + at
        if u32(entry) == current and image[entry + 0x20:entry + 0x20 + u32(entry + 28)].decode('utf-16-le') == parts[-1]:
            offset = int.from_bytes(image[entry + 8:entry + 16], 'little')
            size = int.from_bytes(image[entry + 16:entry + 24], 'little')
            return image[data + offset:data + offset + size]
        at = u32(entry + 24)
    return None


def shared_font(bcfnt):
    assert bcfnt[:4] == b'CFNT' and int.from_bytes(bcfnt[12:16], 'little') == len(bcfnt)
    packed = lz11(bcfnt)
    assert unlz11(packed) == bcfnt
    return romfs({'cbf_std.bcfnt.lz': packed})


NG_LANGUAGES = 17
NG_PATTERN = '^ngword$\n'
NG_VERSION = 18


def ng_word_list():
    files = {f'{n}.txt': '﻿'.encode('utf-16-le') + NG_PATTERN.encode('utf-16-le') for n in range(NG_LANGUAGES)}
    files['version.dat'] = NG_VERSION.to_bytes(4, 'little')
    return romfs(files)


SLOTS = ['ja', 'en', 'fr', 'de', 'it', 'es', 'zh-Hans', 'ko', 'nl', 'pt', 'ru', 'zh-Hant']
NAME_UNITS = 0x40
FOLDERS = [('JP', 'JPN'), ('US', 'USA'), ('EU', 'EUR'), ('CN', 'CHN'), ('KR', 'KOR'), ('TW', 'TWN')]
NAME_FIXES = {
    'CN': ['中国', 'China', 'Chine', 'China', 'Cina', 'China', '中国', '중국', 'China', 'China', 'Китай', '中國'],
    'AN': ['オランダ領アンティル', 'Netherlands Antilles', 'Antilles néerlandaises', 'Niederländische Antillen',
           'Antille Olandesi', 'Antillas Neerlandesas', '荷属安的列斯', '네덜란드령 안틸레스', 'Nederlandse Antillen',
           'Antilhas Holandesas', 'Нидерландские Антильские острова', '荷屬安地列斯'],
}


def cfg_tables():
    """Country code -> ISO code, default state, and the regions of IsValidRegionCountry, from the engine's CFG."""
    source = CFG.read_text()
    strip = lambda block: re.sub(r'//[^\n]*', '', block)
    codes = strip(re.search(r'country_codes = \{\{(.*?)\}\};', source, re.S).group(1))
    tokens = [t.strip() for t in codes.split(',') if t.strip()]
    iso = [re.fullmatch(r'C\("(..)"\)', t).group(1) if t.startswith('C(') else None for t in tokens]
    defaults = [int(t) for t in strip(re.search(r'default_subregion = \{\{(.*?)\}\};', source, re.S).group(1)).split(',')
                if t.strip()]
    assert len(iso) == len(defaults) == 187
    body = re.search(r'bool Module::IsValidRegionCountry\(.*?\n\}', source, re.S).group(0)
    regions, labels = {}, []
    for label, expression in re.findall(r'// (\w+)\n|return (.*?);', body, re.S):
        if label:
            labels.append(label)
            continue
        members = set()
        for low, high in re.findall(r'country_code >= (\d+) && country_code <= (\d+)', expression):
            members |= set(range(int(low), int(high) + 1))
        members |= {int(v) for v in re.findall(r'country_code == (\d+)', expression)}
        for label in labels:
            regions[label] = sorted(c for c in members if iso[c])
        labels = []
    return iso, defaults, regions


def read_tsv(path):
    return [line.split('\t') for line in path.read_text(encoding='utf-8').splitlines() if line and not line.startswith('#')]


def slot_names(names):
    """12 language names (empty = unknown) -> 16 slots, English where a name is missing."""
    english = names[1]
    return [n or english for n in names] + [english] * (16 - len(names))


def encode_names(slots):
    out = bytearray()
    for name in slots:
        units = name.encode('utf-16-le')
        assert len(units) // 2 < NAME_UNITS, name
        out += units + bytes(2 * NAME_UNITS - len(units))
    return bytes(out)


def sort_key(name):
    folded = unicodedata.normalize('NFKD', name).casefold()
    return ''.join(c for c in folded if not unicodedata.combining(c)), name


def ranks(entries, fixed_first=False, order_in_japanese=False):
    """Position of each entry in each language's alphabetical order (the "—" entry, when present, stays first)."""
    table = [[0] * 16 for _ in entries]
    for slot in range(16):
        indices = list(range(1 if fixed_first else 0, len(entries)))
        if not (order_in_japanese and slot == 0):
            indices.sort(key=lambda i: sort_key(entries[i][1][slot]))
        for rank, i in enumerate(([0] if fixed_first else []) + indices):
            table[i][slot] = rank
    return table


def order_tables(order):
    return bytes(4) + b''.join(bytes(r) for r in order) + bytes(4 * ((len(order) + 32) // 32))


def region_file(country, regions, japanese_order):
    """regions: [(state code, 16 names)]. Entry 0 is "no state"."""
    entries = [(0, ['—'] * 16)] + regions
    order = ranks(entries, fixed_first=True, order_in_japanese=japanese_order)
    out = bytearray(len(regions).to_bytes(4, 'little'))
    for (state, names), rank in zip(entries, order):
        out += bytes([0, 0, state, country]) + encode_names(names) + bytes(rank) + bytes(4)
    out += order_tables(order)
    return bytes(out)


def country_file(countries):
    """countries: [(country code, state count, 16 names)]."""
    order = ranks([(c, n) for c, _, n in countries])
    out = bytearray(len(countries).to_bytes(4, 'little'))
    for (country, states, names), rank in zip(countries, order):
        out += bytes([0, 0, 0, country]) + states.to_bytes(4, 'little') + bytes(4) + encode_names(names) + bytes(rank)
        out += bytes(0x20)
    out += order_tables(order)
    return bytes(out)


def country_list():
    iso, defaults, regions = cfg_tables()
    names = {row[0]: row[1:] for row in read_tsv(SOURCES / 'country-names.tsv')}
    names.update(NAME_FIXES)
    named = {}
    for country, state, _, japanese, english in read_tsv(SOURCES / 'states.tsv'):
        kanji = japanese if country == 'JP' else ''
        named.setdefault(country, []).append(
            (int(state), slot_names([japanese, english, '', '', '', '', kanji, '', '', '', '', kanji])))
    files = {}
    for folder, label in FOLDERS:
        listed = []
        for code in regions[label]:
            country_names = slot_names(names[iso[code]])
            if iso[code] in named:
                states = named[iso[code]]
            elif defaults[code]:
                states = [(defaults[code], country_names)]
            else:
                states = []
            files[f'{folder}/{code}_LZ.bin'] = lz11(region_file(code, states, iso[code] == 'JP'))
            listed.append((code, len(states), country_names))
        files[f'{folder}/country_LZ.bin'] = lz11(country_file(listed))
    return romfs(files)


def build_font(work):
    tool, out = Path(work) / 'make_emuji_sans', Path(work) / 'cbf_std.bcfnt'
    subprocess.run(['swiftc', '-O', str(FONT_TOOL), '-o', str(tool)], check=True)
    subprocess.run([str(tool), str(NOTO), str(out)], check=True)
    return out.read_bytes()


def build(destination, font=None):
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        bcfnt = Path(font).read_bytes() if font else build_font(work)
    images = {'shared_font': shared_font(bcfnt), 'ng_word_list': ng_word_list(), 'country_list': country_list()}
    for name, image in images.items():
        (destination / ARCHIVES[name][1]).write_bytes(image)
    assert unlz11(romfs_lookup(images['shared_font'], 'cbf_std.bcfnt.lz')) == bcfnt
    assert romfs_lookup(images['ng_word_list'], '16.txt') and romfs_lookup(images['country_list'], 'JP/1_LZ.bin')
    sources = sorted(p for p in SOURCES.iterdir() if p.is_file()) + [NOTO, NOTO.with_name('NotoSansJP-Bold.otf'), CFG,
                                                                    FONT_TOOL, Path(__file__).resolve()]
    manifest = {
        'archives': {name: {'file': ARCHIVES[name][1], 'bytes': len(image), 'sha256': hashlib.sha256(image).hexdigest()}
                     for name, image in images.items()},
        'cbf_std.bcfnt': {'bytes': len(bcfnt), 'sha256': hashlib.sha256(bcfnt).hexdigest()},
        'sources': {p.relative_to(OPEN3DS.parent).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources},
    }
    (destination / 'archives.json').write_text(json.dumps(manifest, indent=1, ensure_ascii=False) + '\n')
    return images


def write_headers(destination, source=OUT):
    """C headers for src/core/file_sys/archive_ncch.cpp, rewritten only when their content changes."""
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    for name, (symbol, file) in ARCHIVES.items():
        data = (Path(source) / file).read_bytes()
        rows = [', '.join(f'0x{b:02x}' for b in data[i:i + 16]) for i in range(0, len(data), 16)]
        text = (f'// Generated by Open3DS/Tools/make_system_archives.py from SystemArchives/{file}; do not edit.\n'
                f'// sha256 {hashlib.sha256(data).hexdigest()}\n#pragma once\n\n'
                f'const unsigned char {symbol}[] = {{\n  ' + ',\n  '.join(rows) + '\n};\n')
        target = destination / f'emuji_{name}.romfs.h'
        if not target.is_file() or target.read_text() != text:
            target.write_text(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='rebuild into a temporary folder and compare')
    parser.add_argument('--font', help='use this cbf_std.bcfnt instead of running make_emuji_sans.swift')
    parser.add_argument('--headers', metavar='DIR', help='write the C headers for the engine into DIR')
    args = parser.parse_args()
    if args.headers:
        write_headers(args.headers)
        return 0
    if args.check:
        with tempfile.TemporaryDirectory() as folder:
            images = build(Path(folder), args.font)
            stale = [ARCHIVES[n][1] for n, image in images.items() if (OUT / ARCHIVES[n][1]).read_bytes() != image]
        print('\n'.join(f'{name} differs from a fresh build' for name in stale) or 'system archives reproduce')
        return 1 if stale else 0
    images = build(OUT, args.font)
    for name, image in images.items():
        print(f'{ARCHIVES[name][1]}: {len(image)} bytes, sha256 {hashlib.sha256(image).hexdigest()}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
