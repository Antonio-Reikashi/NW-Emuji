#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Line deletions that turn upstream key-bearing files into the decrypted-only source.

EngineBuild/patches/engine/decrypted-only.strip.json lists, per upstream file, the
line ranges the decrypted-only variant removes, with the SHA-256 of every range
and of the file before and after. The ranges hold the console key tables and the
code that uses them. Deleting them here, before any patch is applied, keeps that
text out of decrypted-only.patch, which then only adds lines to these files.

The step is idempotent: a file that already has the stripped digest is left as
it is, so a source export (which ships the stripped files) prepares the same
tree. Anything else refuses to build.

  store_source_strip.py apply TREE
  store_source_strip.py record TREE PATH FIRST-LAST [FIRST-LAST ...]
"""
import hashlib
import json
import sys
from pathlib import Path

OPENVITA = Path(__file__).resolve().parents[1]
MANIFEST = OPENVITA / 'EngineBuild' / 'patches' / 'engine' / 'decrypted-only.strip.json'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def entries(manifest=MANIFEST):
    return json.loads(Path(manifest).read_text())['files']


def strip_bytes(data, entry):
    """Stripped content of one file, or SystemExit when the input is not the recorded one."""
    have = digest(data)
    if have == entry['stripped']:
        return data
    if have != entry['upstream']:
        raise SystemExit(f"{entry['path']}: unexpected content {have[:12]}; it must be the pinned upstream file "
                         f"({entry['upstream'][:12]}) or its stripped form ({entry['stripped'][:12]})")
    lines = data.splitlines(keepends=True)
    for first, last, expected in sorted(entry['delete'], reverse=True):
        if digest(b''.join(lines[first - 1:last])) != expected:
            raise SystemExit(f"{entry['path']}: lines {first}-{last} differ from the recorded range")
        del lines[first - 1:last]
    result = b''.join(lines)
    if digest(result) != entry['stripped']:
        raise SystemExit(f"{entry['path']}: stripped result does not match the recorded digest")
    return result


def apply(tree, manifest=MANIFEST):
    tree = Path(tree)
    for entry in entries(manifest):
        path = tree / entry['path']
        data = path.read_bytes()
        result = strip_bytes(data, entry)
        if result != data:
            path.write_bytes(result)
    return [entry['path'] for entry in entries(manifest)]


def record(tree, relative, ranges):
    data = (Path(tree) / relative).read_bytes()
    lines = data.splitlines(keepends=True)
    delete = []
    for item in ranges:
        first, _, last = item.partition('-')
        first, last = int(first), int(last or first)
        delete.append([first, last, digest(b''.join(lines[first - 1:last]))])
    entry = {'path': relative, 'upstream': digest(data), 'delete': delete, 'stripped': ''}
    keep = [line for number, line in enumerate(lines, 1)
            if not any(first <= number <= last for first, last, _ in delete)]
    entry['stripped'] = digest(b''.join(keep))
    return entry


def main(argv):
    if len(argv) >= 2 and argv[0] == 'apply':
        for path in apply(argv[1]):
            print('stripped', path)
        return 0
    if len(argv) >= 4 and argv[0] == 'record':
        print(json.dumps(record(argv[1], argv[2], argv[3:]), indent=1))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
