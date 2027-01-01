#!/usr/bin/env python3
# Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. All art is generated here.
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageFilter
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'livearea'
FONT_B = str(ROOT / 'assets/fonts/WG-jp-B.otf')
FONT_M = str(ROOT / 'assets/fonts/WG-jp-M.otf')


def tinted(sprite, rgb):
    a = np.asarray(sprite, np.float32)
    a[..., :3] *= np.array(rgb, np.float32) / 255.0
    return Image.fromarray(a.clip(0, 255).astype(np.uint8), 'RGBA')


def flower(size, shape, rgb):
    f = tinted(art.spr_flower(size, shape), rgb)
    c = art.spr_center(int(size * 0.3))
    f.alpha_composite(c, ((size - c.width) // 2, (size - c.height) // 2))
    return f


def glow(size, rgb, alpha):
    g = art.spr_glow(size)
    a = np.asarray(g, np.float32)
    a[..., :3] = rgb
    a[..., 3] *= alpha
    return Image.fromarray(a.astype(np.uint8), 'RGBA')


def paste_c(dst, src, cx, cy):
    dst.alpha_composite(src, (int(cx - src.width / 2), int(cy - src.height / 2)))


def text_c(im, xy, s, font, fill, anchor='mm', shadow=True):
    d = ImageDraw.Draw(im)
    if shadow:
        sh = Image.new('RGBA', im.size, (0, 0, 0, 0))
        ImageDraw.Draw(sh).text((xy[0], xy[1] + 2), s, font=font, fill=(0, 0, 0, 150), anchor=anchor)
        im.alpha_composite(sh.filter(ImageFilter.GaussianBlur(3)))
    d.text(xy, s, font=font, fill=fill, anchor=anchor)


def indexed(im):
    return im.convert('RGB').quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)


def main():
    OUT.mkdir(exist_ok=True)
    bg = art.garden_background().convert('RGBA')
    pink, gold, ink = (250, 186, 201), art.GOLD, art.INK

    pic = bg.copy()
    for (x, y, s, sh, col) in [(110, 430, 150, 0, pink), (850, 420, 130, 2, (232, 85, 74)), (760, 470, 100, 1, (235, 204, 151)), (200, 480, 96, 3, (166, 208, 255))]:
        paste_c(pic, glow(s * 2, col, 0.45), x, y)
        paste_c(pic, flower(s, sh, col), x, y)
    shade = Image.new('RGBA', pic.size, (0, 0, 0, 0))
    paste_c(shade, glow(900, (0, 0, 0), 0.55), 480, 250)
    pic.alpha_composite(shade)
    seal = art.spr_seal(72, '庭', FONT_B)
    paste_c(pic, seal, 480, 112)
    text_c(pic, (480, 160), 'ことばのにわ', ImageFont.truetype(FONT_M, 22), (255, 255, 255, 190))
    text_c(pic, (480, 232), '言葉の庭', ImageFont.truetype(FONT_B, 96), ink + (255,))
    text_c(pic, (480, 318), 'Word Garden', ImageFont.truetype(FONT_B, 34), gold + (255,))
    indexed(pic).save(OUT / 'pic0.png')
    indexed(pic.resize((878, 500), Image.LANCZOS).crop((19, 0, 859, 500))).save(OUT / 'bg.png')

    st = bg.crop((380, 40, 380 + 560, 40 + 316)).resize((280, 158), Image.LANCZOS)
    paste_c(st, glow(170, pink, 0.5), 62, 84)
    paste_c(st, flower(92, 0, pink), 62, 84)
    text_c(st, (186, 70), '言葉の庭', ImageFont.truetype(FONT_B, 38), ink + (255,))
    text_c(st, (186, 108), 'Word Garden', ImageFont.truetype(FONT_B, 17), gold + (255,))
    indexed(st).save(OUT / 'startup.png')

    ic = bg.crop((560, 10, 560 + 300, 10 + 300)).resize((128, 128), Image.LANCZOS)
    paste_c(ic, glow(150, pink, 0.55), 58, 74)
    paste_c(ic, flower(92, 0, pink), 58, 74)
    paste_c(ic, art.spr_seal(40, '庭', FONT_B), 104, 104)
    indexed(ic).save(OUT / 'icon0.png')

    p_ic = bg.crop((120, 60, 120 + 720, 60 + 400)).resize((144, 80), Image.LANCZOS)
    paste_c(p_ic, glow(80, pink, 0.5), 30, 42)
    paste_c(p_ic, flower(50, 0, pink), 30, 42)
    text_c(p_ic, (92, 34), '言葉の庭', ImageFont.truetype(FONT_B, 22), ink + (255,))
    text_c(p_ic, (92, 58), 'Word Garden', ImageFont.truetype(FONT_B, 11), gold + (255,))
    p_ic.convert('RGB').save(OUT / 'psp_icon0.png')
    pic.resize((480, 272), Image.LANCZOS).convert('RGB').save(OUT / 'psp_pic1.png')

    (OUT / 'template.xml').write_text('''<?xml version="1.0" encoding="utf-8"?>
<livearea style="a1" format-ver="01.00" content-rev="1">
  <livearea-background>
    <image>bg.png</image>
  </livearea-background>
  <gate>
    <startup-image>startup.png</startup-image>
  </gate>
</livearea>
''')
    print('ok', OUT)


if __name__ == '__main__':
    main()
