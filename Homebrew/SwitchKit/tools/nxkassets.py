# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import os
import struct
import zlib
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

KIT = Path(__file__).resolve().parents[1]
HOMEBREW = KIT.parent
NXSTUDIO = HOMEBREW.parent
JP_FONTS = Path(os.environ.get('NXK_JP_FONTS', NXSTUDIO / 'OpenVita' / 'EngineBuild' / 'fonts'))
TP_FONTS = Path(os.environ.get('NXK_TP_FONTS', HOMEBREW / 'WordGarden' / 'third_party' / 'fonts'))

LANG_TAG = {'ja': 'ja', 'ko': 'ko', 'zh': 'zh-Hans', 'ar': 'ar'}
WEIGHT = {'R': 400, 'M': 500, 'B': 700}
_cache = {}


def family(lang):
    return {'ko': 'kr', 'zh': 'sc', 'ar': 'ar'}.get(lang, 'jp')


def font(fam, weight, px):
    key = (fam, weight, px)
    if key in _cache:
        return _cache[key]
    if fam == 'jp':
        name = {'R': 'Regular', 'M': 'Medium', 'B': 'Bold'}[weight]
        f = ImageFont.truetype(str(JP_FONTS / f'NotoSansJP-{name}.otf'), px, layout_engine=ImageFont.Layout.RAQM)
    else:
        src = {'kr': 'NotoSansKR.ttf', 'sc': 'NotoSansSC.ttf', 'ar': 'NotoSansArabic.ttf'}[fam]
        f = ImageFont.truetype(str(TP_FONTS / src), px, layout_engine=ImageFont.Layout.RAQM)
        try:
            axes = f.get_variation_axes()
            vals = []
            for ax in axes:
                tag = ax.get('name', b'')
                tag = tag.decode() if isinstance(tag, bytes) else str(tag)
                if tag.lower().startswith('weight') or tag == 'wght':
                    vals.append(WEIGHT[weight])
                else:
                    vals.append(ax.get('default', ax['minimum']))
            f.set_variation_by_axes(vals)
        except (OSError, KeyError):
            pass
    _cache[key] = f
    return f


class Atlas:
    def __init__(self, bpp, page=1024, npot=False):
        self.bpp, self.page, self.npot = bpp, page, npot
        self.items = []

    def add(self, img, meta):
        if self.bpp == 4 and img.mode == 'L':
            rgba = Image.new('RGBA', img.size, (255, 255, 255, 0))
            rgba.putalpha(img)
            img = rgba
        self.items.append((img, tuple(int(v) for v in meta)))
        return len(self.items) - 1

    def pack(self):
        order = sorted(range(len(self.items)), key=lambda i: (-self.items[i][0].height, i))
        pages, place = [], [None] * len(self.items)
        P = self.page
        x = y = shelf = 0
        cur = None
        for i in order:
            im = self.items[i][0]
            w, h = im.width + 2, im.height + 2
            assert w <= P and h <= P, (w, h)
            if cur is None or x + w > P:
                x = 0
                y += shelf
                shelf = 0
            if cur is None or y + h > P:
                cur = Image.new('L' if self.bpp == 1 else 'RGBA', (P, P), 0)
                pages.append(cur)
                x = y = shelf = 0
            cur.paste(im, (x + 1, y + 1))
            place[i] = (len(pages) - 1, x + 1, y + 1)
            x += w
            shelf = max(shelf, h)
        if pages:
            used = y + shelf
            if self.npot:
                hh = (used + 15) // 16 * 16
            else:
                hh = 16
                while hh < used:
                    hh *= 2
            pages[-1] = pages[-1].crop((0, 0, P, min(P, hh)))
        return pages, place

    def write(self, path, compress=True):
        pages, place = self.pack()
        out = bytearray(b'WGA1' + struct.pack('<BBHH', self.bpp, 0, len(pages), len(self.items)))
        for p in pages:
            out += struct.pack('<HH', p.width, p.height)
            out += p.tobytes()
        for i, (im, meta) in enumerate(self.items):
            pg, x, y = place[i]
            m = list(meta) + [0] * (5 - len(meta))
            out += struct.pack('<10h', pg, x, y, im.width, im.height, *m[:5])
        if compress:
            out = b'WGZ1' + struct.pack('<I', len(out)) + zlib.compress(bytes(out), 9)
        Path(path).write_bytes(bytes(out))
        return len(pages)


def render_text(text, f, lang=None):
    pad = 2
    asc, desc = f.getmetrics()
    kw = {}
    if lang in LANG_TAG:
        kw['language'] = LANG_TAG[lang]
    if lang == 'ar':
        kw['direction'] = 'rtl'
    x0, y0, x1, y1 = f.getbbox(text, anchor='ls', **kw)
    im = Image.new('L', (max(1, x1 - x0) + 2 * pad, max(1, y1 - y0) + 2 * pad), 0)
    ImageDraw.Draw(im).text((pad - x0, pad - y0), text, font=f, fill=255, anchor='ls', **kw)
    adv = f.getlength(text, **kw)
    return im, (x0 - pad, y0 - pad, int(round(adv * 4)), asc, desc)


def cident(s):
    return ''.join(c if c.isalnum() else '_' for c in s).upper()


def build_strings(out_dir, strings, langs, styles, scale, header, prefix='STR', compress=True):
    keys = list(strings.keys())
    for lang in langs:
        at = Atlas(1)
        for k in keys:
            text = strings[k].get(lang) or strings[k]['en']
            for (_, px, wk) in styles:
                at.add(*render_text(text, font(family(lang), wk, int(round(px * scale))), lang))
        at.write(Path(out_dir) / f'text_{lang}.wga', compress)
    header.append('enum { ' + ', '.join(f'{prefix}_{cident(k)}' for k in keys) + f', {prefix}_COUNT }};')
    header.append('enum { ' + ', '.join(f'ST_{n}' for n, _, _ in styles) + ' };')
    header.append(f'#define TXT(s, st) ((s) * {len(styles)} + (st))')
    header.append(f'#define LANG_COUNT {len(langs)}')
    header.append('static const char *const LANG_CODES[LANG_COUNT] = {' + ', '.join(f'"{l}"' for l in langs) + '};')
    return keys


def add_glyphs(at, chars, fam, weight, px, lang=None):
    cps = sorted(set(ord(c) for c in chars))
    first = None
    for cp in cps:
        i = at.add(*render_text(chr(cp), font(fam, weight, px), lang))
        if first is None:
            first = i
    return first, cps


def glyph_table(header, name, first, cps):
    header.append(f'#define {name}_FIRST {first}')
    header.append(f'#define {name}_COUNT {len(cps)}')
    header.append(f'static const uint32_t {name}_CPS[{len(cps)}] = {{' + ', '.join(str(c) for c in cps) + '};')


def write_header(path, header, guard):
    text = f'#ifndef {guard}\n#define {guard}\n#include <stdint.h>\n' + '\n'.join(header) + '\n#endif\n'
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    if not p.exists() or p.read_text() != text:
        p.write_text(text)


def save_icon(img, path):
    img = img.convert('RGB').resize((256, 256), Image.LANCZOS)
    img.save(path, 'JPEG', quality=92, optimize=True)


def disc(n, ss=4):
    im = Image.new('L', (n * ss, n * ss), 0)
    ImageDraw.Draw(im).ellipse([0, 0, n * ss - 1, n * ss - 1], fill=255)
    a = im.resize((n, n), Image.LANCZOS)
    out = Image.new('RGBA', (n, n), (255, 255, 255, 0))
    out.putalpha(a)
    return out


def ring(n, width, ss=4):
    im = Image.new('L', (n * ss, n * ss), 0)
    ImageDraw.Draw(im).ellipse([0, 0, n * ss - 1, n * ss - 1], outline=255, width=int(width * ss))
    a = im.resize((n, n), Image.LANCZOS)
    out = Image.new('RGBA', (n, n), (255, 255, 255, 0))
    out.putalpha(a)
    return out


def glow(n):
    import numpy as np
    y, x = np.mgrid[0:n, 0:n]
    r = np.sqrt((x - (n - 1) / 2) ** 2 + (y - (n - 1) / 2) ** 2) / (n / 2)
    a = np.clip(1 - r, 0, 1) ** 2
    out = Image.new('RGBA', (n, n), (255, 255, 255, 0))
    out.putalpha(Image.fromarray((a * 255).astype('uint8'), 'L'))
    return out


def sprite_meta(img, pivot=None, scale=1.0):
    px, py = pivot if pivot else (img.width / 2, img.height / 2)
    return (int(round(px * 4)), int(round(py * 4)), 0, 0, 0)
