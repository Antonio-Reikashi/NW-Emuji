#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
from fontTools import subset
from fontTools.ttLib import TTFont

FONTS = Path(__file__).resolve().parents[1] / 'EngineBuild/fonts'
RANGES = [(0x20, 0x7e), (0xa0, 0x24f), (0x2000, 0x206f), (0x20a0, 0x20bf), (0x2100, 0x22ff), (0x25a0, 0x26ff), (0x3000, 0x303f),
          (0xff00, 0xffef)]
FAMILY = 'Emuji Sans Latin'

options = subset.Options()
options.layout_features = ['*']
options.name_IDs = ['*']
options.notdef_outline = True
options.hinting = True
font = TTFont(FONTS / 'NotoSansJP-Bold.otf')
subsetter = subset.Subsetter(options)
subsetter.populate(unicodes=[c for a, b in RANGES for c in range(a, b + 1)])
subsetter.subset(font)
names = font['name']
for record in names.names:
    if record.nameID in (1, 16):
        record.string = FAMILY
    elif record.nameID in (3, 4):
        record.string = FAMILY + ' Bold'
    elif record.nameID == 6:
        record.string = 'EmujiSansLatin-Bold'
cff = font['CFF '].cff
cff.fontNames = ['EmujiSansLatin-Bold']
top = cff.topDictIndex[0]
for key in ('FullName', 'FamilyName'):
    if hasattr(top, key):
        setattr(top, key, FAMILY + (' Bold' if key == 'FullName' else ''))
font.save(FONTS / 'EmujiSansLatin-Bold.otf')
print(FONTS / 'EmujiSansLatin-Bold.otf', (FONTS / 'EmujiSansLatin-Bold.otf').stat().st_size)
