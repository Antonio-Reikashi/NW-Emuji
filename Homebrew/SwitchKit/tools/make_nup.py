#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import hashlib
import os
import struct
import sys

SUPERBLOCK = 0x80
TOC_HEADER = 0x30
PACKAGE_SIZE = 0x40
DIR_SIZE = 0x18
FILE_SIZE = 0x50
ALIGN = 16
NO_DIR = 0xFFFFFFFF

LANGUAGES = [
    ('AmericanEnglish', 'en-us'), ('BritishEnglish', 'en-gb'), ('Japanese', 'ja'),
    ('French', 'fr'), ('German', 'de'), ('LatinAmericanSpanish', 'es-419'),
    ('Spanish', 'es'), ('Italian', 'it'), ('Dutch', 'nl'), ('CanadianFrench', 'fr-ca'),
    ('Portuguese', 'pt'), ('Russian', 'ru'), ('Korean', 'ko'),
    ('TraditionalChinese', 'zh-hant'), ('SimplifiedChinese', 'zh-hans'),
    ('BrazilianPortuguese', 'pt-br'),
]
FALLBACKS = {'en-us': 'en', 'en-gb': 'en', 'es-419': 'es', 'fr-ca': 'fr', 'pt-br': 'pt',
             'zh-hant': 'zh', 'zh-hans': 'zh'}

NACP_SIZE = 0x4000
NACP_ENTRY = 0x300
NACP_NAME_LEN = 0x200
NACP_PUBLISHER_LEN = 0x100
NACP_LANGUAGE_FLAGS = 0x302C
NACP_DEVICE_SAVE = 0x3090
NACP_DEVICE_JOURNAL = 0x3098

META_NPDM, META_NACP, META_ICON, META_VERSION, META_TITLE, META_PUBLISHER, META_BUILD_ID = range(1, 8)
META_LOCALIZED_TITLES, META_LOCALIZED_ICONS = 9, 10


class Dir:
    def __init__(self, name):
        self.name = name
        self.dirs = {}
        self.files = {}

    def sub(self, name):
        return self.dirs.setdefault(name, Dir(name))

    def add(self, path, data):
        parts = path.split('/')
        node = self
        for part in parts[:-1]:
            node = node.sub(part)
        if parts[-1] in node.dirs or parts[-1] in node.files:
            raise SystemExit('duplicate entry ' + path)
        node.files[parts[-1]] = data


def add_tree(node, root):
    for base, dirs, files in os.walk(root):
        dirs.sort()
        rel = os.path.relpath(base, root)
        target = node
        if rel != '.':
            for part in rel.split(os.sep):
                target = target.sub(part)
        for name in sorted(files):
            if name.startswith('.'):
                continue
            with open(os.path.join(base, name), 'rb') as fh:
                target.files[name] = fh.read()


def align(value):
    return (value + ALIGN - 1) // ALIGN * ALIGN


def tlv(kind, payload):
    return struct.pack('<HHI', kind, 0, len(payload)) + payload


def localized(records):
    out = bytearray()
    for tag, data in records:
        raw = tag.encode()
        out += bytes([len(raw)]) + raw + struct.pack('<I', len(data)) + data
    return bytes(out)


def lookup(titles, tag):
    if tag in titles:
        return titles[tag]
    if tag in FALLBACKS and FALLBACKS[tag] in titles:
        return titles[FALLBACKS[tag]]
    return titles['en']


def build_nacp(raw, titles, publisher, save_size, journal_size):
    nacp = bytearray(raw)
    if len(nacp) != NACP_SIZE:
        raise SystemExit('control.nacp has the wrong size')
    flags = 0
    for index, (_, tag) in enumerate(LANGUAGES):
        name = lookup(titles, tag).encode()
        if len(name) >= NACP_NAME_LEN or len(publisher.encode()) >= NACP_PUBLISHER_LEN:
            raise SystemExit('title or publisher too long')
        entry = index * NACP_ENTRY
        nacp[entry:entry + NACP_ENTRY] = bytes(NACP_ENTRY)
        nacp[entry:entry + len(name)] = name
        pub = publisher.encode()
        nacp[entry + NACP_NAME_LEN:entry + NACP_NAME_LEN + len(pub)] = pub
        flags |= 1 << index
    struct.pack_into('<I', nacp, NACP_LANGUAGE_FLAGS, flags)
    struct.pack_into('<Q', nacp, NACP_DEVICE_SAVE, save_size)
    struct.pack_into('<Q', nacp, NACP_DEVICE_JOURNAL, journal_size)
    return bytes(nacp)


def pack(args):
    with open(args.nacp, 'rb') as fh:
        nacp_raw = fh.read()
    with open(args.icon, 'rb') as fh:
        icon = fh.read()
    with open(os.path.join(args.exefs, 'main'), 'rb') as fh:
        main_nso = fh.read()
    with open(os.path.join(args.exefs, 'main.npdm'), 'rb') as fh:
        npdm = fh.read()

    titles = {}
    for item in args.title:
        tag, _, value = item.partition('=')
        titles[tag.strip().lower()] = value
    if 'en' not in titles:
        raise SystemExit('an en title is required')
    default_title = titles['en']

    nacp = build_nacp(nacp_raw, titles, args.publisher, args.save_size, args.save_journal)

    root = Dir('')
    root.add('control/control.nacp', nacp)
    for lang, _ in LANGUAGES:
        root.add('control/icon_%s.dat' % lang, icon)
    root.add('exefs/main', main_nso)
    root.add('exefs/main.npdm', npdm)
    romfs = root.sub('romfs')
    if args.romfs:
        add_tree(romfs, args.romfs)

    dirs = []
    files = []
    pool = bytearray()
    pool_names = {}

    def name_ref(name):
        raw = name.encode()
        if raw not in pool_names:
            pool_names[raw] = (len(pool), len(raw))
            pool.extend(raw)
        return pool_names[raw]

    def walk(node):
        index = len(dirs)
        entry = {'name': node.name, 'children': []}
        dirs.append(entry)
        for name in sorted(node.dirs, key=lambda n: n.encode()):
            entry['children'].append((name.encode(), 'd', walk(node.dirs[name])))
        for name in sorted(node.files, key=lambda n: n.encode()):
            files.append((name, node.files[name]))
            entry['children'].append((name.encode(), 'f', len(files) - 1))
        entry['children'].sort(key=lambda c: c[0])
        return index

    walk(root)
    dir_count = len(dirs)
    exefs_index = next(c[2] for c in dirs[0]['children'] if c[0] == b'exefs')
    romfs_index = next(c[2] for c in dirs[0]['children'] if c[0] == b'romfs')

    version_text = args.display_version.encode()
    build_id = main_nso[0x40:0x60]
    meta = b''.join([
        tlv(META_NPDM, npdm),
        tlv(META_NACP, nacp),
        tlv(META_ICON, icon),
        tlv(META_VERSION, version_text),
        tlv(META_TITLE, default_title.encode()),
        tlv(META_PUBLISHER, args.publisher.encode()),
        tlv(META_BUILD_ID, build_id),
        tlv(META_LOCALIZED_TITLES, localized([(t, titles[t].encode()) for t in sorted(titles)])),
        tlv(META_LOCALIZED_ICONS, localized([(t, icon) for t in sorted(titles)])),
    ])

    children_flat = []
    dir_records = bytearray()
    for entry in dirs:
        off, length = name_ref(entry['name']) if entry['name'] else (0, 0)
        first = len(children_flat)
        for _, kind, ref in entry['children']:
            children_flat.append(ref if kind == 'd' else dir_count + ref)
        dir_records += struct.pack('<IIIIQ', off, length, first, len(entry['children']), 0)

    extents = {}
    blob = bytearray()
    file_records = bytearray()
    blob_rel = 0
    placements = []
    for name, data in files:
        digest = hashlib.sha256(data).digest()
        off, length = name_ref(name)
        if not data:
            placements.append((off, length, 0, None, 0, digest))
            continue
        if digest not in extents:
            pad = align(blob_rel) - blob_rel
            blob.extend(bytes(pad))
            blob_rel += pad
            extents[digest] = blob_rel
            blob.extend(data)
            blob_rel += len(data)
        placements.append((off, length, len(data), extents[digest], len(data), digest))

    package_count = 1
    toc_size_guess = (TOC_HEADER + package_count * PACKAGE_SIZE + len(dirs) * DIR_SIZE +
                      len(files) * FILE_SIZE + len(children_flat) * 4 + len(pool))
    toc_offset = SUPERBLOCK
    meta_offset = toc_offset + toc_size_guess
    blob_offset = align(meta_offset + len(meta))

    for off, length, size, rel, extent, digest in placements:
        file_records += struct.pack('<IIQQQ', off, length, size,
                                    0 if rel is None else blob_offset + rel, extent)
        file_records += digest + bytes([0]) + bytes(15)
    file_records = bytes(file_records)

    package = struct.pack('<QIIIIBBHIQI', args.title_id, 0, exefs_index, romfs_index,
                          args.version, 0, 0, 0, 0, meta_offset, len(meta)) + bytes(20)
    children_bytes = b''.join(struct.pack('<I', c) for c in children_flat)
    pool_off = TOC_HEADER + len(package) + len(dir_records) + len(file_records) + len(children_bytes)
    toc = (b'TOC\x01' + struct.pack('<IQQQQQ', package_count, len(dirs), len(files), pool_off,
                                    len(pool), 0) +
           package + bytes(dir_records) + file_records + children_bytes + bytes(pool))
    if len(toc) != toc_size_guess:
        raise SystemExit('internal size mismatch')

    uuid = hashlib.sha256(struct.pack('<QIB', args.title_id, args.version, 0)).digest()[:16]
    file_total = blob_offset + len(blob)
    header = bytearray(SUPERBLOCK)
    header[0:4] = b'NUP\x01'
    struct.pack_into('<HHQQ', header, 4, SUPERBLOCK, 1, toc_offset, len(toc))
    header[0x18:0x38] = hashlib.sha256(toc).digest()
    struct.pack_into('<QQII', header, 0x38, blob_offset, file_total, package_count, 0)
    header[0x50:0x60] = uuid

    with open(args.out, 'wb') as out:
        out.write(header)
        out.write(toc)
        out.write(meta)
        out.write(bytes(blob_offset - meta_offset - len(meta)))
        out.write(blob)
    return file_total


def parse_id(text):
    return int(text, 0)


def main(argv):
    ap = argparse.ArgumentParser(description='Pack an NSO program into a NUP container')
    ap.add_argument('--out', required=True)
    ap.add_argument('--title-id', dest='title_id', type=parse_id, required=True)
    ap.add_argument('--version', type=parse_id, default=0)
    ap.add_argument('--display-version', default='1.0.0')
    ap.add_argument('--publisher', default='Nihon-go Wayfinder')
    ap.add_argument('--exefs', required=True)
    ap.add_argument('--romfs')
    ap.add_argument('--nacp', required=True)
    ap.add_argument('--icon', required=True)
    ap.add_argument('--title', action='append', required=True)
    ap.add_argument('--save-size', type=parse_id, default=0x80000)
    ap.add_argument('--save-journal', type=parse_id, default=0x40000)
    size = pack(ap.parse_args(argv))
    print('%d bytes' % size)


if __name__ == '__main__':
    main(sys.argv[1:])
