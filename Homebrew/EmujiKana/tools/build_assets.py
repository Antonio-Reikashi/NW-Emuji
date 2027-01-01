#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import json
import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / 'SwitchKit' / 'tools'))
import nxkassets as nk

SCALE = 1.5
STYLES = [('H1', 28, 'B'), ('BODY', 22, 'M'), ('SMALL', 16, 'M')]
ASCII = ''.join(chr(c) for c in range(0x20, 0x7F)) + '·×→'

ROWS = [
    ('a', 'あいうえお', 'アイウエオ', ['a', 'i', 'u', 'e', 'o']),
    ('k', 'かきくけこ', 'カキクケコ', ['ka', 'ki', 'ku', 'ke', 'ko']),
    ('s', 'さしすせそ', 'サシスセソ', ['sa', 'shi', 'su', 'se', 'so']),
    ('t', 'たちつてと', 'タチツテト', ['ta', 'chi', 'tsu', 'te', 'to']),
    ('n', 'なにぬねの', 'ナニヌネノ', ['na', 'ni', 'nu', 'ne', 'no']),
    ('h', 'はひふへほ', 'ハヒフヘホ', ['ha', 'hi', 'fu', 'he', 'ho']),
    ('m', 'まみむめも', 'マミムメモ', ['ma', 'mi', 'mu', 'me', 'mo']),
    ('y', 'や_ゆ_よ', 'ヤ_ユ_ヨ', ['ya', '', 'yu', '', 'yo']),
    ('r', 'らりるれろ', 'ラリルレロ', ['ra', 'ri', 'ru', 're', 'ro']),
    ('w', 'わ___を', 'ワ___ヲ', ['wa', '', '', '', 'wo']),
    ('N', 'ん____', 'ン____', ['n', '', '', '', '']),
    ('g', 'がぎぐげご', 'ガギグゲゴ', ['ga', 'gi', 'gu', 'ge', 'go']),
    ('z', 'ざじずぜぞ', 'ザジズゼゾ', ['za', 'ji', 'zu', 'ze', 'zo']),
    ('d', 'だぢづでど', 'ダヂヅデド', ['da', 'ji', 'zu', 'de', 'do']),
    ('b', 'ばびぶべぼ', 'バビブベボ', ['ba', 'bi', 'bu', 'be', 'bo']),
    ('p', 'ぱぴぷぺぽ', 'パピプペポ', ['pa', 'pi', 'pu', 'pe', 'po']),
]
BASIC_ROWS = 11


def icon():
    S = 1024
    im = Image.new('RGB', (S, S))
    d = ImageDraw.Draw(im)
    for y in range(S):
        k = y / (S - 1)
        d.line([(0, y), (S, y)], fill=(int(20 - 12 * k), int(40 - 28 * k), int(72 - 52 * k)))
    gold = (235, 204, 151)
    red = (212, 65, 47)
    d.rounded_rectangle([96, 96, 928, 928], radius=150, outline=gold, width=26)
    f = nk.font('jp', 'B', 520)
    d.text((512, 470), 'あ', font=f, fill=(247, 242, 235), anchor='mm')
    d.rounded_rectangle([596, 600, 856, 860], radius=40, fill=red)
    f2 = nk.font('jp', 'B', 200)
    d.text((726, 722), 'ア', font=f2, fill=(255, 244, 236), anchor='mm')
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--icon', required=True)
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    doc = json.loads((ROOT / 'data' / 'strings.json').read_text())
    hdr = [f'#define ASSET_SCALE {SCALE}f']
    nk.build_strings(out, doc['strings'], doc['languages'], STYLES, SCALE, hdr)

    kana = []
    for ri, (_, hira, kata, roma) in enumerate(ROWS):
        for ci in range(5):
            if hira[ci] == '_':
                continue
            kana.append((hira[ci], kata[ci], roma[ci], ri, ci))
    romaji = sorted(set(k[2] for k in kana))

    at = nk.Atlas(1, page=2048)
    huge = [nk.render_text(c, nk.font('jp', 'M', int(round(150 * SCALE))), 'ja') for k in kana for c in (k[0], k[1])]
    for im, meta in huge:
        at.add(im, meta)
    mid_first = len(at.items)
    for k in kana:
        for c in (k[0], k[1]):
            at.add(*nk.render_text(c, nk.font('jp', 'M', int(round(60 * SCALE))), 'ja'))
    cell_first = len(at.items)
    for k in kana:
        for c in (k[0], k[1]):
            at.add(*nk.render_text(c, nk.font('jp', 'M', int(round(34 * SCALE))), 'ja'))
    roma_first = len(at.items)
    for r in romaji:
        at.add(*nk.render_text(r, nk.font('jp', 'B', int(round(96 * SCALE)))))
    title_id = at.add(*nk.render_text('かな', nk.font('jp', 'B', int(round(120 * SCALE))), 'ja'))
    at.write(out / 'kana.wga')

    ui = nk.Atlas(4)
    sprites = [('DISC', nk.disc(96)), ('RING', nk.ring(96, 4)), ('GLOW', nk.glow(96))]
    for name, img in sprites:
        ui.add(img, nk.sprite_meta(img))
    fonts = {}
    for name, px, wk in (('F_S', 16, 'M'), ('F_M', 24, 'B'), ('F_L', 40, 'B')):
        fonts[name] = nk.add_glyphs(ui, ASCII, 'jp', wk, int(round(px * SCALE)))
    ui.write(out / 'ui.wga')

    hdr.append('enum { ' + ', '.join(f'SPR_{n}' for n, _ in sprites) + ' };')
    for name, (first, cps) in fonts.items():
        nk.glyph_table(hdr, name, first, cps)
    hdr.append(f'#define KANA_COUNT {len(kana)}')
    hdr.append(f'#define KANA_BASIC {sum(1 for k in kana if k[3] < BASIC_ROWS)}')
    hdr.append(f'#define ROW_COUNT {len(ROWS)}')
    hdr.append(f'#define ROMAJI_COUNT {len(romaji)}')
    hdr.append('#define KG_HUGE(k, s) ((k) * 2 + (s))')
    hdr.append(f'#define KG_MID(k, s) ({mid_first} + (k) * 2 + (s))')
    hdr.append(f'#define KG_CELL(k, s) ({cell_first} + (k) * 2 + (s))')
    hdr.append(f'#define KG_ROMA(r) ({roma_first} + (r))')
    hdr.append(f'#define KG_TITLE {title_id}')
    hdr.append('typedef struct { unsigned char roma, row, col; const char *text; } KanaInfo;')
    hdr.append('static const KanaInfo KANA[KANA_COUNT] = {')
    for k in kana:
        hdr.append('  {%d, %d, %d, "%s"},' % (romaji.index(k[2]), k[3], k[4], k[2]))
    hdr.append('};')
    nk.write_header(Path(a.gen) / 'assets.h', hdr, 'KANA_ASSETS_H')
    nk.save_icon(icon(), a.icon)


if __name__ == '__main__':
    main()
