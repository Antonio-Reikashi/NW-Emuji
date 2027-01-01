/* Word Garden - thin drawing layer on SDL2.
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#include "gfx.h"
#include "gen_assets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

SDL_Renderer *R;
float GS = 1.0f;
Atlas A_SPR, A_BG, A_JP, A_LANG;

static int rd16(const unsigned char *p) { return (short)(p[0] | (p[1] << 8)); }

int atlas_load(Atlas *a, const char *path)
{
    memset(a, 0, sizeof(*a));
    FILE *f = fopen(path, "rb");
    if (!f) { SDL_Log("atlas: cannot open %s", path); return 0; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = (unsigned char *)malloc(len);
    if (!buf || fread(buf, 1, len, f) != (size_t)len) { fclose(f); free(buf); return 0; }
    fclose(f);
    if (memcmp(buf, "WGA1", 4) != 0) { free(buf); return 0; }
    a->bpp = buf[4];
    a->npages = rd16(buf + 6);
    a->n = rd16(buf + 8);
    size_t off = 10;
    for (int p = 0; p < a->npages && p < ATLAS_MAX_PAGES; p++) {
        int w = rd16(buf + off) & 0xffff, h = rd16(buf + off + 2) & 0xffff;
        off += 4;
        Uint32 *px = (Uint32 *)malloc((size_t)w * h * 4);
        if (a->bpp == 1) {
            for (int i = 0; i < w * h; i++) {
                Uint32 al = buf[off + i];
                ((unsigned char *)px)[i * 4 + 0] = 255;
                ((unsigned char *)px)[i * 4 + 1] = 255;
                ((unsigned char *)px)[i * 4 + 2] = 255;
                ((unsigned char *)px)[i * 4 + 3] = (unsigned char)al;
            }
        } else {
            memcpy(px, buf + off, (size_t)w * h * 4);
        }
        off += (size_t)w * h * a->bpp;
        SDL_Texture *t = SDL_CreateTexture(R, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
        if (t) {
            SDL_UpdateTexture(t, NULL, px, w * 4);
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
        } else {
            SDL_Log("atlas: texture %dx%d failed: %s", w, h, SDL_GetError());
        }
        a->pages[p] = t;
        free(px);
    }
    a->e = (short *)malloc(sizeof(short) * 10 * a->n);
    for (int i = 0; i < a->n * 10; i++) a->e[i] = (short)rd16(buf + off + i * 2);
    free(buf);
    return 1;
}

void atlas_free(Atlas *a)
{
    for (int p = 0; p < a->npages && p < ATLAS_MAX_PAGES; p++)
        if (a->pages[p]) SDL_DestroyTexture(a->pages[p]);
    free(a->e);
    memset(a, 0, sizeof(*a));
}

static SDL_Texture *prep(const Atlas *a, const short *e, Col c, int additive)
{
    SDL_Texture *t = a->pages[e[0]];
    if (!t) return NULL;
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    SDL_SetTextureBlendMode(t, additive ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
    return t;
}

void spr(int id, float x, float y, float sx, float sy, float rot, Col c, int additive)
{
    if (id < 0 || id >= A_SPR.n || c.a == 0) return;
    const short *e = A_SPR.e + id * 10;
    SDL_Texture *t = prep(&A_SPR, e, c, additive);
    if (!t) return;
    SDL_Rect src = {e[1], e[2], e[3], e[4]};
    float pvx = e[5] / 4.0f * sx, pvy = e[6] / 4.0f * sy;
    SDL_FRect dst = {x * GS - pvx, y * GS - pvy, e[3] * sx, e[4] * sy};
    SDL_FPoint ctr = {pvx, pvy};
    if (rot != 0.0f)
        SDL_RenderCopyExF(R, t, &src, &dst, rot, &ctr, SDL_FLIP_NONE);
    else
        SDL_RenderCopyF(R, t, &src, &dst);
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
    SDL_Texture *t = prep(a, e, c, 0);
    if (!t) return;
    float adv = e[7] / 4.0f * scale;
    float nx = x * GS - (align == 1 ? adv * 0.5f : align == 2 ? adv : 0.0f);
    float ny = y * GS;
    SDL_Rect src = {e[1], e[2], e[3], e[4]};
    SDL_FRect dst = {nx + e[5] * scale, ny + e[6] * scale, e[3] * scale, e[4] * scale};
    if (scale == 1.0f) { dst.x = floorf(dst.x + 0.5f); dst.y = floorf(dst.y + 0.5f); }
    SDL_RenderCopyF(R, t, &src, &dst);
}

void txt_mid(const Atlas *a, int id, float x, float cy, int align, Col c, float scale, float size)
{
    if (GS < 1.0f && id >= 0 && id < a->n) size = (a->e[id * 10 + 8] + a->e[id * 10 + 9]) / 1.448f / GS;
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
    const short *e = A_SPR.e + SPR_DISC * 10;
    SDL_Texture *t = A_SPR.pages[e[0]];
    if (!t) return;
    int tw, th;
    SDL_QueryTexture(t, NULL, NULL, &tw, &th);
    float u = (e[1] + e[3] * 0.5f) / tw, v = (e[2] + e[4] * 0.5f) / th;
    SDL_SetTextureColorMod(t, 255, 255, 255);
    SDL_SetTextureAlphaMod(t, 255);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_Vertex vx[4];
    float X = x * GS, Y = y * GS, W = w * GS, H = h * GS;
    Col cs[4] = {c0, c1, c2, c3};
    float px[4] = {X, X + W, X + W, X}, py[4] = {Y, Y, Y + H, Y + H};
    for (int i = 0; i < 4; i++) {
        vx[i].position.x = px[i]; vx[i].position.y = py[i];
        vx[i].color.r = cs[i].r; vx[i].color.g = cs[i].g; vx[i].color.b = cs[i].b; vx[i].color.a = cs[i].a;
        vx[i].tex_coord.x = u; vx[i].tex_coord.y = v;
    }
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(R, t, vx, 4, idx, 6);
}

void rect(float x, float y, float w, float h, Col c) { quad(x, y, w, h, c, c, c, c); }
void grad_v(float x, float y, float w, float h, Col t, Col b) { quad(x, y, w, h, t, t, b, b); }
void grad_h(float x, float y, float w, float h, Col l, Col r) { quad(x, y, w, h, l, r, r, l); }

static void nine(int id, float x, float y, float w, float h, float r, Col c)
{
    const short *e = A_SPR.e + id * 10;
    SDL_Texture *t = prep(&A_SPR, e, c, 0);
    if (!t) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int sx = e[1], sy = e[2], q = e[3] / 2;
    float X = x * GS, Y = y * GS, W = w * GS, H = h * GS, Q = r * GS;
    SDL_Rect s; SDL_FRect d;
#define NS(a, b, c_, d_, ex, ey, ew, eh) do { s.x = (a); s.y = (b); s.w = (c_); s.h = (d_); d.x = (ex); d.y = (ey); d.w = (ew); d.h = (eh); if (d.w > 0 && d.h > 0) SDL_RenderCopyF(R, t, &s, &d); } while (0)
    NS(sx, sy, q, q, X, Y, Q, Q);
    NS(sx + q, sy, q, q, X + W - Q, Y, Q, Q);
    NS(sx, sy + q, q, q, X, Y + H - Q, Q, Q);
    NS(sx + q, sy + q, q, q, X + W - Q, Y + H - Q, Q, Q);
    NS(sx + q - 1, sy, 2, q, X + Q, Y, W - 2 * Q, Q);
    NS(sx + q - 1, sy + q, 2, q, X + Q, Y + H - Q, W - 2 * Q, Q);
    NS(sx, sy + q - 1, q, 2, X, Y + Q, Q, H - 2 * Q);
    NS(sx + q, sy + q - 1, q, 2, X + W - Q, Y + Q, Q, H - 2 * Q);
    NS(sx + q - 1, sy + q - 1, 2, 2, X + Q, Y + Q, W - 2 * Q, H - 2 * Q);
#undef NS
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
    SDL_Texture *t = prep(&A_BG, e, c, 0);
    if (!t) return;
    SDL_Rect src = {e[1], e[2], e[3], e[4]};
    SDL_FRect dst = {0, 0, 960 * GS, 544 * GS};
    SDL_RenderCopyF(R, t, &src, &dst);
}
