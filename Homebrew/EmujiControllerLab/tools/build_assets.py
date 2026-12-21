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
STYLES = [('H1', 26, 'B'), ('BODY', 20, 'M'), ('SMALL', 16, 'M')]
ASCII = ''.join(chr(c) for c in range(0x20, 0x7F)) + '−←↑→↓·°±×'


def icon():
    S = 1024
    im = Image.new('RGB', (S, S))
    d = ImageDraw.Draw(im)
    for y in range(S):
        k = y / (S - 1)
        d.line([(0, y), (S, y)], fill=(int(18 - 10 * k), int(38 - 26 * k), int(70 - 50 * k)))
    gold = (235, 204, 151)
    ink = (247, 242, 235)
    d.rounded_rectangle([150, 330, 874, 700], radius=180, outline=gold, width=34)
    d.ellipse([140, 560, 420, 840], fill=(10, 18, 34), outline=gold, width=34)
    d.ellipse([604, 560, 884, 840], fill=(10, 18, 34), outline=gold, width=34)
    d.rectangle([300, 520, 724, 640], fill=(10, 18, 34))
    d.ellipse([250, 400, 410, 560], outline=ink, width=26)
    d.ellipse([300, 450, 360, 510], fill=gold)
    for (cx, cy) in [(700, 410), (700, 550), (630, 480), (770, 480)]:
        d.ellipse([cx - 34, cy - 34, cx + 34, cy + 34], fill=ink if (cx, cy) != (770, 480) else gold)
    for i in range(5):
        r = 60 + i * 52
        d.arc([512 - r, 300 - r, 512 + r, 300 + r], 235, 305, fill=gold, width=12)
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

    at = nk.Atlas(4)
    sprites = [('DISC', nk.disc(96)), ('RING', nk.ring(96, 4)), ('GLOW', nk.glow(96))]
    for name, img in sprites:
        at.add(img, nk.sprite_meta(img))
    fonts = {}
    for name, px, wk in (('F_S', 16, 'M'), ('F_M', 22, 'B'), ('F_L', 32, 'B')):
        fonts[name] = nk.add_glyphs(at, ASCII, 'jp', wk, int(round(px * SCALE)))
    at.write(out / 'ui.wga')
    hdr.append('enum { ' + ', '.join(f'SPR_{n}' for n, _ in sprites) + ' };')
    for name, (first, cps) in fonts.items():
        nk.glyph_table(hdr, name, first, cps)
    nk.write_header(Path(a.gen) / 'assets.h', hdr, 'CL_ASSETS_H')
    nk.save_icon(icon(), a.icon)


if __name__ == '__main__':
    main()
