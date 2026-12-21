#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import json, sys
from pathlib import Path

R = Path(__file__).resolve().parents[1]
SOURCE = R / 'Resources/Licenses/components.json'
TARGET = R / 'Shell/ShellLicenseData.swift'


def text(value):
    return '"' + value.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"'


def strings(values):
    return '[' + ', '.join(text(v) for v in values) + ']'


def optional(value, render):
    return 'nil' if value is None else render(value)


def swift(doc=None):
    doc = doc or json.loads(SOURCE.read_text(encoding='utf-8'))
    lines = ['// SPDX-License-Identifier: GPL-3.0-or-later', '', 'extension ShellLicenseManifest {',
             '    static let shippedGroups: [Group] = [']
    for g in doc['groups']:
        lines.append(f"        Group(id: {text(g['id'])}, title: {text(g['title'])}, "
                     f"localized: {optional(g.get('localized'), lambda v: 'true' if v else 'false')}, "
                     f"frameworks: {optional(g.get('frameworks'), strings)}),")
    lines += ['    ]', '    static let shippedEntries: [Entry] = [']
    for c in doc['components']:
        lines.append(f"        Entry(id: {text(c['id'])}, name: {text(c['name'])}, group: {text(c['group'])}, "
                     f"spdx: {text(c['spdx'])}, holders: {text(c['holders'])}, url: {text(c['url'])}, "
                     f"about: {'true' if c['about'] else 'false'}, bundled: {'true' if c['bundled'] else 'false'}, "
                     f"where: {strings(c['where'])}, frameworks: {optional(c.get('frameworks'), strings)}, "
                     f"absentIn: {optional(c.get('absentIn'), strings)}, text: {optional(c.get('text'), text)}, "
                     f"textRoot: {optional(c.get('textRoot'), text)}),")
    lines += ['    ]', '}', '']
    return '\n'.join(lines)


def write():
    result = swift()
    if not TARGET.is_file() or TARGET.read_text(encoding='utf-8') != result:
        TARGET.write_text(result, encoding='utf-8')


if __name__ == '__main__':
    if '--check' in sys.argv:
        sys.exit(0 if TARGET.is_file() and TARGET.read_text(encoding='utf-8') == swift() else 1)
    write()
