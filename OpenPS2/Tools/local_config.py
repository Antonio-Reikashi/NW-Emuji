# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import json, os

FILE = Path.home() / '.config/nwemuji-build/local.json'
KEYS = {'team': ('NW_TEAM_ID', 'teamId', 'Apple development team ID'),
        'device': ('NW_DEVICE_UDID', 'deviceUdid', 'test device UDID')}


def get(name):
    env, key, _ = KEYS[name]
    value = os.environ.get(env, '').strip()
    if value:
        return value
    try:
        return str(json.loads(FILE.read_text()).get(key, '')).strip() or None
    except (OSError, ValueError):
        return None


def require(name, purpose):
    value = get(name)
    if not value:
        env, key, label = KEYS[name]
        raise SystemExit(f'{purpose} needs the {label}: set {env} or "{key}" in {FILE}')
    return value


def overlays():
    value = os.environ.get('NW_BUILD_OVERLAYS', '').strip()
    if value:
        return [Path(v) for v in value.split(':') if v]
    try:
        return [Path(v) for v in json.loads(FILE.read_text()).get('overlays', [])]
    except (OSError, ValueError):
        return []
