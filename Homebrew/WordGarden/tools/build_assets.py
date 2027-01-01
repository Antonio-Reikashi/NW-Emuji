#!/usr/bin/env python3
# Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later.
import argparse, json, os, struct, sys, zlib
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageFont
from fontTools import subset as ftsubset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / 'data'
FONT_OUT = ROOT / 'assets' / 'fonts'
JP_SRC = Path(os.environ.get('WG_JP_FONTS', ROOT.parents[1] / 'OpenVita/EngineBuild/fonts'))
TP_SRC = ROOT / 'third_party' / 'fonts'

words_doc = json.loads((DATA / 'words.json').read_text())
ui_doc = json.loads((DATA / 'ui_strings.json').read_text())
WORDS = words_doc['words']
THEMES = words_doc['themes']
LANGS = ui_doc['languages']
STRS = ui_doc['strings']
STR_KEYS = list(STRS.keys())
SWITCH = '--switch' in sys.argv
if SWITCH:
    more = json.loads((DATA / 'words_switch.json').read_text())
    THEMES = THEMES + more['themes']
    WORDS = WORDS + more['words']
    extra = json.loads((DATA / 'ui_strings_switch.json').read_text())['strings']
    themes = [k for k in extra if k.startswith('th_')]
    at = STR_KEYS.index('th_food') + 1
    STR_KEYS = STR_KEYS[:at] + themes + STR_KEYS[at:] + [k for k in extra if k not in themes]
    STRS = dict(STRS, **extra)
    FONT_OUT = Path(os.environ.get('WG_FONT_OUT', FONT_OUT))
assert len(WORDS) == 10 * len(THEMES)
SWITCH_GLYPHS = {'circle': 'A', 'cross': 'B', 'triangle': 'X', 'square': 'Y', 'START': '+', 'SELECT': '−'}

FAMILY = {l: 'jp' for l in LANGS}
FAMILY.update({'ko': 'kr', 'zh': 'sc', 'ar': 'ar'})
WEIGHTS = {'R': 400, 'M': 500, 'B': 700}

UI_STYLES = [('H1', 30, 'B'), ('BODY', 22, 'M'), ('SMALL', 16, 'M')]
MEAN_STYLES = [('BIG', 36, 'M'), ('CHOICE', 24, 'M'), ('SMALL', 15, 'M')]
KANJI_STYLES = [('HUGE', 112, 'B'), ('LABEL', 30, 'B'), ('CELL', 22, 'B')]
KANA_STYLES = [('BIG', 30, 'M'), ('SMALL', 14, 'M')]
NUM_STYLES = [('H1', 30, 'B'), ('BODY', 22, 'M'), ('SMALL', 16, 'M')]
DIGITS = '0123456789/'
if SWITCH:
    DIGITS += '%'
PSP_PX = {('UI', 'H1'): 15, ('UI', 'BODY'): 12, ('UI', 'SMALL'): 11,
          ('MEAN', 'BIG'): 18, ('MEAN', 'CHOICE'): 13, ('MEAN', 'SMALL'): 11,
          ('KANJI', 'HUGE'): 56, ('KANJI', 'LABEL'): 15, ('KANJI', 'CELL'): 12,
          ('KANA', 'BIG'): 15, ('KANA', 'SMALL'): 10,
          ('NUM', 'H1'): 15, ('NUM', 'BODY'): 12, ('NUM', 'SMALL'): 11}
PSP_WRAP_PX = 80


def needed_chars():
    need = {'jp': set(), 'kr': set(), 'sc': set(), 'ar': set()}
    for w in WORDS:
        need['jp'].update(w['kanji'] + w['kana'])
        for l in LANGS:
            need[FAMILY[l]].update(w['m'][l])
    for t in THEMES:
        need['jp'].update(t['kanji'] + t['kana'] + t['seal'])
    for k, v in STRS.items():
        for l in LANGS:
            need[FAMILY[l]].update(v[l])
    for l, n in ui_doc['native_names'].items():
        need[FAMILY[l]].update(n)
    need['jp'].update('言葉の庭ことばのにわ鑑‹›' + DIGITS + 'NIHONGO WAYFINDER·HOMEBREWSTARTSELECTLR ')
    if SWITCH:
        need['jp'].update(''.join(SWITCH_GLYPHS.values()))
    return need


def build_fonts():
    FONT_OUT.mkdir(parents=True, exist_ok=True)
    need = needed_chars()
    out = {}
    srcs = {
        'jp': {w: JP_SRC / f'NotoSansJP-{n}.otf' for w, n in (('R', 'Regular'), ('M', 'Medium'), ('B', 'Bold'))},
        'kr': TP_SRC / 'NotoSansKR.ttf', 'sc': TP_SRC / 'NotoSansSC.ttf', 'ar': TP_SRC / 'NotoSansArabic.ttf',
    }
    for fam in ('jp', 'kr', 'sc', 'ar'):
        chars = need[fam] | set(' ')
        for wk in ('M', 'B'):
            dst = FONT_OUT / f'WG-{fam}-{wk}.otf' if fam == 'jp' else FONT_OUT / f'WG-{fam}-{wk}.ttf'
            out[(fam, wk)] = dst
            src = srcs[fam][wk] if fam == 'jp' else srcs[fam]
            if not Path(src).exists():
                if dst.exists():
                    continue
                sys.exit(f'missing font source {src}; run tools/fetch_fonts.sh')
            f = TTFont(str(src))
            if 'fvar' in f:
                f = instancer.instantiateVariableFont(f, {'wght': WEIGHTS[wk], **({'wdth': 100} if fam == 'ar' else {})})
            opts = ftsubset.Options()
            opts.layout_features = ['*']
            opts.name_IDs = ['*']
            opts.notdef_outline = True
            sub = ftsubset.Subsetter(opts)
            sub.populate(text=''.join(sorted(chars)))
            sub.subset(f)
            f.save(str(dst))
            cmap = f.getBestCmap()
            missing = [c for c in chars if ord(c) not in cmap and c not in ' ‏‎']
            if missing:
                sys.exit(f'font {fam}/{wk} is missing glyphs: {missing}')
    return out


class Atlas:
    def __init__(self, page, bpp, npot=False):
        self.page, self.bpp, self.npot = page, bpp, npot
        self.items = []

    def add(self, img, meta):
        self.items.append((img, meta))
        return len(self.items) - 1

    def pack(self):
        order = sorted(range(len(self.items)), key=lambda i: -self.items[i][0].height)
        pages = []
        place = [None] * len(self.items)
        P = self.page
        x = y = shelf = 0
        cur = None
        for i in order:
            im = self.items[i][0]
            w, h = im.width + 2, im.height + 2
            assert w <= P and h <= P, (w, h)
            if cur is None or x + w > P:
                x = 0; y += shelf; shelf = 0
            if cur is None or y + h > P:
                cur = Image.new('L' if self.bpp == 1 else 'RGBA', (P, P), 0)
                pages.append(cur); x = y = shelf = 0
            cur.paste(im, (x + 1, y + 1))
            place[i] = (len(pages) - 1, x + 1, y + 1)
            x += w; shelf = max(shelf, h)
        if pages:
            used = y + shelf
            hh = 1
            while hh < used:
                hh *= 2
            if self.npot:
                hh = (used + 15) // 16 * 16
            pages[-1] = pages[-1].crop((0, 0, P, min(P, max(hh, 16))))
        return pages, place

    def write(self, path):
        pages, place = self.pack()
        out = bytearray(b'WGA1' + struct.pack('<BBHH', self.bpp, 0, len(pages), len(self.items)))
        for p in pages:
            out += struct.pack('<HH', p.width, p.height)
            out += p.tobytes()
        for i, (im, meta) in enumerate(self.items):
            pg, x, y = place[i]
            out += struct.pack('<10h', pg, x, y, im.width, im.height, *meta)
        if SWITCH:
            out = b'WGZ1' + struct.pack('<I', len(out)) + zlib.compress(bytes(out), 9)
        with open(path, 'wb') as f:
            f.write(out)
        return len(pages)


def render_text(text, font, direction=None, lang=None, tracking=0.0):
    pad = 2
    asc, desc = font.getmetrics()
    kw = {}
    if direction:
        kw['direction'] = direction
    if lang:
        kw['language'] = lang
    if tracking:
        advs = [font.getlength(c) for c in text]
        total = sum(advs) + tracking * (len(text) - 1)
        x0, y0, x1, y1 = 0, -asc, int(total) + 1, desc
        im = Image.new('L', (x1 - x0 + 2 * pad, y1 - y0 + 2 * pad), 0)
        d = ImageDraw.Draw(im)
        x = pad
        for c, a in zip(text, advs):
            d.text((x, pad + asc), c, font=font, fill=255, anchor='ls')
            x += a + tracking
        return im, (x0 - pad, y0 - pad, int(round(total * 4)), asc, desc)
    bb = font.getbbox(text, anchor='ls', **kw)
    x0, y0, x1, y1 = bb
    im = Image.new('L', (max(1, x1 - x0) + 2 * pad, max(1, y1 - y0) + 2 * pad), 0)
    d = ImageDraw.Draw(im)
    d.text((pad - x0, pad - y0), text, font=font, fill=255, anchor='ls', **kw)
    adv = font.getlength(text, **kw)
    return im, (x0 - pad, y0 - pad, int(round(adv * 4)), asc, desc)


def render_wrapped(text, font, direction, lang, max_px):
    kw = {}
    if direction:
        kw['direction'] = direction
    if lang:
        kw['language'] = lang
    if font.getlength(text, **kw) <= max_px:
        return render_text(text, font, direction, lang)
    mid = len(text) / 2
    spaces = [i for i, c in enumerate(text) if c == ' ']
    if spaces:
        cut = min(spaces, key=lambda i: abs(i - mid))
        lines = [text[:cut], text[cut + 1:]]
    elif any(ord(c) >= 0x3000 for c in text):
        cut = int(round(mid))
        lines = [text[:cut], text[cut:]]
    else:
        return render_text(text, font, direction, lang)
    parts = [render_text(t, font, direction, lang) for t in lines]
    asc, desc = font.getmetrics()
    gap = int(round(font.size * 1.05))
    width = max(m[2] / 4 for _, m in parts)
    boxes = []
    for i, (im, m) in enumerate(parts):
        x = (width - m[2] / 4) / 2 + m[0]
        y = i * gap + m[1]
        boxes.append((im, int(round(x)), int(round(y))))
    x0 = min(b[1] for b in boxes); y0 = min(b[2] for b in boxes)
    x1 = max(b[1] + b[0].width for b in boxes); y1 = max(b[2] + b[0].height for b in boxes)
    canvas = Image.new('L', (x1 - x0, y1 - y0), 0)
    for im, x, y in boxes:
        layer = Image.new('L', canvas.size, 0)
        layer.paste(im, (x - x0, y - y0))
        canvas = ImageChops.lighter(canvas, layer)
    return canvas, (x0, y0, int(round(width * 4)), asc, desc)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--scale', type=float, default=1.0)
    ap.add_argument('--out', required=True)
    ap.add_argument('--header', default=str(ROOT / 'src' / 'gen_assets.h'))
    ap.add_argument('--switch', action='store_true')
    ap.add_argument('--icon')
    a = ap.parse_args()
    S = a.scale
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    fonts = build_fonts()
    page = 1024 if S >= 1 else 512
    if SWITCH:
        page = 2048
    cache = {}

    def F(fam, wk, size, group=None, name=None):
        px = max(9 if S < 1 else 6, int(round(size * S)))
        if S < 1 and (group, name) in PSP_PX:
            px = PSP_PX[(group, name)]
        k = (fam, wk, px)
        if k not in cache:
            cache[k] = ImageFont.truetype(str(fonts[(fam, wk)]), px, layout_engine=ImageFont.Layout.RAQM)
        return cache[k]

    hdr = []
    H = hdr.append
    H('/* Generated by tools/build_assets.py - do not edit. */')
    H('#ifndef WG_GEN_ASSETS_H\n#define WG_GEN_ASSETS_H')
    H(f'#define WORD_COUNT {len(WORDS)}\n#define THEME_COUNT {len(THEMES)}\n#define LANG_COUNT {len(LANGS)}')
    H('enum { ' + ', '.join(f'LANG_{l.upper()}' for l in LANGS) + ' };')
    H('static const char *const LANG_CODES[LANG_COUNT] = {' + ', '.join(f'"{l}"' for l in LANGS) + '};')
    H('enum { ' + ', '.join(f'STR_{k.upper()}' for k in STR_KEYS) + ', STR_COUNT };')
    H('enum { ' + ', '.join(f'UI_{n}' for n, _, _ in UI_STYLES) + ' };')
    H('enum { ' + ', '.join(f'MEAN_{n}' for n, _, _ in MEAN_STYLES) + ' };')
    H('enum { ' + ', '.join(f'KANJI_{n}' for n, _, _ in KANJI_STYLES) + ' };')
    H('enum { ' + ', '.join(f'KANA_{n}' for n, _, _ in KANA_STYLES) + ' };')
    H('enum { ' + ', '.join(f'NUM_{n}' for n, _, _ in NUM_STYLES) + ' };')
    H(f'#define TXT_UI(s, st) ((s) * {len(UI_STYLES)} + (st))')
    H(f'#define TXT_MEAN(w, st) ({len(STR_KEYS) * len(UI_STYLES)} + (w) * {len(MEAN_STYLES)} + (st))')

    for l in LANGS:
        at = Atlas(page, 1)
        fam = FAMILY[l]
        rtl = 'rtl' if l == 'ar' else None
        lang_tag = {'ja': 'ja', 'ko': 'ko', 'zh': 'zh-Hans', 'ar': 'ar'}.get(l)
        for k in STR_KEYS:
            for (n, sz, wk) in UI_STYLES:
                im, meta = render_text(STRS[k][l], F(fam, wk, sz, 'UI', n), rtl, lang_tag)
                at.add(im, meta)
        for w in WORDS:
            for (n, sz, wk) in MEAN_STYLES:
                font = F(fam, wk, sz, 'MEAN', n)
                if S < 1 and n == 'SMALL':
                    im, meta = render_wrapped(w['m'][l], font, rtl, lang_tag, PSP_WRAP_PX)
                else:
                    im, meta = render_text(w['m'][l], font, rtl, lang_tag)
                at.add(im, meta)
        np_ = at.write(out / f'text_{l}.wga')
        print(f'text_{l}: {len(at.items)} items, {np_} pages')

    at = Atlas(page, 1)
    ids = {}

    def addj(key, text, fam, wk, sz, tracking=0.0, lang=None, rtl=None, group=None, name=None):
        im, meta = render_text(text, F(fam, wk, sz, group, name), rtl, lang, tracking * S)
        ids[key] = at.add(im, meta)

    for i, w in enumerate(WORDS):
        for (n, sz, wk) in KANJI_STYLES:
            addj(f'KANJI_{i}_{n}', w['kanji'], 'jp', wk, sz, lang='ja', group='KANJI', name=n)
    for i, w in enumerate(WORDS):
        for (n, sz, wk) in KANA_STYLES:
            addj(f'KANA_{i}_{n}', w['kana'], 'jp', wk, sz, lang='ja', group='KANA', name=n)
    for t, th in enumerate(THEMES):
        addj(f'THEME_{t}', th['kanji'], 'jp', 'B', 22, lang='ja')
        addj(f'THEMEKANA_{t}', th['kana'], 'jp', 'M', 12, lang='ja')
    addj('TITLE', '言葉の庭', 'jp', 'B', 92, lang='ja')
    addj('TITLE_SMALL', '言葉の庭', 'jp', 'B', 22, lang='ja')
    addj('TITLE_KANA', 'ことばのにわ', 'jp', 'M', 22, tracking=6, lang='ja')
    addj('BRAND', 'NIHONGO WAYFINDER', 'jp', 'B', 12, tracking=2.4)
    addj('HOMEBREW', 'HOMEBREW', 'jp', 'B', 11, tracking=2.0)
    addj('CHEV_L', '‹', 'jp', 'M', 22)
    addj('CHEV_R', '›', 'jp', 'M', 22)
    for (n, sz, wk) in NUM_STYLES:
        for c in DIGITS:
            addj(f'NUM_{n}_{DIGITS.index(c)}', c, 'jp', wk, sz, group='NUM', name=n)
    for l in LANGS:
        addj(f'LANGNAME_{l}', ui_doc['native_names'][l], FAMILY[l], 'M', 22,
             lang={'ja': 'ja', 'ko': 'ko', 'zh': 'zh-Hans', 'ar': 'ar'}.get(l), rtl='rtl' if l == 'ar' else None)
    np_ = at.write(out / 'text_jp.wga')
    print(f'text_jp: {len(at.items)} items, {np_} pages')
    H(f'#define JP_KANJI(w, st) ((w) * {len(KANJI_STYLES)} + (st))')
    H(f'#define JP_KANA(w, st) ({ids["KANA_0_BIG"]} + (w) * {len(KANA_STYLES)} + (st))')
    H(f'#define JP_THEME(t) ({ids["THEME_0"]} + (t) * 2)')
    H(f'#define JP_THEMEKANA(t) ({ids["THEMEKANA_0"]} + (t) * 2)')
    for k in ('TITLE', 'TITLE_SMALL', 'TITLE_KANA', 'BRAND', 'HOMEBREW', 'CHEV_L', 'CHEV_R'):
        H(f'#define JP_{k} {ids[k]}')
    H(f'#define JP_NUM(st, d) ({ids["NUM_H1_0"]} + (st) * {len(DIGITS)} + (d))')
    H(f'#define JP_LANGNAME(l) ({ids["LANGNAME_" + LANGS[0]]} + (l))')

    sp = Atlas(page, 4)
    sprite_ids = []

    def adds(name, im, pivot=None):
        if S != 1.0:
            im = im.resize((max(1, round(im.width * S)), max(1, round(im.height * S))), Image.LANCZOS)
        px, py = pivot if pivot else (im.width / 2, im.height / 2)
        if pivot:
            px, py = px * S, py * S
        sprite_ids.append(name)
        sp.add(im, (int(round(px * 4)), int(round(py * 4)), 0, 0, 0))

    seal_font = str(fonts[('jp', 'B')])
    adds('GLOW', art.spr_glow(64))
    adds('DISC', art.spr_disc(64))
    adds('RING', art.spr_ring(64, 3))
    adds('RIPPLE', art.spr_ellipse_ring(128, 36, 2.0))
    adds('SPARK', art.spr_spark(32))
    adds('RRECT', art.spr_rrect(64, 20))
    adds('RRECT_LINE', art.spr_rrect(64, 20, 1.6))
    adds('PETAL', art.spr_petal(22, 16), (2, 8))
    adds('LEAF', art.spr_leaf(40, 16), (1, 8))
    adds('STEM', art.spr_stem(8, 32), (4, 32))
    for k in range(4):
        adds(f'FLOWER{k}', art.spr_flower(96, k))
    adds('CENTER', art.spr_center(28))
    adds('BUD', art.spr_bud(26, 40), (13, 39))
    adds('SEPAL', art.spr_sepal(28, 18), (14, 18))
    adds('MOUND', art.spr_mound(64, 20), (32, 14))
    adds('SEED', art.spr_seed(12, 8))
    adds('DROP', art.spr_drop(12, 18))
    adds('RAY', art.spr_ray(64, 256), (32, 256))
    adds('SHADOW', art.spr_shadow(96, 24))
    for g in ['庭'] + [t['seal'] for t in THEMES] + ['鑑']:
        adds('SEAL_' + str(ord(g)), art.spr_seal(64, g, seal_font))
    for kind in ('circle', 'cross', 'triangle', 'square', 'dpad'):
        if SWITCH and kind in SWITCH_GLYPHS:
            adds('BTN_' + kind.upper(), art.spr_button(32, 'letter', seal_font, SWITCH_GLYPHS[kind]))
        else:
            adds('BTN_' + kind.upper(), art.spr_button(32, kind))
    if SWITCH:
        adds('BTN_START', art.spr_button(32, 'letter', seal_font, SWITCH_GLYPHS['START']))
        adds('BTN_SELECT', art.spr_button(32, 'letter', seal_font, SWITCH_GLYPHS['SELECT']))
    else:
        adds('BTN_START', art.spr_button(22, 'pill', seal_font, 'START', 64))
        adds('BTN_SELECT', art.spr_button(22, 'pill', seal_font, 'SELECT', 64))
    adds('BTN_L', art.spr_button(22, 'tab', seal_font, 'L', 30))
    adds('BTN_R', art.spr_button(22, 'tab', seal_font, 'R', 30))
    sp.write(out / 'sprites.wga')
    H('enum { ' + ', '.join(f'SPR_{n}' for n in sprite_ids) + ', SPR_COUNT };')
    H('#define SPR_SEAL_GARDEN SPR_SEAL_%d' % ord('庭'))
    H('#define SPR_SEAL_HERBARIUM SPR_SEAL_%d' % ord('鑑'))
    H('static const int THEME_SEAL[THEME_COUNT] = {' + ', '.join('SPR_SEAL_%d' % ord(t['seal']) for t in THEMES) + '};')

    bg = art.garden_background() if S >= 1 else art.garden_background(back_y=art.PSP_BACK_Y, front_y=art.PSP_FRONT_Y)
    blur = art.blurred(bg)
    bga = Atlas(1024 if S >= 1 else 512, 4)
    if SWITCH:
        bga = Atlas(2048, 4, npot=True)
    if S != 1.0:
        bg = bg.resize((round(bg.width * S), round(bg.height * S)), Image.LANCZOS)
        blur = blur.resize((round(blur.width * S), round(blur.height * S)), Image.LANCZOS)
    if SWITCH:
        blur = blur.resize((blur.width // 2, blur.height // 2), Image.LANCZOS)
        if a.icon:
            art.nro_icon(bg, fonts[('jp', 'B')]).convert('RGB').save(a.icon, 'JPEG', quality=92, optimize=True)
    bga.add(bg.convert('RGBA'), (0, 0, 0, 0, 0))
    bga.add(blur.convert('RGBA'), (0, 0, 0, 0, 0))
    bga.write(out / 'bg.wga')
    if a.header and S == 1.0:
        (out / 'preview-bg.png').unlink(missing_ok=True)

    H('typedef struct { unsigned char theme, shape, r, g, b, nkanji; } WordInfo;')
    H('static const WordInfo WORDS[WORD_COUNT] = {')
    tix = {t['id']: i for i, t in enumerate(THEMES)}
    for w in WORDS:
        c = w['color'].lstrip('#')
        H('  {%d, %d, 0x%s, 0x%s, 0x%s, %d}, /* %s */' % (tix[w['theme']], w['shape'], c[0:2], c[2:4], c[4:6], len(w['kanji']), w['kanji']))
    H('};')
    H(f'#define LAYOUT_BACK_Y {art.BACK_Y}\n#define LAYOUT_FRONT_Y {art.FRONT_Y}')
    H('static const int LAYOUT_COLS[5] = {' + ', '.join(map(str, art.COLS)) + '};')
    H(f'#define LAYOUT_PSP_BACK_Y {art.PSP_BACK_Y}\n#define LAYOUT_PSP_FRONT_Y {art.PSP_FRONT_Y}')
    H(f'#define LAYOUT_POND_TOP {art.POND_TOP}\n#define LAYOUT_POND_BOT {art.POND_BOT}')
    H(f'#define LAYOUT_MOON_X {art.MOON[0]}\n#define LAYOUT_MOON_Y {art.MOON[1]}')
    H(f'#define LAYOUT_LANTERN_X {art.LANTERN[0]}\n#define LAYOUT_LANTERN_Y {art.LANTERN[1]}')
    H('#endif')
    if a.header:
        hp = Path(a.header)
        txt = '\n'.join(hdr) + '\n'
        if not hp.exists() or hp.read_text() != txt:
            hp.write_text(txt)
    print('ok', out)


if __name__ == '__main__':
    main()
