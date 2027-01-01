#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""The Nintendo Switch variant of the product: one setting (Tools/variant.json) read by the release build and by the source export.

  variant.py show                       print the setting
  variant.py prune-licenses DIR         remove the Switch-only licence texts from an app's Licenses folder (Switch off)
  variant.py strip-strings SRC DST      copy a string catalog without the entries that name the Switch console (Switch off)
"""
from pathlib import Path
import json, re, sys

R = Path(__file__).resolve().parents[1]
SETTING = Path(__file__).resolve().parent / 'variant.json'
TAG = 'no-switch'
SWITCH_PATHS = ('Demos/Switch/', 'Frameworks/NXCore.framework/')


def switch_enabled():
    return json.loads(SETTING.read_text(encoding='utf-8'))['switch'] is True


def is_switch_path(path):
    return path.startswith(SWITCH_PATHS)


def tagged(component):
    return TAG in component.get('absentIn', [])


def resolve(source, switch):
    """Swift source as compiled with or without the Switch engine: keeps one side of each #if NW_NOSWITCH / #else / #endif."""
    out, state = [], None
    for line in source.split('\n'):
        stripped = line.strip()
        if stripped == '#if NW_NOSWITCH':
            state = 'off'
        elif stripped == '#if !NW_NOSWITCH':
            state = 'on'
        elif state and stripped == '#else':
            state = {'off': 'on', 'on': 'off'}[state]
        elif state and stripped == '#endif':
            state = None
        elif state is None or (state == 'on') == switch:
            out.append(line)
    return '\n'.join(out)


def prune(doc):
    """The licence manifest of a build without the Switch engine: tagged components go, Switch paths leave the others."""
    kept = []
    for c in doc['components']:
        if tagged(c):
            continue
        c = dict(c)
        c['where'] = [w for w in c['where'] if not is_switch_path(w)]
        if c.get('markerBinaries'):
            c['markerBinaries'] = [w for w in c['markerBinaries'] if not is_switch_path(w)]
        kept.append(c)
    used = {c['group'] for c in kept}
    groups = [g for g in doc['groups'] if g['id'] != 'nx' or 'nx' in used]
    return dict(doc, components=kept, groups=groups)


def dropped_texts(doc):
    keep = {c['text'] for c in prune(doc)['components'] if c.get('text') and c.get('textRoot') != 'bundle'}
    return sorted({c['text'] for c in doc['components'] if tagged(c) and c.get('text') and c.get('textRoot') != 'bundle'} - keep)


def prune_licenses(folder):
    doc = json.loads((R / 'Resources/Licenses/components.json').read_text(encoding='utf-8'))
    for text in dropped_texts(doc):
        (Path(folder) / text).unlink(missing_ok=True)


def strip_strings(source, target):
    doc = json.loads(Path(source).read_text(encoding='utf-8'))
    named = re.compile(r'Switch|\bNUP\b|\bNRO\b|\bNSO\b')
    doc['strings'] = {k: v for k, v in doc['strings'].items() if not named.search(k)}
    Path(target).parent.mkdir(parents=True, exist_ok=True)
    Path(target).write_text(json.dumps(doc, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


if __name__ == '__main__':
    if sys.argv[1:2] == ['show']:
        print(json.dumps({'switch': switch_enabled()}))
    elif sys.argv[1:2] == ['prune-licenses'] and len(sys.argv) == 3:
        prune_licenses(sys.argv[2])
    elif sys.argv[1:2] == ['strip-strings'] and len(sys.argv) == 4:
        strip_strings(sys.argv[2], sys.argv[3])
    else:
        sys.exit(__doc__)
