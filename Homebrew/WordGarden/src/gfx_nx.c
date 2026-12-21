// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gfx.h"
#include "gen_assets_switch.h"
#include "nxk.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

float GS = 1.0f;
Atlas A_SPR, A_BG, A_JP, A_LANG;

int atlas_load(Atlas *a, const char *path)
{
    NkAtlas t;
    memset(a, 0, sizeof(*a));
    if (!nk_atlas_load(&t, path)) return 0;
    a->npages = t.npages;
    a->bpp = t.bpp;
    a->n = t.n;
    for (int i = 0; i < ATLAS_MAX_PAGES; i++) a->pages[i] = i < t.npages ? t.tex[i] : -1;
    a->e = t.e;
    return 1;
}

void atlas_free(Atlas *a)
{
    for (int p = 0; p < a->npages && p < ATLAS_MAX_PAGES; p++) nk_tex_free(a->pages[p]);
    free(a->e);
    memset(a, 0, sizeof(*a));
}

static NkCol nc(Col c) { NkCol k = {c.r, c.g, c.b, c.a}; return k; }

static void blit(const Atlas *a, const short *e, float sx0, float sy0, float sw, float sh, float x, float y, float w, float h,
                 float rot, float px, float py, Col c, int additive)
{
    float xy[8] = {x, y, x + w, y, x + w, y + h, x, y + h};
    if (rot != 0.0f) {
        float r = rot * 3.14159265f / 180.0f, cs = cosf(r), sn = sinf(r);
        for (int i = 0; i < 4; i++) {
            float dx = xy[i * 2] - px, dy = xy[i * 2 + 1] - py;
            xy[i * 2] = px + dx * cs - dy * sn;
            xy[i * 2 + 1] = py + dx * sn + dy * cs;
        }
    }
    float uv[8] = {sx0, sy0, sx0 + sw, sy0, sx0 + sw, sy0 + sh, sx0, sy0 + sh};
    NkCol k = nc(c);
    nk_quad(a->pages[e[0]], xy, uv, &k, 1, additive ? NK_ADD : NK_ALPHA);
}

void spr(int id, float x, float y, float sx, float sy, float rot, Col c, int additive)
{
    if (id < 0 || id >= A_SPR.n || c.a == 0) return;
    const short *e = A_SPR.e + id * 10;
    float pvx = e[5] / 4.0f * sx, pvy = e[6] / 4.0f * sy;
    float X = x * GS, Y = y * GS;
    blit(&A_SPR, e, e[1], e[2], e[3], e[4], X - pvx, Y - pvy, e[3] * sx, e[4] * sy, rot, X, Y, c, additive);
}

float spr_w(int id) { return A_SPR.e[id * 10 + 3] / GS; }
float spr_h(int id) { return A_SPR.e[id * 10 + 4] / GS; }

float txt_w(const Atlas *a, int id)
{
    if (id < 0 || id >= a->n) return 0;
    return a->e[id * 10 + 7] / 4.0f / GS;
}

void txt(const Atlas *a, int id, float x, float y, int align, Col c, float scale)
{
    if (id < 0 || id >= a->n || c.a == 0) return;
    const short *e = a->e + id * 10;
    float adv = e[7] / 4.0f * scale;
    float nx = x * GS - (align == 1 ? adv * 0.5f : align == 2 ? adv : 0.0f);
    float ny = y * GS;
    float dx = nx + e[5] * scale, dy = ny + e[6] * scale;
    if (scale == 1.0f) { dx = floorf(dx + 0.5f); dy = floorf(dy + 0.5f); }
    blit(a, e, e[1], e[2], e[3], e[4], dx, dy, e[3] * scale, e[4] * scale, 0, 0, 0, c, 0);
}

void txt_mid(const Atlas *a, int id, float x, float cy, int align, Col c, float scale, float size)
{
    txt(a, id, x, cy + size * scale * 0.36f, align, c, scale);
}

void txt_box(const Atlas *a, int id, float x, float cy, int align, Col c, float scale)
{
    if (id < 0 || id >= a->n) return;
    const short *e = a->e + id * 10;
    float top = cy - e[4] * scale / GS * 0.5f;
    txt(a, id, x, top - e[6] * scale / GS, align, c, scale);
}

float txt_img_h(const Atlas *a, int id) { return (id < 0 || id >= a->n) ? 0 : a->e[id * 10 + 4] / GS; }

void txt_fit(const Atlas *a, int id, float x, float cy, int align, Col c, float size, float maxw)
{
    float w = txt_w(a, id);
    float s = (w > maxw && w > 0) ? maxw / w : 1.0f;
    txt_mid(a, id, x, cy, align, c, s, size);
}

static void quad(float x, float y, float w, float h, Col c0, Col c1, Col c2, Col c3)
{
    float X = x * GS, Y = y * GS, W = w * GS, H = h * GS;
    float xy[8] = {X, Y, X + W, Y, X + W, Y + H, X, Y + H};
    float uv[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    NkCol k[4] = {nc(c0), nc(c1), nc(c2), nc(c3)};
    nk_quad(nk_white(), xy, uv, k, 4, NK_ALPHA);
}

void rect(float x, float y, float w, float h, Col c) { if (c.a) quad(x, y, w, h, c, c, c, c); }
void grad_v(float x, float y, float w, float h, Col t, Col b) { quad(x, y, w, h, t, t, b, b); }
void grad_h(float x, float y, float w, float h, Col l, Col r) { quad(x, y, w, h, l, r, r, l); }

static void nine(int id, float x, float y, float w, float h, float r, Col c)
{
    const short *e = A_SPR.e + id * 10;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    float sx = e[1], sy = e[2], q = e[3] / 2.0f;
    float X = x * GS, Y = y * GS, W = w * GS, H = h * GS, Q = r * GS;
    const float U[4] = {sx, sx + q - 1, sx + q + 1, sx + 2 * q};
    const float V[4] = {sy, sy + q - 1, sy + q + 1, sy + 2 * q};
    const float XS[4] = {X, X + Q, X + W - Q, X + W};
    const float YS[4] = {Y, Y + Q, Y + H - Q, Y + H};
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            if (XS[i + 1] > XS[i] && YS[j + 1] > YS[j])
                blit(&A_SPR, e, U[i], V[j], U[i + 1] - U[i], V[j + 1] - V[j], XS[i], YS[j], XS[i + 1] - XS[i], YS[j + 1] - YS[j], 0, 0, 0, c, 0);
}

void rrect(float x, float y, float w, float h, float r, Col c) { if (c.a) nine(SPR_DISC, x, y, w, h, r, c); }
void rrect_line(float x, float y, float w, float h, float r, Col c) { if (c.a) nine(SPR_RING, x, y, w, h, r, c); }

void panel(float x, float y, float w, float h, float r, float alpha)
{
    rrect(x + 2, y + 6, w, h, r, C4(0, 0, 0, (int)(90 * alpha)));
    rrect(x, y, w, h, r, C4(22, 32, 46, (int)(250 * alpha)));
    grad_v(x + r * 0.5f, y + 1, w - r, h * 0.35f, C4(255, 255, 255, (int)(10 * alpha)), C4(255, 255, 255, 0));
    rrect_line(x, y, w, h, r, C4(255, 255, 255, (int)(34 * alpha)));
}

void bg_draw(int which, Col c)
{
    const short *e = A_BG.e + which * 10;
    blit(&A_BG, e, e[1], e[2], e[3], e[4], 0, 0, 960 * GS, 544 * GS, 0, 0, 0, c, 0);
}
