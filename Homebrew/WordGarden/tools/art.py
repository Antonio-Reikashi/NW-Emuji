# Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later.
import math, random
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageChops

W, H = 960, 544

BASE = (7, 7, 12); GOLD = (235, 204, 151); INK = (247, 242, 235); MUTED = (181, 173, 185)
PANEL = (27, 40, 54); SEAL_TOP = (212, 65, 47); SEAL_BOT = (180, 46, 37); SEAL_GLYPH = (255, 244, 236)
SKY_DEEP = (15, 36, 66); SKY_LIGHT = (46, 109, 180); SKY_GLOW = (166, 208, 255)

BACK_Y = 256; FRONT_Y = 446
PSP_BACK_Y = 216; PSP_FRONT_Y = 428
COLS = [96, 288, 480, 672, 864]
POND_TOP, POND_BOT = 300, 414
MOON = (700, 92, 30)
LANTERN = (192, 300)


def lerp(a, b, t):
    return a + (b - a) * t


def lerpc(c1, c2, t):
    return tuple(lerp(a, b, t) for a, b in zip(c1, c2))


def np_img(arr):
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))


def vgrad(h, w, stops):
    ys = np.linspace(0, 1, h)
    out = np.zeros((h, 3))
    for c in range(3):
        out[:, c] = np.interp(ys, [s[0] for s in stops], [s[1][c] for s in stops])
    return np.repeat(out[:, None, :], w, axis=1)


def radial(h, w, cx, cy, rx, ry=None, power=2.0):
    ry = ry or rx
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    d = np.sqrt(((xx - cx) / rx) ** 2 + ((yy - cy) / ry) ** 2)
    return np.clip(1 - d, 0, 1) ** power


def blend(base, color, alpha):
    a = alpha[..., None] if alpha.ndim == 2 else alpha
    return base * (1 - a) + np.array(color, np.float32) * a


def add(base, color, alpha):
    a = alpha[..., None] if alpha.ndim == 2 else alpha
    return base + np.array(color, np.float32) * a


def mask_from(draw_fn, w, h, ss=1, blur=0, unit=1.0):
    m = Image.new('L', (w * ss, h * ss), 0)
    draw_fn(ImageDraw.Draw(m), ss * unit)
    if ss > 1:
        m = m.resize((w, h), Image.LANCZOS)
    if blur:
        m = m.filter(ImageFilter.GaussianBlur(blur))
    return np.asarray(m, np.float32) / 255.0


def ridge(rng, x0, x1, base, amp, n, smooth=3):
    ph = [rng.uniform(0, 6.28) for _ in range(4)]
    peaks = [(rng.uniform(x0, x1), rng.uniform(0.5, 1.0), rng.uniform(70, 160)) for _ in range(3)]
    pts = []
    for i in range(n * 8):
        x = x0 + (x1 - x0) * i / (n * 8 - 1)
        y = 0.35 * math.sin(x / 140 + ph[0]) + 0.2 * math.sin(x / 61 + ph[1]) + 0.08 * math.sin(x / 23 + ph[2])
        for (px, pa, pw) in peaks:
            y += pa * max(0.0, 1 - abs(x - px) / pw) ** 1.4
        pts.append((x, base - amp * (0.35 + 0.5 * y)))
    return pts


def pond_poly(ss, jitter_seed=7):
    rng = random.Random(jitter_seed)
    pts = []
    cx, cy = 480, (POND_TOP + POND_BOT) / 2
    rx, ry = 452, (POND_BOT - POND_TOP) / 2
    n = 72
    for i in range(n):
        a = 2 * math.pi * i / n
        c, s = math.cos(a), math.sin(a)
        e = 4.0
        r = 1.0 / ((abs(c) ** e + abs(s) ** e) ** (1 / e))
        wob = 1 + 0.025 * math.sin(3 * a + 1.3) + 0.02 * math.sin(7 * a) + 0.01 * (rng.random() - 0.5)
        pts.append(((cx + rx * c * r * wob) * ss, (cy + ry * s * r * wob) * ss))
    return pts


def garden_background(seed=11, ss=2, back_y=None, front_y=None):
    by = BACK_Y if back_y is None else back_y
    fy = FRONT_Y if front_y is None else front_y
    rng = random.Random(seed)
    w, h = W * ss, H * ss
    S = float(ss)
    img = vgrad(h, w, [(0.0, (6, 9, 24)), (0.16, (12, 28, 56)), (0.30, SKY_DEEP),
                       (0.40, (38, 62, 112)), (0.47, (92, 86, 132)), (0.53, (140, 116, 132)), (0.62, (60, 56, 80)), (1.0, (20, 22, 34))])
    img = add(img, GOLD, 0.30 * radial(h, w, 330 * S, 250 * S, 520 * S, 120 * S, 1.6))
    img = add(img, SKY_GLOW, 0.22 * radial(h, w, MOON[0] * S, MOON[1] * S, 260 * S, 200 * S, 2.2))
    img = add(img, (109, 90, 134), 0.25 * radial(h, w, 120 * S, 120 * S, 420 * S, 260 * S, 2.0))
    for _ in range(170):
        x, y = rng.uniform(0, W), rng.uniform(56, 205) if rng.random() < 0.8 else rng.uniform(8, 56)
        b = rng.random() ** 2.2
        r = (0.6 + 1.1 * b) * S
        yy0, yy1 = int(y * S - 4 * S), int(y * S + 4 * S)
        xx0, xx1 = int(x * S - 4 * S), int(x * S + 4 * S)
        if xx0 < 0 or yy0 < 0 or xx1 >= w or yy1 >= h:
            continue
        sub = radial(yy1 - yy0, xx1 - xx0, x * S - xx0, y * S - yy0, r * 2.2, None, 1.5)
        img[yy0:yy1, xx0:xx1] = add(img[yy0:yy1, xx0:xx1], (235, 240, 255), (0.35 + 0.65 * b) * sub)
    mx, my, mr = MOON[0] * S, MOON[1] * S, MOON[2] * S
    img = add(img, SKY_GLOW, 0.35 * radial(h, w, mx, my, mr * 3.2, None, 2.5))
    moon = radial(h, w, mx, my, mr, None, 0.02)
    moon = np.clip(moon * 40, 0, 1)
    img = blend(img, (250, 244, 228), moon)
    for (dx, dy, rr, a) in [(-8, -6, 9, 0.10), (7, 5, 11, 0.08), (-3, 11, 6, 0.07), (10, -10, 5, 0.06)]:
        img = blend(img, (205, 200, 196), a * moon * radial(h, w, mx + dx * S, my + dy * S, rr * S, None, 1.2))

    for layer, (base_y, amp, col, a) in enumerate([(214, 58, (50, 66, 108), 0.80), (240, 24, (28, 38, 64), 1.0)]):
        pts = ridge(rng, -20, W + 20, base_y, amp, 14, 4)
        m = mask_from(lambda d, s: d.polygon([(x * s, y * s) for x, y in pts] + [((W + 20) * s, H * s), (-20 * s, H * s)], fill=255), w, h, 1, unit=S)
        img = blend(img, col, a * m)
        mist = np.clip(1 - np.abs(np.linspace(0, 1, h) - (base_y + 6) / H) * 22, 0, 1)
        img = add(img, (120, 130, 170), 0.10 * (mist[:, None] * np.ones((1, w))) * (1 - 0.5 * layer))

    fb = mask_from(lambda d, s: d.rectangle([0, (by - 10) * s, W * s, H * s], fill=255), w, h, 1, blur=2 * S, unit=S)
    ground = vgrad(h, w, [(0, (18, 30, 30)), (0.5, (14, 24, 26)), (0.75, (12, 20, 22)), (1.0, (9, 13, 16))])
    img = img * (1 - fb[..., None]) + ground * fb[..., None]
    noise = np.asarray(Image.effect_noise((w // 6, h // 6), 60).resize((w, h), Image.BICUBIC), np.float32) / 255.0
    img = add(img, (40, 70, 55), 0.10 * (noise - 0.5) * fb * 2)

    for bx in [0, 192, 384, 576, 768, 960]:
        for k in range(3):
            cx = bx + rng.uniform(-40, 40); cy = (by - 6) + rng.uniform(-4, 6); rx = rng.uniform(34, 56); ry = rx * 0.55
            m = radial(h, w, cx * S, cy * S, rx * S, ry * S, 0.15)
            m = np.clip(m * 6, 0, 1)
            img = blend(img, (16, 34, 30), m)
            rim = radial(h, w, cx * S, (cy - ry * 0.55) * S, rx * 0.8 * S, ry * 0.5 * S, 1.5)
            img = add(img, (47, 122, 108), 0.16 * rim * m)

    lx, ly = LANTERN
    def lantern(d, s):
        c = lambda x, y: (x * s, y * s)
        d.rectangle([c(lx - 5, ly - 46), c(lx + 5, ly)], fill=255)
        d.rectangle([c(lx - 16, ly - 4), c(lx + 16, ly + 2)], fill=255)
        d.rectangle([c(lx - 14, ly - 54), c(lx + 14, ly - 46)], fill=255)
        d.rectangle([c(lx - 11, ly - 74), c(lx + 11, ly - 54)], fill=255)
        d.polygon([c(lx - 24, ly - 74), c(lx + 24, ly - 74), c(lx + 9, ly - 86), c(lx - 9, ly - 86)], fill=255)
        d.ellipse([c(lx - 4, ly - 93), c(lx + 4, ly - 85)], fill=255)
    lm = mask_from(lantern, w, h, 1, unit=S)
    img = blend(img, (34, 40, 52), lm)
    img = add(img, (90, 100, 130), 0.25 * lm * radial(h, w, (lx + 14) * S, (ly - 70) * S, 30 * S, None, 1))
    win = mask_from(lambda d, s: d.rectangle([(lx - 6) * s, (ly - 70) * s, (lx + 6) * s, (ly - 58) * s], fill=255), w, h, 1, unit=S)
    img = blend(img, (255, 214, 150), 0.9 * win)
    img = add(img, GOLD, 0.30 * radial(h, w, lx * S, (ly - 64) * S, 60 * S, None, 2.0))

    pond = mask_from(lambda d, s: d.polygon(pond_poly(s), fill=255), w, h, 1, unit=S)
    pond_soft = np.asarray(Image.fromarray((pond * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.0 * S)), np.float32) / 255
    water = vgrad(h, w, [(0, (30, 44, 80)), (POND_TOP / H, (34, 52, 92)), ((POND_TOP + 40) / H, (16, 30, 58)), (POND_BOT / H, (8, 16, 34)), (1, (8, 14, 28))])
    water = add(water, SKY_GLOW, 0.14 * radial(h, w, MOON[0] * S, (POND_TOP + 30) * S, 200 * S, 60 * S, 1.6))
    img = img * (1 - pond_soft[..., None]) + water * pond_soft[..., None]
    edge = np.clip(np.asarray(Image.fromarray((pond * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(4 * S)), np.float32) / 255, 0, 1)
    rim = np.clip((1 - np.abs(edge - 0.5) * 2.2), 0, 1) * (1 - pond_soft * 0.6)
    img = blend(img, (8, 10, 16), 0.55 * rim)
    poly = pond_poly(1)
    for i in range(0, len(poly), 2):
        px, py = poly[i]
        if py < (POND_TOP + POND_BOT) / 2 - 10 and rng.random() < 0.5:
            continue
        rr = rng.uniform(6, 12)
        rk = radial(h, w, px * S, py * S, rr * S, rr * 0.62 * S, 0.3)
        rk = np.clip(rk * 4, 0, 1)
        g = rng.uniform(46, 70)
        img = blend(img, (g * 0.8, g * 0.85, g), 0.9 * rk)
        img = add(img, (150, 170, 210), 0.18 * rk * radial(h, w, (px - rr * 0.2) * S, (py - rr * 0.35) * S, rr * 0.7 * S, rr * 0.4 * S, 1.2))
    for (px, py, rr) in [(148, 392, 15), (176, 380, 10), (818, 330, 13), (842, 342, 9), (560, 400, 11)]:
        m = mask_from(lambda d, s: d.pieslice([(px - rr) * s, (py - rr * 0.45) * s, (px + rr) * s, (py + rr * 0.45) * s], 20, 340, fill=255), w, h, 1, unit=S)
        img = blend(img, (22, 58, 42), 0.95 * m)
        img = add(img, (60, 120, 90), 0.20 * m * radial(h, w, (px - rr * 0.3) * S, (py - 2) * S, rr * S, rr * 0.4 * S, 1))

    nb_top = POND_BOT + 2
    near = mask_from(lambda d, s: d.polygon(
        [(0, (nb_top + 12) * s)] + [(x * s, (nb_top + 6 + 6 * math.sin(x / 70)) * s) for x in range(0, W + 1, 20)] + [(W * s, H * s), (0, H * s)], fill=255), w, h, 1, blur=1.5 * S, unit=S)
    near = near * (1 - pond_soft)
    ng = vgrad(h, w, [(0, (16, 26, 28)), (nb_top / H, (18, 28, 30)), (1, (10, 14, 18))])
    img = img * (1 - near[..., None]) + ng * near[..., None]
    img = add(img, (40, 70, 55), 0.08 * (noise - 0.5) * near * 2)
    yy = np.arange(h)[:, None] / S
    xx = np.arange(w)[None, :] / S
    rake = (np.sin((yy + 6 * np.sin(xx / 90)) * 2 * math.pi / 7.0) * 0.5 + 0.5) ** 6
    gravel_zone = near * np.clip((yy - nb_top - 14) / 30, 0, 1)
    img = add(img, (90, 104, 120), 0.07 * rake * gravel_zone)

    for i, (sx, sy, rx) in enumerate([(392, 530, 34), (370, 492, 28), (394, 460, 24), (376, 432, 20)]):
        ry = rx * 0.42
        st = radial(h, w, sx * S, sy * S, rx * S, ry * S, 0.25)
        st = np.clip(st * 5, 0, 1)
        g = 52 + 6 * i
        img = blend(img, (g, g + 4, g + 12), 0.92 * st)
        img = add(img, (130, 150, 190), 0.16 * st * radial(h, w, (sx - rx * 0.25) * S, (sy - ry * 0.4) * S, rx * 0.8 * S, ry * 0.6 * S, 1.3))
        img = blend(img, (6, 8, 12), 0.35 * np.clip(radial(h, w, (sx + 3) * S, (sy + ry * 0.7) * S, rx * 1.05 * S, ry * 0.7 * S, 0.5) - st, 0, 1))

    for y in (by, fy):
        for x in COLS:
            sc = 0.85 if y == by else 1.0
            m = radial(h, w, x * S, (y + 2) * S, 46 * sc * S, 12 * sc * S, 0.8)
            img = blend(img, (26, 20, 18), 0.75 * np.clip(m * 2, 0, 1))
            img = add(img, (70, 56, 48), 0.10 * radial(h, w, x * S, (y - 1) * S, 32 * sc * S, 6 * sc * S, 1.0))

    def maple(d, s):
        pts = [(-10, 70), (60, 62), (120, 74), (180, 66), (240, 84)]
        for i in range(len(pts) - 1):
            wdt = 10 - i * 2
            d.line([(pts[i][0] * s, pts[i][1] * s), (pts[i + 1][0] * s, pts[i + 1][1] * s)], fill=255, width=int(wdt * s))
        d.line([(60 * s, 62 * s), (110 * s, 30 * s)], fill=255, width=int(4 * s))
        d.line([(150 * s, 70 * s), (190 * s, 108 * s)], fill=255, width=int(3 * s))
    br = mask_from(maple, w, h, 1, unit=S)
    img = blend(img, (12, 10, 16), br)
    lr = random.Random(5)
    leaves = Image.new('L', (w, h), 0)
    leaf_col = Image.new('L', (w, h), 0)
    ld = ImageDraw.Draw(leaves); lc = ImageDraw.Draw(leaf_col)
    for _ in range(110):
        t = lr.random()
        bx = lr.uniform(-10, 250); by = 70 + 12 * math.sin(bx / 50) + lr.uniform(-34, 48)
        r = lr.uniform(5, 9)
        ang = lr.uniform(0, 2 * math.pi)
        poly = []
        for k in range(10):
            a = ang + k * math.pi / 5
            rr = r if k % 2 == 0 else r * 0.45
            poly.append(((bx + rr * math.cos(a)) * S, (by + rr * math.sin(a)) * S))
        ld.polygon(poly, fill=255)
        lc.polygon(poly, fill=int(80 + 175 * lr.random()))
    lm = np.asarray(leaves, np.float32) / 255
    lcv = np.asarray(leaf_col, np.float32) / 255
    leafc = np.stack([lerp(44, 120, lcv), lerp(12, 34, lcv), lerp(22, 36, lcv)], -1)
    img = img * (1 - lm[..., None] * 0.92) + leafc * lm[..., None] * 0.92
    for bx in [918, 942, 958]:
        def bamboo(d, s, bx=bx):
            d.rectangle([(bx - 6) * s, -10, (bx + 6) * s, 248 * s], fill=255)
        bm = mask_from(bamboo, w, h, 1, unit=S)
        img = blend(img, (18, 38, 34), 0.96 * bm)
        img = add(img, (80, 150, 120), 0.10 * bm * radial(h, w, (bx - 3) * S, 120 * S, 4 * S, 200 * S, 1))
        for ny in range(30, 248, 46):
            nm = mask_from(lambda d, s: d.rectangle([(bx - 7) * s, ny * s, (bx + 7) * s, (ny + 2) * s], fill=255), w, h, 1, unit=S)
            img = blend(img, (10, 22, 20), 0.9 * nm)

    ys = np.linspace(0, 1, h)[:, None]
    top = np.clip(1 - ys / 0.16, 0, 1) * 0.50
    img = blend(img, (0, 0, 0), np.repeat(top, w, 1))
    bot = np.clip((ys - 0.80) / 0.20, 0, 1) * 0.45
    img = blend(img, (5, 5, 10), np.repeat(bot, w, 1))
    vig = 1 - radial(h, w, w / 2, h * 0.52, w * 0.78, h * 0.95, 0.9)
    img = blend(img, (0, 0, 0), 0.45 * vig)

    out = np_img(img).resize((W, H), Image.LANCZOS)
    arr = np.asarray(out, np.float32)
    arr += (np.random.default_rng(3).random(arr.shape[:2])[..., None] - 0.5) * 2.0
    return np_img(arr)


def blurred(img, scale=0.5, radius=6):
    small = img.resize((int(img.width * scale), int(img.height * scale)), Image.LANCZOS)
    small = small.filter(ImageFilter.GaussianBlur(radius * scale))
    arr = np.asarray(small, np.float32) * 0.78
    return np_img(arr)


def rgba_from(alpha, rgb=(255, 255, 255)):
    a = np.clip(alpha * 255, 0, 255).astype(np.uint8)
    h, w = a.shape
    if isinstance(rgb, np.ndarray):
        c = np.clip(rgb, 0, 255).astype(np.uint8)
    else:
        c = np.zeros((h, w, 3), np.uint8); c[:] = rgb
    return Image.fromarray(np.dstack([c, a]), 'RGBA')


def spr_glow(n):
    return rgba_from(radial(n, n, n / 2 - .5, n / 2 - .5, n / 2, None, 2.2))


def spr_disc(n):
    m = mask_from(lambda d, s: d.ellipse([1 * s, 1 * s, (n - 1) * s, (n - 1) * s], fill=255), n, n, 4)
    return rgba_from(m)


def spr_ring(n, width):
    def f(d, s):
        d.ellipse([1 * s, 1 * s, (n - 1) * s, (n - 1) * s], fill=255)
        d.ellipse([(1 + width) * s, (1 + width) * s, (n - 1 - width) * s, (n - 1 - width) * s], fill=0)
    return rgba_from(mask_from(f, n, n, 4))


def spr_ellipse_ring(w, h, width):
    def f(d, s):
        d.ellipse([1 * s, 1 * s, (w - 1) * s, (h - 1) * s], fill=255)
        d.ellipse([(1 + width) * s, (1 + width * h / w) * s, (w - 1 - width) * s, (h - 1 - width * h / w) * s], fill=0)
    m = mask_from(f, w, h, 4)
    return rgba_from(m)


def spr_spark(n):
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    c = n / 2 - 0.5
    dx, dy = np.abs(xx - c) / (n / 2), np.abs(yy - c) / (n / 2)
    star = np.clip(1 - (dx * 8 * dy + dx + dy) * 1.1, 0, 1) ** 1.5
    core = radial(n, n, c, c, n * 0.18, None, 1.5)
    return rgba_from(np.clip(star + core, 0, 1))


def spr_rrect(n, r, line=None):
    def f(d, s):
        d.rounded_rectangle([0, 0, n * s - 1, n * s - 1], radius=r * s, fill=255)
        if line:
            d.rounded_rectangle([line * s, line * s, n * s - 1 - line * s, n * s - 1 - line * s], radius=(r - line) * s, fill=0)
    return rgba_from(mask_from(f, n, n, 4))


def shade_img(alpha, shade):
    rgb = np.repeat((shade * 255)[..., None], 3, 2)
    return rgba_from(alpha, rgb)


def petal_poly(cx, cy, ang, length, width, notch=0.0, tip=1.0, steps=40):
    pts = []
    for i in range(steps + 1):
        t = i / steps * math.pi
        x = length * (1 - math.cos(t)) / 2
        y = width * math.sin(t) * (math.sin(t / 2) ** 0.6 if tip >= 1 else math.sin(t) ** (1 / tip - 1 + 0.0001))
        pts.append((x, y))
    pts += [(x, -y) for (x, y) in reversed(pts)]
    if notch > 0:
        pts2 = []
        for (x, y) in pts:
            if x > length * 0.85:
                k = 1 - abs(y) / (width * 0.5 + 1e-6)
                if k > 0:
                    x -= notch * length * k
            pts2.append((x, y))
        pts = pts2
    ca, sa = math.cos(ang), math.sin(ang)
    return [(cx + x * ca - y * sa, cy + x * sa + y * ca) for (x, y) in pts]


def spr_flower(n, shape):
    ss = 4
    N = n * ss
    c = N / 2
    alpha = Image.new('L', (N, N), 0)
    shade = Image.new('L', (N, N), 0)
    da, ds = ImageDraw.Draw(alpha), ImageDraw.Draw(shade)
    R = N * 0.48
    layers = []
    if shape == 0:
        layers = [(5, 0.0, R, R * 0.36, 0.20, 1.0)]
    elif shape == 1:
        layers = [(16, 0.0, R, R * 0.12, 0.0, 1.0), (14, math.pi / 14, R * 0.74, R * 0.12, 0.0, 1.0)]
    elif shape == 2:
        layers = [(6, 0.0, R, R * 0.42, 0.0, 1.0), (6, math.pi / 6, R * 0.72, R * 0.36, 0.0, 1.0), (5, 0.3, R * 0.46, R * 0.28, 0.0, 1.0)]
    else:
        layers = [(6, 0.0, R, R * 0.24, 0.0, 0.5), (3, math.pi / 6, R * 0.2, R * 0.05, 0.0, 1.0)]
    for li, (cnt, off, length, width, notch, tip) in enumerate(layers):
        for k in range(cnt):
            ang = off + 2 * math.pi * k / cnt - math.pi / 2
            poly = petal_poly(c, c, ang, length, width, notch, tip)
            da.polygon(poly, fill=255)
            base = 150 + 40 * li
            ds.polygon(poly, fill=int(min(255, base + 30)))
            ds.line(poly + [poly[0]], fill=int(base - 50), width=ss * 2)
            ex = c + math.cos(ang) * length * 0.7; ey = c + math.sin(ang) * length * 0.7
            ds.line([(c, c), (ex, ey)], fill=int(base - 10), width=ss)
    a = np.asarray(alpha.resize((n, n), Image.LANCZOS), np.float32) / 255
    sh = np.asarray(shade.filter(ImageFilter.GaussianBlur(ss * 0.6)).resize((n, n), Image.LANCZOS), np.float32) / 255
    rad = 1 - radial(n, n, n / 2, n / 2, n * 0.5, None, 1.0)
    sh = np.clip(sh * (0.72 + 0.36 * rad) + 0.06, 0, 1)
    sh = np.where(a > 0.01, sh / np.maximum(a, 0.01), sh)
    return shade_img(a, np.clip(sh, 0, 1))


def spr_center(n):
    a = mask_from(lambda d, s: d.ellipse([n * 0.1 * s, n * 0.1 * s, n * 0.9 * s, n * 0.9 * s], fill=255), n, n, 4)
    rgb = np.zeros((n, n, 3), np.float32); rgb[:] = (226, 170, 72)
    rgb = blend(rgb, (255, 236, 170), radial(n, n, n * 0.4, n * 0.38, n * 0.35, None, 1.2))
    rng = random.Random(3)
    dots = np.zeros((n, n), np.float32)
    for _ in range(14):
        ang = rng.uniform(0, 2 * math.pi); rr = rng.uniform(0.15, 0.36) * n
        dots += radial(n, n, n / 2 + rr * math.cos(ang), n / 2 + rr * math.sin(ang), n * 0.07, None, 1)
    rgb = blend(rgb, (140, 80, 30), np.clip(dots, 0, 1) * 0.6)
    return rgba_from(a, rgb)


def spr_leaf(w, h):
    ss = 4
    def f(d, s):
        pts = []
        for i in range(41):
            t = i / 40
            x = t * (w - 2) * s + s
            y = (h / 2 - 1) * math.sin(math.pi * t) ** 0.8 * (1 - 0.25 * t) * s
            pts.append((x, h / 2 * s - y))
        pts += [(x, h * s - y) for (x, y) in reversed(pts)]
        d.polygon(pts, fill=255)
    a = mask_from(f, w, h, ss)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    shade = 0.78 + 0.22 * (yy < h / 2) - 0.12 * (xx / w)
    vein = np.clip(1 - np.abs(yy - h / 2 + 0.5) / 0.9, 0, 1) * (xx < w * 0.9)
    shade = shade + 0.18 * vein
    return shade_img(a, np.clip(shade, 0, 1))


def spr_stem(w, h):
    xx = np.linspace(-1, 1, w)[None, :]
    a = np.clip((1 - np.abs(xx)) * 1.8, 0, 1) * np.ones((h, 1))
    shade = np.clip(0.75 + 0.25 * (-xx), 0, 1) * np.ones((h, 1))
    return shade_img(a, shade)


def spr_bud(w, h):
    a = mask_from(lambda d, s: d.polygon(petal_poly(w / 2 * s, (h - 2) * s, -math.pi / 2, (h - 4) * s, w * 0.42 * s, 0, 0.6), fill=255), w, h, 4)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    shade = 0.7 + 0.3 * (1 - np.abs(xx - w * 0.42) / w) - 0.1 * yy / h
    return shade_img(a, np.clip(shade, 0, 1))


def spr_sepal(w, h):
    def f(d, s):
        for ang in (-2.2, -1.57, -0.94):
            d.polygon(petal_poly(w / 2 * s, h * s, ang, h * 0.95 * s, w * 0.18 * s, 0, 0.5), fill=255)
    a = mask_from(f, w, h, 4)
    return shade_img(a, np.full((h, w), 0.9, np.float32))


def spr_mound(w, h):
    a = mask_from(lambda d, s: d.ellipse([2 * s, 2 * s, (w - 2) * s, (h * 1.8) * s], fill=255), w, h, 4)
    rgb = np.zeros((h, w, 3), np.float32); rgb[:] = (62, 46, 38)
    rgb = blend(rgb, (104, 82, 66), radial(h, w, w * 0.42, h * 0.3, w * 0.4, h * 0.6, 1.4))
    return rgba_from(a, rgb)


def spr_seed(w, h):
    a = mask_from(lambda d, s: d.ellipse([1 * s, 1 * s, (w - 1) * s, (h - 1) * s], fill=255), w, h, 4)
    rgb = np.zeros((h, w, 3), np.float32); rgb[:] = (150, 110, 70)
    rgb = blend(rgb, (235, 204, 151), radial(h, w, w * 0.35, h * 0.35, w * 0.4, h * 0.4, 1.2))
    return rgba_from(a, rgb)


def spr_drop(w, h):
    a = mask_from(lambda d, s: d.polygon(petal_poly(w / 2 * s, (h - 1) * s, -math.pi / 2, (h - 2) * s, w * 0.48 * s, 0, 0.55), fill=255), w, h, 4)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    rgb = np.zeros((h, w, 3), np.float32); rgb[:] = SKY_GLOW
    rgb = blend(rgb, (255, 255, 255), radial(h, w, w * 0.38, h * 0.62, w * 0.18, h * 0.12, 1))
    return rgba_from(a * 0.9, rgb)


def spr_petal(w, h):
    a = mask_from(lambda d, s: d.polygon(petal_poly(1 * s, h / 2 * s, 0, (w - 2) * s, h * 0.5 * s, 0.22, 1.0), fill=255), w, h, 4)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    shade = 0.78 + 0.22 * xx / w
    return shade_img(a, shade)


def spr_ray(w, h):
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    t = yy / h
    half = (0.08 + 0.92 * (1 - t)) * w / 2
    a = np.clip(1 - np.abs(xx - w / 2 + 0.5) / np.maximum(half, 0.5), 0, 1) ** 1.5
    a *= np.clip(t * 1.6, 0, 1) * np.clip((1 - t) * 6, 0, 1)
    return rgba_from(a)


def spr_shadow(w, h):
    return rgba_from(0.85 * radial(h, w, w / 2, h / 2, w / 2, h / 2, 1.3), (0, 0, 0))


def load_font(path, size, weight=None):
    f = ImageFont.truetype(path, size, layout_engine=ImageFont.Layout.RAQM)
    if weight is not None:
        try:
            axes = f.get_variation_axes()
            f.set_variation_by_axes([weight if a['name'] in (b'Weight', 'Weight') else a['default'] for a in axes])
        except Exception:
            pass
    return f


def spr_seal(n, glyph, font_path):
    ss = 4
    N = n * ss
    im = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    pad = N * 0.08
    box = [pad, pad, N - pad, N - pad]
    m = Image.new('L', (N, N), 0)
    ImageDraw.Draw(m).rounded_rectangle(box, radius=(N - 2 * pad) * 0.14, fill=255)
    grad = np.asarray(Image.fromarray(vgrad(N, N, [(0, SEAL_TOP), (1, SEAL_BOT)]).astype(np.uint8)), np.uint8)
    fill = Image.fromarray(grad).convert('RGBA'); fill.putalpha(m)
    im.alpha_composite(fill)
    d = ImageDraw.Draw(im)
    inset = (N - 2 * pad) * 0.07
    d.rounded_rectangle([pad + inset, pad + inset, N - pad - inset, N - pad - inset], radius=(N - 2 * pad) * 0.10,
                        outline=(255, 244, 236, 140), width=max(1, int(ss * 0.9 * n / 48)))
    f = ImageFont.truetype(font_path, int((N - 2 * pad) * 0.6))
    d.text((N / 2, N / 2 + N * 0.01), glyph, font=f, fill=SEAL_GLYPH + (255,), anchor='mm')
    im = im.rotate(3, resample=Image.BICUBIC)
    return im.resize((n, n), Image.LANCZOS)


def spr_button(n, kind, font_path=None, label=None, w=None):
    ss = 4
    if kind in ('pill', 'tab'):
        Wd = w; Hd = n
    else:
        Wd = Hd = n
    Wn, Hn = Wd * ss, Hd * ss
    im = Image.new('RGBA', (Wn, Hn), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    lw = max(2, int(ss * 1.2 * n / 32))
    sym = INK + (255,)
    if kind in ('pill', 'tab'):
        r = Hn / 2 if kind == 'pill' else Hn * 0.3
        d.rounded_rectangle([1, 1, Wn - 2, Hn - 2], radius=r, fill=(11, 11, 20, 200), outline=(255, 255, 255, 70), width=lw // 2 + 1)
        f = ImageFont.truetype(font_path, int(Hn * (0.46 if kind == 'pill' else 0.62)))
        d.text((Wn / 2, Hn / 2), label, font=f, fill=sym, anchor='mm')
    else:
        d.ellipse([1, 1, Wn - 2, Hn - 2], fill=(11, 11, 20, 200), outline=(255, 255, 255, 70), width=lw // 2 + 1)
        c = Wn / 2; r = Wn * 0.22
        if kind == 'circle':
            d.ellipse([c - r, c - r, c + r, c + r], outline=sym, width=lw)
        elif kind == 'cross':
            d.line([(c - r, c - r), (c + r, c + r)], fill=sym, width=lw)
            d.line([(c - r, c + r), (c + r, c - r)], fill=sym, width=lw)
        elif kind == 'triangle':
            pts = [(c, c - r * 1.05), (c + r * 1.0, c + r * 0.72), (c - r * 1.0, c + r * 0.72)]
            d.line(pts + [pts[0]], fill=sym, width=lw, joint='curve')
        elif kind == 'square':
            d.rectangle([c - r * 0.85, c - r * 0.85, c + r * 0.85, c + r * 0.85], outline=sym, width=lw)
        elif kind == 'letter':
            f = ImageFont.truetype(font_path, int(Hn * 0.56))
            d.text((Wn / 2, Hn / 2 + Hn * 0.02), label, font=f, fill=sym, anchor='mm')
        elif kind == 'dpad':
            a = r * 0.55
            for (dx, dy) in [(0, -1), (0, 1), (-1, 0), (1, 0)]:
                cx, cy = c + dx * r * 1.05, c + dy * r * 1.05
                if dx == 0:
                    d.polygon([(cx, cy + dy * a), (cx - a, cy - dy * a * 0.6), (cx + a, cy - dy * a * 0.6)], fill=sym)
                else:
                    d.polygon([(cx + dx * a, cy), (cx - dx * a * 0.6, cy - a), (cx - dx * a * 0.6, cy + a)], fill=sym)
    return im.resize((Wd, Hd), Image.LANCZOS)


def nro_icon(bg, font_path, n=256):
    h = bg.height
    side = h
    x0 = int(bg.width * 0.62) - side // 2
    x0 = max(0, min(bg.width - side, x0))
    im = bg.crop((x0, 0, x0 + side, side)).convert('RGBA').resize((n * 2, n * 2), Image.LANCZOS)
    glow = spr_glow(n * 2)
    tint = Image.new('RGBA', glow.size, (246, 184, 200, 0))
    tint.putalpha(glow.getchannel('A').point(lambda v: v * 120 // 255))
    im.alpha_composite(tint, (0, int(n * 0.1)))
    fl = spr_flower(int(n * 1.15), 0)
    pink = ImageChops.multiply(fl.convert('RGB'), Image.new('RGB', fl.size, (246, 184, 200)))
    pink.putalpha(fl.getchannel('A'))
    im.alpha_composite(pink, ((n * 2 - fl.width) // 2, int(n * 0.55)))
    c = spr_center(int(n * 0.36))
    im.alpha_composite(c, ((n * 2 - c.width) // 2, int(n * 0.55) + (fl.height - c.height) // 2))
    seal = spr_seal(int(n * 0.62), '庭', font_path)
    im.alpha_composite(seal, (int(n * 0.16), int(n * 0.16)))
    return im.resize((n, n), Image.LANCZOS)
