/* Word Garden (言葉の庭) - a calm Japanese vocabulary garden.
 * Copyright (C) 2026 Nihongo Wayfinder.
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of the
 * GNU General Public License as published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version. See LICENSE. */
#include "gfx.h"
#include "platform.h"
#ifdef __SWITCH__
#include "gen_assets_switch.h"
#else
#include "gen_assets.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

#define PI 3.14159265f
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float smooth(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
static float ease_out(float t) { t = clampf(t, 0, 1); return 1 - (1 - t) * (1 - t) * (1 - t); }
static float frand(void) { return (float)rand() / (float)RAND_MAX; }
static float frange(float a, float b) { return a + (b - a) * frand(); }

static const Col INK = {247, 242, 235, 255}, MUTED = {181, 173, 185, 255}, GOLD = {235, 204, 151, 255};
static const Col WHITE = {255, 255, 255, 255}, JADE = {143, 224, 200, 255}, SEALRED = {212, 65, 47, 255};
static const Col STEM = {74, 140, 98, 255}, LEAF1 = {96, 168, 112, 255}, LEAF2 = {70, 134, 92, 255};
static const Col FIREFLY = {214, 255, 160, 255};

enum { SC_TITLE, SC_GARDEN, SC_HERB };
enum { OV_NONE, OV_CARD, OV_QUIZ, OV_GROW, OV_BLOOM, OV_MENU, OV_CONFIRM };
enum { Q_MEANING, Q_READING, Q_WORD };

static Options opt;
static int scene = SC_TITLE, ov = OV_NONE;
static float scene_t, ov_t, ov_a, T;
static int ov_closing, ov_next;
static unsigned char stage[WORD_COUNT];
static float growv[WORD_COUNT], pop[WORD_COUNT];
static int lang = LANG_EN, lang_pref = -1;
static int bed, focus;
static float bedx;
static int save_enabled = 1, showcase;
static float toast_t = -1; static int toast_str;
static float lr_hold;

static unsigned held, prevb, pressed;
static float rep_t;

static int card_word, card_review;
static int q_word, q_type, q_choice[4], q_sel, q_answered, q_ok;
static float q_shake;
static int g_word; static float g_from, g_to;
static int b_word;
static int m_sel, c_sel;
static int h_sel;
static int tour_step = -1; static float tour_t;
#ifdef __SWITCH__
#include "game_switch.h"
#endif

typedef struct { float x, y, vx, vy, g, drag, t, life, rot, vr, s0, s1; Col c; short sp; char add, alive; } Part;
#define NPART 320
static Part P[NPART];

static Part *part_new(void)
{
    for (int i = 0; i < NPART; i++) if (!P[i].alive) { memset(&P[i], 0, sizeof(Part)); P[i].alive = 1; return &P[i]; }
    return NULL;
}

static void parts_update(float dt)
{
    for (int i = 0; i < NPART; i++) {
        Part *p = &P[i];
        if (!p->alive) continue;
        p->t += dt;
        if (p->t >= p->life) { p->alive = 0; continue; }
        float d = 1.0f / (1.0f + p->drag * dt);
        p->vx *= d; p->vy = p->vy * d + p->g * dt;
        p->x += p->vx * dt; p->y += p->vy * dt; p->rot += p->vr * dt;
    }
}

static void parts_draw(void)
{
    for (int i = 0; i < NPART; i++) {
        Part *p = &P[i];
        if (!p->alive) continue;
        float k = p->t / p->life;
        float a = (1 - smooth(0.6f, 1.0f, k)) * smooth(0.0f, 0.06f, k);
        float s = p->s0 + (p->s1 - p->s0) * k;
        spr(p->sp, p->x, p->y, s, s, p->rot, CA(p->c, a), p->add);
    }
}

static void burst(float x, float y, Col c, int petals, int sparks, float power)
{
    for (int i = 0; i < petals; i++) {
        Part *p = part_new(); if (!p) break;
        float a = frange(0, 2 * PI), v = frange(60, 260) * power;
        p->x = x; p->y = y; p->vx = cosf(a) * v; p->vy = sinf(a) * v - 60 * power; p->g = 70; p->drag = 1.6f;
        p->life = frange(1.6f, 2.8f); p->rot = frange(0, 360); p->vr = frange(-260, 260);
        p->s0 = p->s1 = frange(0.7f, 1.3f) * power; p->sp = SPR_PETAL;
        Col cc = c; float m = frange(0.85f, 1.1f);
        cc.r = (Uint8)clampf(cc.r * m, 0, 255); cc.g = (Uint8)clampf(cc.g * m, 0, 255); cc.b = (Uint8)clampf(cc.b * m, 0, 255);
        p->c = cc;
    }
    for (int i = 0; i < sparks; i++) {
        Part *p = part_new(); if (!p) break;
        float a = frange(0, 2 * PI), v = frange(30, 200) * power;
        p->x = x; p->y = y; p->vx = cosf(a) * v; p->vy = sinf(a) * v; p->g = -10; p->drag = 2.0f;
        p->life = frange(0.8f, 1.8f); p->rot = frange(0, 90); p->vr = frange(-90, 90);
        p->s0 = frange(0.5f, 1.0f) * power; p->s1 = 0.1f; p->sp = SPR_SPARK; p->add = 1; p->c = GOLD;
    }
}

typedef struct { float x, y, ph, sp, r; } Fly;
static Fly flies[16];
typedef struct { float x, y, vx, vy, rot, vr, ph, s; } Petal;
static Petal petals[12];
typedef struct { float x, y, t, life, s; } Ripple;
static Ripple ripples[6];
static float ripple_clock;
typedef struct { float x, y, ph, s; } Star;
static Star stars[14];

static void ambient_init(void)
{
    for (int i = 0; i < 16; i++) { flies[i].x = frange(20, 940); flies[i].y = frange(220, 520); flies[i].ph = frange(0, 6.28f); flies[i].sp = frange(0.25f, 0.6f); flies[i].r = frange(18, 46); }
    for (int i = 0; i < 12; i++) { petals[i].x = frange(0, 960); petals[i].y = frange(-40, 544); petals[i].vx = frange(10, 26); petals[i].vy = frange(16, 30); petals[i].rot = frange(0, 360); petals[i].vr = frange(-60, 60); petals[i].ph = frange(0, 6.28f); petals[i].s = frange(0.42f, 0.72f); }
    for (int i = 0; i < 14; i++) { stars[i].x = frange(260, 900); stars[i].y = frange(56, 190); stars[i].ph = frange(0, 6.28f); stars[i].s = frange(0.25f, 0.5f); }
}

static void ambient_update(float dt)
{
    for (int i = 0; i < 12; i++) {
        Petal *p = &petals[i];
        p->x += (p->vx + sinf(T * 0.8f + p->ph) * 14) * dt; p->y += p->vy * dt; p->rot += p->vr * dt;
        if (p->y > 560 || p->x > 980) { p->x = frange(-60, 700); p->y = -20; }
    }
    ripple_clock -= dt;
    if (ripple_clock <= 0) {
        ripple_clock = frange(0.5f, 1.2f);
        for (int i = 0; i < 6; i++) if (ripples[i].t >= ripples[i].life) {
            ripples[i].x = frange(80, 880); ripples[i].y = frange(LAYOUT_POND_TOP + 14, LAYOUT_POND_BOT - 12);
            ripples[i].t = 0; ripples[i].life = frange(2.2f, 3.4f); ripples[i].s = frange(0.4f, 0.8f); break;
        }
    }
    for (int i = 0; i < 6; i++) if (ripples[i].t < ripples[i].life) ripples[i].t += dt;
}

static void ambient_back(void)
{
    for (int i = 0; i < 14; i++) {
        float a = 0.5f + 0.5f * sinf(T * 1.7f + stars[i].ph * 3);
        spr(SPR_SPARK, stars[i].x, stars[i].y, stars[i].s * (0.6f + 0.4f * a), stars[i].s * (0.6f + 0.4f * a), 0, C4(220, 230, 255, (int)(200 * a * a)), 1);
    }
    for (int i = 0; i < 8; i++) {
        float y = LAYOUT_POND_TOP + 12 + i * 12.0f;
        float w = 1.1f + 0.5f * sinf(T * 1.3f + i * 1.7f) - i * 0.06f;
        float x = LAYOUT_MOON_X + sinf(T * 0.9f + i) * 6;
        spr(SPR_GLOW, x, y, w, 0.09f, 0, C4(200, 222, 255, (int)(70 + 40 * sinf(T * 2.1f + i * 2.3f))), 1);
    }
    float fl = 0.85f + 0.1f * sinf(T * 7.3f) + 0.05f * sinf(T * 13.1f);
    spr(SPR_GLOW, LAYOUT_LANTERN_X, LAYOUT_LANTERN_Y - 64, 1.6f, 1.6f, 0, C4(255, 200, 130, (int)(70 * fl)), 1);
    for (int i = 0; i < 6; i++) {
        Ripple *r = &ripples[i];
        if (r->t >= r->life) continue;
        float k = r->t / r->life;
        float s = r->s * (0.2f + 0.8f * ease_out(k));
        spr(SPR_RIPPLE, r->x, r->y, s, s, 0, C4(190, 215, 255, (int)(110 * (1 - k) * smooth(0, 0.1f, k))), 1);
    }
}

static void ambient_front(float alpha)
{
    for (int i = 0; i < 16; i++) {
        Fly *f = &flies[i];
        float x = f->x + cosf(T * f->sp + f->ph) * f->r + sinf(T * f->sp * 2.3f + f->ph) * 8;
        float y = f->y + sinf(T * f->sp * 1.3f + f->ph * 2) * f->r * 0.5f;
        float a = 0.5f + 0.5f * sinf(T * 1.9f + f->ph * 5);
        a = a * a * alpha;
        spr(SPR_GLOW, x, y, 0.55f, 0.55f, 0, C4(FIREFLY.r, FIREFLY.g, FIREFLY.b, (int)(90 * a)), 1);
        spr(SPR_DISC, x, y, 0.07f, 0.07f, 0, C4(250, 255, 210, (int)(255 * a)), 1);
    }
    for (int i = 0; i < 12; i++) {
        Petal *p = &petals[i];
        spr(SPR_PETAL, p->x, p->y, p->s, p->s * (0.6f + 0.4f * fabsf(sinf(T * 2 + p->ph))), p->rot, C4(250, 196, 210, (int)(170 * alpha)), 0);
    }
}

#ifndef __SWITCH__
typedef struct { char magic[4]; unsigned char version, lang_pref, bed, focus; unsigned char stage[WORD_COUNT]; unsigned int sum; } Save;

static unsigned int save_sum(const Save *s)
{
    const unsigned char *p = (const unsigned char *)s;
    unsigned int h = 2166136261u;
    for (size_t i = 0; i < offsetof(Save, sum); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static void save_path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", plat_save_dir(), name); }

static void game_save(void)
{
    if (!save_enabled) return;
    Save s; memset(&s, 0, sizeof(s));
    memcpy(s.magic, "WGS1", 4); s.version = 1;
    s.lang_pref = (unsigned char)(lang_pref < 0 ? 0xFF : lang_pref);
    s.bed = (unsigned char)(((bed % THEME_COUNT) + THEME_COUNT) % THEME_COUNT); s.focus = (unsigned char)focus;
    memcpy(s.stage, stage, WORD_COUNT);
    s.sum = save_sum(&s);
    plat_make_save_dir();
    char path[300], tmp[300];
    save_path(path, sizeof(path), "garden.sav");
    save_path(tmp, sizeof(tmp), "garden.tmp");
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    size_t ok = fwrite(&s, sizeof(s), 1, f);
    fclose(f);
    if (ok == 1) { remove(path); rename(tmp, path); }
}

static void game_load(void)
{
    char path[300];
    save_path(path, sizeof(path), "garden.sav");
    FILE *f = fopen(path, "rb");
    if (!f) return;
    Save s;
    size_t n = fread(&s, 1, sizeof(s), f);
    fclose(f);
    if (n != sizeof(s) || memcmp(s.magic, "WGS1", 4) || s.sum != save_sum(&s)) return;
    for (int i = 0; i < WORD_COUNT; i++) stage[i] = s.stage[i] > 3 ? 3 : s.stage[i];
    lang_pref = s.lang_pref == 0xFF || s.lang_pref >= LANG_COUNT ? -1 : s.lang_pref;
    bed = s.bed % THEME_COUNT; focus = s.focus % 10;
}
#endif

static char *read_text_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *b = (char *)calloc(1, 4096);
    if (b) fread(b, 1, 4095, f);
    fclose(f);
    return b;
}

static void load_lang(int l)
{
    char path[300];
    if (A_LANG.n) atlas_free(&A_LANG);
    lang = l;
    snprintf(path, sizeof(path), "%s/text_%s.wga", plat_asset_dir(), LANG_CODES[l]);
    if (!atlas_load(&A_LANG, path) && l != LANG_EN) load_lang(LANG_EN);
}

static int effective_lang(void)
{
    if (opt.lang >= 0) return opt.lang;
    if (lang_pref >= 0) return lang_pref;
    int s = plat_system_lang();
    return s >= 0 ? s : LANG_EN;
}

#define UI(s, st) TXT_UI(s, st)

static int ok_glyph(void) { return plat_confirm_is_circle() ? SPR_BTN_CIRCLE : SPR_BTN_CROSS; }
static int back_glyph(void) { return plat_confirm_is_circle() ? SPR_BTN_CROSS : SPR_BTN_CIRCLE; }
static Col word_col(int w) { return C4(WORDS[w].r, WORDS[w].g, WORDS[w].b, 255); }
static int theme_str(int t) { return STR_TH_NATURE + t; }

typedef struct { int glyph, str; } Hint;

static float hints_w(const Hint *h, int n)
{
    float total = 0;
    for (int i = 0; i < n; i++) total += spr_w(h[i].glyph) * 0.72f + 6 + txt_w(&A_LANG, UI(h[i].str, UI_SMALL)) + (i ? 20 : 0);
    return total;
}

static void hints(const Hint *h, int n, float right, float cy, float alpha)
{
    float sc = 0.72f, total = hints_w(h, n);
    float x = right - total, ph = GS < 1.0f ? 30 : 26;
    if (GS < 1.0f && cy > 526) cy = 526;
    rrect(x - 12, cy - ph / 2, total + 24, ph, ph / 2, C4(8, 10, 20, (int)(160 * alpha)));
    rrect_line(x - 12, cy - ph / 2, total + 24, ph, ph / 2, C4(255, 255, 255, (int)(22 * alpha)));
    for (int i = 0; i < n; i++) {
        if (i) x += 20;
#ifdef __SWITCH__
        float hx0 = x;
#endif
        float gw = spr_w(h[i].glyph) * sc;
        spr(h[i].glyph, x + gw / 2, cy, sc, sc, 0, CA(WHITE, alpha), 0);
        x += gw + 6;
        txt_mid(&A_LANG, UI(h[i].str, UI_SMALL), x, cy, 0, CA(INK, 0.86f * alpha), 1, 16);
        x += txt_w(&A_LANG, UI(h[i].str, UI_SMALL));
#ifdef __SWITCH__
        sw_hit(hx0 - 10, cy - ph / 2 - 4, x - hx0 + 20, ph + 8, HK_GLYPH, h[i].glyph);
#endif
    }
}

static float num_w(int a, int b, int st)
{
    char s[16]; snprintf(s, sizeof(s), b >= 0 ? "%d/%d" : "%d", a, b);
    float w = 0;
    for (char *p = s; *p; p++) w += txt_w(&A_JP, JP_NUM(st, *p == '/' ? 10 : *p - '0'));
    return w;
}

static void num_draw(int a, int b, int st, float x, float cy, int align, Col c, float size)
{
    char s[16]; snprintf(s, sizeof(s), b >= 0 ? "%d/%d" : "%d", a, b);
    float w = num_w(a, b, st);
    x -= align == 1 ? w / 2 : align == 2 ? w : 0;
    for (char *p = s; *p; p++) {
        int id = JP_NUM(st, *p == '/' ? 10 : *p - '0');
        txt_mid(&A_JP, id, x, cy, 0, *p == '/' ? CA(c, 0.6f) : c, 1, size);
        x += txt_w(&A_JP, id);
    }
}

static void stage_dots(float cx, float cy, int st, float alpha)
{
    for (int i = 0; i < 3; i++) {
        float x = cx + (i - 1) * 11;
        if (i < st) spr(SPR_DISC, x, cy, 0.1f, 0.1f, 0, CA(GOLD, alpha), 0);
        else spr(SPR_RING, x, cy, 0.1f, 0.1f, 0, CA(MUTED, 0.6f * alpha), 0);
    }
}

static int bloom_count(void) { int n = 0; for (int i = 0; i < WORD_COUNT; i++) n += stage[i] >= 3; return n; }

static const float JIT_BACK[5] = {-4, 6, -2, 4, -6}, JIT_FRONT[5] = {8, -6, 6, -8, 2};

static void slot_pos(int k, float *x, float *y, float *sc)
{
    int row = k / 5, col = k % 5;
    *x = LAYOUT_COLS[col] + (row ? JIT_FRONT[col] : JIT_BACK[col]);
    *y = row ? LAYOUT_FRONT_Y : LAYOUT_BACK_Y;
    *sc = row ? 0.90f : 0.80f;
    if (GS < 1.0f) {
        *x = (float)LAYOUT_COLS[col];
        *y = row ? LAYOUT_PSP_FRONT_Y : LAYOUT_PSP_BACK_Y;
        *sc = row ? 0.80f : 0.78f;
    }
}

static float stem_height(float g)
{
    if (g <= 1) return 26 * g;
    if (g <= 2) return 26 + 40 * (g - 1);
    return 66 + 18 * clampf(g - 2, 0, 1.2f);
}

static void draw_plant(int w, float x, float y, float sc, float g, float alpha, int highlight)
{
    float bounce = 1 + pop[w] * 0.18f * sinf(pop[w] * 14);
    sc *= bounce;
    float sway = sinf(T * 0.9f + w * 1.7f) * 2.6f + sinf(T * 0.37f + w) * 1.2f;
    Col fc = word_col(w);
    if (highlight) {
        float p = 0.75f + 0.25f * sinf(T * 3.0f);
        spr(SPR_GLOW, x, y, 2.4f * sc, 0.55f * sc, 0, C4(GOLD.r, GOLD.g, GOLD.b, (int)(120 * p * alpha)), 1);
        spr(SPR_RIPPLE, x, y + 1, 0.78f * sc, 0.9f * sc, 0, C4(GOLD.r, GOLD.g, GOLD.b, (int)(200 * p * alpha)), 0);
    }
    spr(SPR_SHADOW, x + 3, y + 2, 0.9f * sc, 0.9f * sc, 0, C4(0, 0, 0, (int)(150 * alpha)), 0);
    spr(SPR_MOUND, x, y + 4, sc, sc, 0, CA(WHITE, alpha), 0);
    if (g < 1.0f) spr(SPR_SEED, x + 2, y - 3, sc, sc, 20, CA(WHITE, alpha * (1 - smooth(0.3f, 0.9f, g))), 0);
    if (g <= 0.05f) return;

    float h = stem_height(g) * sc;
    float ang = sway * PI / 180;
    float bx = x, by = y - 2;
    float tx = bx + sinf(ang) * h, ty = by - cosf(ang) * h;
    float cx = bx + sinf(ang) * h * 0.2f, cy = by - h * 0.55f;
    const int N = 5;
    float px = bx, py = by;
    for (int i = 1; i <= N; i++) {
        float t = (float)i / N, u = 1 - t;
        float qx = u * u * bx + 2 * u * t * cx + t * t * tx, qy = u * u * by + 2 * u * t * cy + t * t * ty;
        float dx = qx - px, dy = qy - py, len = sqrtf(dx * dx + dy * dy);
        float rot = atan2f(dx, -dy) * 180 / PI;
        float wdt = (0.62f - 0.25f * t) * sc;
        spr(SPR_STEM, px, py + 0.5f, wdt, (len + 1.0f) / 32.0f, rot, CA(STEM, alpha), 0);
        px = qx; py = qy;
    }
    float l1 = smooth(0.2f, 1.0f, g), l2 = smooth(1.3f, 2.2f, g);
    float lean = sway * 1.5f;
    if (l1 > 0) {
        float ly = by - h * (g < 1.2f ? 0.7f : 0.22f), lx = bx + (ly - by) * -sinf(ang) * 0.2f;
        spr(SPR_LEAF, lx, ly, 0.75f * sc * l1, 0.75f * sc * l1, -28 + lean, CA(LEAF1, alpha), 0);
        spr(SPR_LEAF, lx, ly, 0.70f * sc * l1, 0.70f * sc * l1, 208 + lean, CA(LEAF2, alpha), 0);
    }
    if (l2 > 0) {
        float ly = by - h * 0.48f, lx = bx + sinf(ang) * h * 0.3f;
        spr(SPR_LEAF, lx, ly, 0.6f * sc * l2, 0.6f * sc * l2, 200 + lean, CA(LEAF1, alpha), 0);
        spr(SPR_LEAF, lx, ly - 4, 0.55f * sc * l2, 0.55f * sc * l2, -22 + lean, CA(LEAF2, alpha), 0);
    }
    float bud = smooth(1.5f, 2.0f, g) * (1 - smooth(2.55f, 2.95f, g));
    float tip_rot = sway;
    if (bud > 0.01f) {
        Col bc = C4(fc.r * 0.86f, fc.g * 0.86f, fc.b * 0.86f, 255);
        spr(SPR_BUD, tx, ty + 2, 0.9f * sc * bud, 0.9f * sc * bud, tip_rot, CA(bc, alpha), 0);
        spr(SPR_SEPAL, tx, ty + 3, 0.8f * sc * bud, 0.8f * sc * bud, tip_rot, CA(LEAF2, alpha), 0);
    }
    float fs = smooth(2.4f, 3.0f, g);
    if (fs > 0.01f) {
        float breath = 0.85f + 0.15f * sinf(T * 1.4f + w);
        spr(SPR_GLOW, tx, ty, 2.3f * sc * fs, 2.3f * sc * fs, 0, C4(fc.r, fc.g, fc.b, (int)(95 * breath * alpha * fs)), 1);
        float base_rot = (float)((w * 37) % 72);
        spr(SPR_FLOWER0 + WORDS[w].shape, tx, ty, 0.74f * sc * fs, 0.74f * sc * fs, base_rot + sway * 2, CA(fc, alpha), 0);
        float cs = WORDS[w].shape == 2 ? 0.55f : 0.78f;
        spr(SPR_CENTER, tx, ty, cs * sc * fs, cs * sc * fs, T * 6 + w * 20, CA(WHITE, alpha), 0);
    }
}

static void plant_tip(int w, float x, float y, float sc, float *tx, float *ty)
{
    float h = stem_height(growv[w]) * sc;
    *tx = x; *ty = y - 2 - h;
}

static void draw_label_psp(int w, float x, float y, int focused, float alpha)
{
    float top = y + 6;
    int st = stage[w];
    Col border = focused ? CA(GOLD, 0.95f * alpha) : C4(255, 255, 255, (int)(26 * alpha));
    int kid = JP_KANA(w, KANA_SMALL), jid = JP_KANJI(w, KANJI_LABEL), mid = TXT_MEAN(w, MEAN_SMALL);
    float jw = txt_w(&A_JP, jid);
    if (st >= 3) {
        float kw = txt_w(&A_JP, kid), mw = txt_w(&A_LANG, mid);
        int two = txt_img_h(&A_LANG, mid) * GS > 11 * 1.7f;
        float ms = mw > 176 ? 176 / mw : 1.0f;
        float bw = jw; if (kw > bw) bw = kw; if (mw * ms > bw) bw = mw * ms;
        bw += 16; if (bw < 70) bw = 70;
        float bh = two ? 106 : 82;
        rrect(x - bw / 2, top, bw, bh, 13, C4(8, 11, 22, (int)((focused ? 210 : 170) * alpha)));
        rrect_line(x - bw / 2, top, bw, bh, 13, border);
        txt_mid(&A_JP, kid, x, top + 9, 1, CA(WHITE, 0.78f * alpha), 1, 20);
        txt_mid(&A_JP, jid, x, top + 36, 1, CA(INK, alpha), 1, 30);
        txt_box(&A_LANG, mid, x, top + 52 + (bh - 56) / 2, 1, CA(GOLD, alpha), ms);
    } else {
        float bw = jw + 26; if (bw < 60) bw = 60;
        rrect(x - bw / 2, top, bw, 54, 13, C4(8, 11, 22, (int)((focused ? 200 : 130) * alpha)));
        rrect_line(x - bw / 2, top, bw, 54, 13, border);
        txt_mid(&A_JP, jid, x, top + 22, 1, CA(INK, (focused ? 0.9f : 0.62f) * alpha), 1, 30);
        stage_dots(x, top + 44, st, alpha);
    }
}

static void draw_label(int w, float x, float y, int focused, float alpha)
{
    if (GS < 1.0f) { draw_label_psp(w, x, y, focused, alpha); return; }
    float top = y + 11;
    int st = stage[w];
    Col border = focused ? CA(GOLD, 0.95f * alpha) : C4(255, 255, 255, (int)(26 * alpha));
    if (st >= 3) {
        float kw = txt_w(&A_JP, JP_KANA(w, KANA_SMALL)), jw = txt_w(&A_JP, JP_KANJI(w, KANJI_LABEL));
        float mw = txt_w(&A_LANG, TXT_MEAN(w, MEAN_SMALL));
        float bw = jw; if (kw > bw) bw = kw; if (mw > bw) bw = mw;
        if (bw > 160) bw = 160;
        bw += 24; if (bw < 70) bw = 70;
        rrect(x - bw / 2, top, bw, 67, 13, C4(8, 11, 22, (int)((focused ? 200 : 150) * alpha)));
        rrect_line(x - bw / 2, top, bw, 67, 13, border);
        txt_mid(&A_JP, JP_KANA(w, KANA_SMALL), x, top + 9, 1, CA(WHITE, 0.72f * alpha), 1, 14);
        txt_mid(&A_JP, JP_KANJI(w, KANJI_LABEL), x, top + 34, 1, CA(INK, alpha), 1, 30);
        txt_fit(&A_LANG, TXT_MEAN(w, MEAN_SMALL), x, top + 56.5f, 1, CA(GOLD, alpha), 15, 160);
    } else {
        float jw = txt_w(&A_JP, JP_KANJI(w, KANJI_LABEL));
        float bw = jw + 26; if (bw < 60) bw = 60;
        rrect(x - bw / 2, top, bw, 50, 13, C4(8, 11, 22, (int)((focused ? 190 : 110) * alpha)));
        rrect_line(x - bw / 2, top, bw, 50, 13, border);
        txt_mid(&A_JP, JP_KANJI(w, KANJI_LABEL), x, top + 20, 1, CA(INK, (focused ? 0.85f : 0.55f) * alpha), 1, 30);
        stage_dots(x, top + 40, st, alpha);
    }
}

static void draw_bed(int b, float off, float alpha, int show_focus)
{
    int t = ((b % THEME_COUNT) + THEME_COUNT) % THEME_COUNT;
    for (int row = 0; row < 2; row++) {
        for (int c = 0; c < 5; c++) {
            int k = row * 5 + c, w = t * 10 + k;
            float x, y, sc; slot_pos(k, &x, &y, &sc);
            draw_plant(w, x + off, y, sc, growv[w], alpha, show_focus && k == focus);
        }
        for (int c = 0; c < 5; c++) {
            int k = row * 5 + c, w = t * 10 + k;
            float x, y, sc; slot_pos(k, &x, &y, &sc);
            if (x + off < -100 || x + off > 1060) continue;
            draw_label(w, x + off, y, show_focus && k == focus, alpha);
        }
    }
}

static int cur_theme(void) { return ((bed % THEME_COUNT) + THEME_COUNT) % THEME_COUNT; }
static int focus_word(void) { return cur_theme() * 10 + focus; }

static void draw_topbar(float alpha)
{
    grad_v(0, 0, 960, 76, C4(0, 0, 0, (int)(90 * alpha)), C4(0, 0, 0, 0));
    spr(SPR_SEAL_GARDEN, 38, 32, 0.5f, 0.5f, 0, CA(WHITE, alpha), 0);
    txt_mid(&A_JP, JP_TITLE_SMALL, 62, 32, 0, CA(INK, alpha), 1, 22);
    float tw = txt_w(&A_JP, JP_TITLE_SMALL);
    if (GS >= 1.0f) txt_mid(&A_LANG, UI(STR_APP_NAME, UI_SMALL), 62 + tw + 10, 33, 0, CA(MUTED, alpha), 1, 16);

    int t = cur_theme();
    float nw = txt_w(&A_LANG, UI(theme_str(t), UI_BODY)), kw = txt_w(&A_JP, JP_THEME(t));
    if (lang == LANG_JA) kw = -10;
    float total = 30 + 8 + nw + 10 + kw;
    float x = 480 - total / 2;
    spr(SPR_BTN_L, x - 34, 30, 0.85f, 0.85f, 0, CA(WHITE, 0.9f * alpha), 0);
    spr(THEME_SEAL[t], x + 14, 30, 0.42f, 0.42f, 0, CA(WHITE, alpha), 0);
    txt_mid(&A_LANG, UI(theme_str(t), UI_BODY), x + 38, 30, 0, CA(INK, alpha), 1, 22);
    if (lang != LANG_JA) txt_mid(&A_JP, JP_THEME(t), x + 38 + nw + 10, 30, 0, CA(GOLD, alpha), 1, 22);
    spr(SPR_BTN_R, x + total + 34, 30, 0.85f, 0.85f, 0, CA(WHITE, 0.9f * alpha), 0);
#ifdef __SWITCH__
    sw_hit(x - 60, 6, 52, 50, HK_BTN, BTN_L);
    sw_hit(x + total + 8, 6, 52, 50, HK_BTN, BTN_R);
#endif
    for (int i = 0; i < THEME_COUNT; i++) {
#ifdef __SWITCH__
        float dx = 480 + (i - (THEME_COUNT - 1) * 0.5f) * 14;
#else
        float dx = 480 + (i - 1.5f) * 14;
#endif
        if (i == t) rrect(dx - 7, 51, 14, 4, 2, CA(GOLD, alpha));
        else spr(SPR_DISC, dx, 53, 0.06f, 0.06f, 0, CA(MUTED, 0.5f * alpha), 0);
    }
    int n = bloom_count();
    float lw = txt_w(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL));
    float rx = 934;
    txt_mid(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL), rx, 32, 2, CA(MUTED, alpha), 1, 16);
    rx -= lw + 8;
    num_draw(n, WORD_COUNT, NUM_BODY, rx, 31, 2, CA(INK, alpha), 22);
    rx -= num_w(n, WORD_COUNT, NUM_BODY) + 16;
    spr(SPR_FLOWER0, rx, 31, 0.26f, 0.26f, T * 10, C4(250, 186, 201, (int)(255 * alpha)), 0);
    spr(SPR_CENTER, rx, 31, 0.3f, 0.3f, 0, CA(WHITE, alpha), 0);
}

static void draw_world(float plants_alpha, int show_focus)
{
    bg_draw(0, WHITE);
    ambient_back();
    if (plants_alpha > 0) {
        int b0 = (int)floorf(bedx);
        float f = bedx - b0;
        draw_bed(b0, -f * 960, plants_alpha, show_focus && f < 0.02f);
        if (f > 0.001f) draw_bed(b0 + 1, (1 - f) * 960, plants_alpha, 0);
    }
    if (ov != OV_BLOOM) parts_draw();
    ambient_front(1);
}

static void draw_garden(void)
{
    draw_world(1, ov == OV_NONE || ov == OV_GROW);
    draw_topbar(1);
    if (ov == OV_NONE) {
        int w = focus_word();
        Hint h[4] = {{ok_glyph(), stage[w] >= 3 ? STR_REVIEW : STR_STUDY}, {SPR_BTN_TRIANGLE, STR_HERBARIUM}, {SPR_BTN_START, STR_MENU}};
        hints(h, 3, 34 + hints_w(h, 3), 72, 1);
    }
}

static void draw_title(void)
{
    bg_draw(0, WHITE);
    ambient_back();
    static const int deco[4] = {0, 24, 14, 10};
    static const float dx[4] = {74, 196, 764, 886}, ds[4] = {1.0f, 0.86f, 0.86f, 1.0f}, dy[4] = {478, 452, 452, 478};
    for (int i = 0; i < 4; i++) draw_plant(deco[i], dx[i], dy[i], ds[i], 3, 1, 0);
    parts_draw();
    ambient_front(1);
    float a = smooth(0, 0.8f, scene_t);
    spr(SPR_GLOW, 480, 250, 9.0f, 5.2f, 0, C4(0, 0, 0, (int)(150 * a)), 0);
    spr(SPR_SEAL_GARDEN, 480, 92, 0.95f, 0.95f, 0, CA(WHITE, a), 0);
    txt_mid(&A_JP, JP_TITLE_KANA, 480, 154, 1, CA(WHITE, 0.72f * a), 1, 22);
    txt_mid(&A_JP, JP_TITLE, 480, 214, 1, CA(INK, a), 1, 92);
    rect(480 - 28, 268, 56, 2, CA(GOLD, 0.7f * a));
    txt_mid(&A_LANG, UI(STR_APP_NAME, UI_H1), 480, 298, 1, CA(GOLD, a), 1, 30);
    txt_mid(&A_LANG, UI(STR_TAGLINE, UI_BODY), 480, 334, 1, CA(MUTED, a), 1, 22);
    float p = (0.6f + 0.4f * sinf(T * 2.4f)) * smooth(0.6f, 1.4f, scene_t);
    float sw = txt_w(&A_LANG, UI(STR_START, UI_BODY));
    float bw = sw + 34 + 36;
    rrect(480 - bw / 2, 392 - 21, bw, 42, 21, C4(8, 10, 20, (int)(170 * p)));
    rrect_line(480 - bw / 2, 392 - 21, bw, 42, 21, CA(GOLD, 0.8f * p));
    spr(ok_glyph(), 480 - bw / 2 + 28, 392, 0.85f, 0.85f, 0, CA(WHITE, p), 0);
    txt_mid(&A_LANG, UI(STR_START, UI_BODY), 480 - bw / 2 + 52, 392, 0, CA(INK, p), 1, 22);
    float b1 = txt_w(&A_JP, JP_BRAND), b2 = txt_w(&A_JP, JP_HOMEBREW);
    float bx = 480 - (b1 + 22 + b2) / 2;
    txt_mid(&A_JP, JP_BRAND, bx, 522, 0, CA(MUTED, 0.6f * a), 1, 12);
    spr(SPR_DISC, bx + b1 + 11, 522, 0.05f, 0.05f, 0, CA(GOLD, 0.7f * a), 0);
    txt_mid(&A_JP, JP_HOMEBREW, bx + b1 + 22, 522, 0, CA(MUTED, 0.6f * a), 1, 11);
    if (lr_hold > 0.05f) {
        float k = clampf(lr_hold / 1.0f, 0, 1);
        rrect(480 - 40, 440, 80 * k, 3, 1.5f, CA(GOLD, 0.8f));
    }
}

static void dim(float a) { rect(0, 0, 960, 544, C4(4, 6, 12, (int)(150 * a))); }

static void card_frame(float px, float py, float pw, float ph, int w, float a, int header_str, Col header_col)
{
    panel(px, py, pw, ph, 22, a);
    spr(SPR_FLOWER0 + WORDS[w].shape, px + pw - 70, py + ph - 74, 1.25f, 1.25f, T * 4, C4(WORDS[w].r, WORDS[w].g, WORDS[w].b, (int)(22 * a)), 0);
    spr(THEME_SEAL[WORDS[w].theme], px + 40, py + 40, 0.5f, 0.5f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(header_str, UI_H1), px + 68, py + 40, 0, CA(header_col, a), 1, 30);
    txt_mid(&A_LANG, UI(STR_ST0 + stage[w], UI_SMALL), px + pw - 74, py + 34, 2, CA(MUTED, a), 1, 16);
    stage_dots(px + pw - 46, py + 34, stage[w], a);
}

static void draw_card(float a)
{
    dim(a);
    int w = card_word;
    float px = 220, py = 40 + 16 * (1 - ease_out(a)), pw = 520, ph = 464;
    card_frame(px, py, pw, ph, w, a, card_review ? STR_REVIEW : STR_NEW_WORD, INK);
    txt_mid(&A_JP, JP_KANA(w, KANA_BIG), 480, py + 128, 1, CA(WHITE, 0.75f * a), 1, 30);
    txt_mid(&A_JP, JP_KANJI(w, KANJI_HUGE), 480, py + 222, 1, CA(INK, a), 1, 112);
    rect(480 - 24, py + 300, 48, 2, CA(GOLD, 0.6f * a));
    txt_fit(&A_LANG, TXT_MEAN(w, MEAN_BIG), 480, py + 340, 1, CA(GOLD, a), 36, 460);
    int t = WORDS[w].theme;
    float nw = txt_w(&A_LANG, UI(theme_str(t), UI_SMALL)), kw = txt_w(&A_JP, JP_THEME(t)) * 0.75f;
    float x = 480 - (nw + 12 + kw) / 2;
    txt_mid(&A_LANG, UI(theme_str(t), UI_SMALL), x, py + 384, 0, CA(MUTED, a), 1, 16);
    txt_mid(&A_JP, JP_THEME(t), x + nw + 12, py + 384, 0, CA(MUTED, a), 0.75f, 22);
    Hint h[2] = {{ok_glyph(), card_review ? STR_BACK : STR_CONT}, {back_glyph(), STR_BACK}};
    hints(h, card_review ? 1 : 2, px + pw - 24, py + ph - 34, a);
}

static void draw_quiz(float a)
{
    dim(a);
    int w = q_word;
    float px = 220, py = 34 + 16 * (1 - ease_out(a)), pw = 520, ph = 476;
    int hs = !q_answered ? (q_type == Q_MEANING ? STR_Q_MEANING : q_type == Q_READING ? STR_Q_READING : STR_Q_WORD) : (q_ok ? STR_CORRECT : STR_WRONG);
    card_frame(px, py, pw, ph, w, a, hs, !q_answered ? INK : q_ok ? GOLD : C4(240, 150, 130, 255));
    if (q_type == Q_MEANING) {
        txt_mid(&A_JP, JP_KANA(w, KANA_BIG), 480, py + 100, 1, CA(WHITE, 0.75f * a), 1, 30);
        txt_mid(&A_JP, JP_KANJI(w, KANJI_HUGE), 480, py + 172, 1, CA(INK, a), 0.78f, 112);
    } else if (q_type == Q_READING) {
        txt_mid(&A_JP, JP_KANJI(w, KANJI_HUGE), 480, py + 150, 1, CA(INK, a), 0.92f, 112);
    } else {
        txt_fit(&A_LANG, TXT_MEAN(w, MEAN_BIG), 480, py + 150, 1, CA(GOLD, a), 36, 460);
    }
    for (int i = 0; i < 4; i++) {
        float cy = py + 252 + i * 50, bx = px + 36, bw = pw - 72;
        int c = q_choice[i], right = c == w, sel = i == q_sel;
        float shake = (q_answered && sel && !q_ok) ? sinf(q_shake * 50) * 7 * q_shake : 0;
        bx += shake;
        Col fill = C4(255, 255, 255, (int)(14 * a)), line = C4(255, 255, 255, (int)(30 * a)), tc = CA(INK, a);
        if (!q_answered && sel) { fill = C4(GOLD.r, GOLD.g, GOLD.b, (int)(44 * a)); line = CA(GOLD, a); }
        if (q_answered && right) { fill = C4(JADE.r, JADE.g, JADE.b, (int)(60 * a)); line = CA(JADE, a); }
        else if (q_answered && sel) { fill = C4(SEALRED.r, SEALRED.g, SEALRED.b, (int)(80 * a)); line = C4(240, 120, 100, (int)(220 * a)); }
        else if (q_answered) tc = CA(INK, 0.5f * a);
        rrect(bx, cy - 21, bw, 42, 21, fill);
        rrect_line(bx, cy - 21, bw, 42, 21, line);
        if (sel && !q_answered) spr(SPR_DISC, bx + 22, cy, 0.12f, 0.12f, 0, CA(GOLD, a), 0);
        if (q_answered && right) spr(SPR_FLOWER0, bx + 24, cy, 0.22f, 0.22f, T * 30, CA(JADE, a), 0);
        if (q_type == Q_MEANING) txt_fit(&A_LANG, TXT_MEAN(c, MEAN_CHOICE), 480 + shake, cy, 1, tc, 24, bw - 90);
        else if (q_type == Q_READING) txt_mid(&A_JP, JP_KANA(c, KANA_BIG), 480 + shake, cy, 1, tc, 1, 30);
        else txt_mid(&A_JP, JP_KANJI(c, KANJI_LABEL), 480 + shake, cy, 1, tc, 1, 30);
    }
    if (!q_answered) {
        Hint h[3] = {{SPR_BTN_DPAD, STR_CHOOSE}, {ok_glyph(), STR_CHOOSE}, {back_glyph(), STR_BACK}};
        hints(h + 1, 2, px + pw - 24, py + ph - 28, a);
    } else {
        if (q_ok) txt_mid(&A_LANG, UI(STR_GREW, UI_SMALL), px + 30, py + ph - 28, 0, CA(JADE, a), 1, 16);
        Hint h[1] = {{ok_glyph(), STR_CONT}};
        hints(h, 1, px + pw - 24, py + ph - 28, a);
    }
}

static void draw_bloom(float a)
{
    int w = b_word;
    Col fc = word_col(w);
    rect(0, 0, 960, 544, C4(4, 6, 12, (int)(205 * a)));
    float cx = 480, cy = 170;
    float in = ease_out(ov_t / 0.9f);
    for (int i = 0; i < 12; i++)
        spr(SPR_RAY, cx, cy, 1.1f, 0.62f + 0.06f * sinf(T * 2 + i), i * 30 + T * 7, C4(fc.r, fc.g, fc.b, (int)(40 * a * in)), 1);
    spr(SPR_GLOW, cx, cy, 5.5f * in, 5.5f * in, 0, C4(fc.r, fc.g, fc.b, (int)(110 * a)), 1);
    spr(SPR_GLOW, cx, cy, 2.5f * in, 2.5f * in, 0, C4(255, 255, 255, (int)(60 * a)), 1);
    float s = 1.9f * in * (1 + 0.03f * sinf(T * 1.6f));
    spr(SPR_FLOWER0 + WORDS[w].shape, cx, cy, s, s, T * 5, CA(fc, a), 0);
    spr(SPR_CENTER, cx, cy, s * (WORDS[w].shape == 2 ? 0.55f : 0.8f), s * (WORDS[w].shape == 2 ? 0.55f : 0.8f), T * 12, CA(WHITE, a), 0);
    parts_draw();
    float ta = a * smooth(0.3f, 0.9f, ov_t);
    spr(SPR_GLOW, cx, 400, 7.0f, 3.4f, 0, C4(0, 0, 0, (int)(170 * a)), 0);
    txt_mid(&A_LANG, UI(STR_BLOOMED, UI_H1), cx, 314, 1, CA(GOLD, ta), 1, 30);
    txt_mid(&A_JP, JP_KANA(w, KANA_BIG), cx, 356, 1, CA(WHITE, 0.75f * ta), 1, 30);
    txt_mid(&A_JP, JP_KANJI(w, KANJI_HUGE), cx, 414, 1, CA(INK, ta), 0.66f, 112);
    txt_fit(&A_LANG, TXT_MEAN(w, MEAN_BIG), cx, 474, 1, CA(GOLD, ta), 36, 640);
    Hint h[1] = {{ok_glyph(), STR_CONT}};
    hints(h, 1, 940, 530, ta);
}

static int menu_items(void) { return 4; }

static void draw_menu(float a)
{
    dim(a);
    float pw = 380, ph = 292, px = 480 - pw / 2, py = 126 + 12 * (1 - ease_out(a));
    panel(px, py, pw, ph, 22, a);
    spr(SPR_SEAL_GARDEN, px + 38, py + 38, 0.45f, 0.45f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(STR_MENU, UI_H1), px + 64, py + 38, 0, CA(INK, a), 1, 30);
    static const int items[4] = {STR_RESUME, STR_HERBARIUM, STR_LANGUAGE, STR_RESTART};
    for (int i = 0; i < menu_items(); i++) {
        float cy = py + 96 + i * 50;
        int sel = i == m_sel;
        if (sel) {
            rrect(px + 20, cy - 20, pw - 40, 40, 20, C4(GOLD.r, GOLD.g, GOLD.b, (int)(40 * a)));
            rrect_line(px + 20, cy - 20, pw - 40, 40, 20, CA(GOLD, a));
        }
        txt_mid(&A_LANG, UI(items[i], UI_BODY), px + 42, cy, 0, CA(sel ? INK : MUTED, a), 1, 22);
        if (i == 2) {
            float vx = px + pw - 42;
            if (lang_pref < 0) txt_mid(&A_LANG, UI(STR_AUTO, UI_BODY), vx - 14, cy, 2, CA(GOLD, a), 1, 22);
            else txt_mid(&A_JP, JP_LANGNAME(lang_pref), vx - 14, cy, 2, CA(GOLD, a), 1, 22);
            if (sel) {
                float vw = lang_pref < 0 ? txt_w(&A_LANG, UI(STR_AUTO, UI_BODY)) : txt_w(&A_JP, JP_LANGNAME(lang_pref));
                txt_mid(&A_JP, JP_CHEV_R, vx + 4, cy, 2, CA(GOLD, a), 1, 22);
                txt_mid(&A_JP, JP_CHEV_L, vx - 24 - vw, cy, 2, CA(GOLD, a), 1, 22);
            }
        }
    }
    Hint h[2] = {{ok_glyph(), STR_CHOOSE}, {back_glyph(), STR_BACK}};
    hints(h, 2, px + pw - 22, py + ph + 30, a);
}

static void draw_confirm(float a)
{
    dim(a);
    float pw = 460, ph = 180, px = 480 - pw / 2, py = 182;
    panel(px, py, pw, ph, 22, a);
    txt_mid(&A_LANG, UI(STR_RESTART, UI_H1), 480, py + 40, 1, CA(INK, a), 1, 30);
    txt_fit(&A_LANG, UI(STR_RESTART_Q, UI_BODY), 480, py + 84, 1, CA(MUTED, a), 22, pw - 40);
    for (int i = 0; i < 2; i++) {
        float bx = 480 + (i ? 20 : -150), cy = py + 136;
        int sel = i == c_sel;
        rrect(bx, cy - 20, 130, 40, 20, sel ? C4(GOLD.r, GOLD.g, GOLD.b, (int)(44 * a)) : C4(255, 255, 255, (int)(14 * a)));
        rrect_line(bx, cy - 20, 130, 40, 20, sel ? CA(GOLD, a) : C4(255, 255, 255, (int)(30 * a)));
        txt_mid(&A_LANG, UI(i ? STR_NO : STR_YES, UI_BODY), bx + 65, cy, 1, CA(INK, a), 1, 22);
    }
}

static void draw_herb(void)
{
    bg_draw(1, WHITE);
    rect(0, 0, 960, 544, C4(6, 8, 14, 120));
    ambient_front(0.5f);
    float a = smooth(0, 0.3f, scene_t);
    spr(SPR_SEAL_HERBARIUM, 44, 42, 0.5f, 0.5f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(STR_HERBARIUM, UI_H1), 72, 42, 0, CA(INK, a), 1, 30);
    float hw = txt_w(&A_LANG, UI(STR_HERBARIUM, UI_H1));
    (void)hw;
    int n = bloom_count();
    float lw = txt_w(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL));
    txt_mid(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL), 934, 43, 2, CA(MUTED, a), 1, 16);
    num_draw(n, WORD_COUNT, NUM_BODY, 934 - lw - 8, 42, 2, CA(INK, a), 22);

    for (int t = 0; t < THEME_COUNT; t++) {
        float y0 = 82 + t * 106;
        spr(THEME_SEAL[t], 40, y0 + 36, 0.42f, 0.42f, 0, CA(WHITE, a), 0);
        txt_fit(&A_JP, JP_THEMEKANA(t), 40, y0 + 70, 1, CA(MUTED, 0.8f * a), 12, 64);
        for (int i = 0; i < 10; i++) {
            int w = t * 10 + i, sel = w == h_sel, st = stage[w];
            float x = 74 + i * 61, y = y0;
            Col fc = word_col(w);
            rrect(x, y, 56, 98, 12, st >= 3 ? C4(fc.r / 5 + 10, fc.g / 5 + 12, fc.b / 5 + 18, (int)(200 * a)) : C4(255, 255, 255, (int)(12 * a)));
            if (sel) {
                spr(SPR_GLOW, x + 28, y + 49, 1.4f, 1.9f, 0, C4(GOLD.r, GOLD.g, GOLD.b, (int)(70 * a)), 1);
                rrect_line(x, y, 56, 98, 12, CA(GOLD, a));
            } else rrect_line(x, y, 56, 98, 12, C4(255, 255, 255, (int)(24 * a)));
            if (st >= 3) {
                spr(SPR_GLOW, x + 28, y + 36, 0.9f, 0.9f, 0, C4(fc.r, fc.g, fc.b, (int)(60 * a)), 1);
                spr(SPR_FLOWER0 + WORDS[w].shape, x + 28, y + 36, 0.44f, 0.44f, (float)((w * 37) % 72), CA(fc, a), 0);
                spr(SPR_CENTER, x + 28, y + 36, 0.42f, 0.42f, 0, CA(WHITE, a), 0);
            } else {
                spr(SPR_FLOWER0 + WORDS[w].shape, x + 28, y + 36, 0.40f, 0.40f, (float)((w * 37) % 72), C4(70, 82, 104, (int)(150 * a)), 0);
                stage_dots(x + 28, GS < 1.0f ? y + 55 : y + 61, st, a * 0.9f);
            }
            txt_mid(&A_JP, JP_KANJI(w, KANJI_CELL), x + 28, GS < 1.0f ? y + 80 : y + 78, 1, st >= 3 ? CA(INK, a) : CA(MUTED, 0.6f * a), w == h_sel ? 1.0f : 1.0f, 22);
        }
    }
    int w = h_sel, st = stage[w];
    Col fc = word_col(w);
    float px = 700, py = 82, pw = 240, ph = 418;
    panel(px, py, pw, ph, 18, a);
    float cx = px + pw / 2;
    if (st >= 3) {
        spr(SPR_GLOW, cx, py + 92, 3.2f, 3.2f, 0, C4(fc.r, fc.g, fc.b, (int)(90 * a)), 1);
        spr(SPR_FLOWER0 + WORDS[w].shape, cx, py + 92, 1.2f, 1.2f, T * 5, CA(fc, a), 0);
        spr(SPR_CENTER, cx, py + 92, WORDS[w].shape == 2 ? 0.7f : 1.0f, WORDS[w].shape == 2 ? 0.7f : 1.0f, 0, CA(WHITE, a), 0);
    } else {
        spr(SPR_FLOWER0 + WORDS[w].shape, cx, py + 92, 1.1f, 1.1f, 0, C4(70, 82, 104, (int)(120 * a)), 0);
    }
    txt_mid(&A_JP, JP_KANA(w, KANA_BIG), cx, py + 184, 1, CA(WHITE, 0.75f * a), 1, 30);
    float kw = txt_w(&A_JP, JP_KANJI(w, KANJI_HUGE)), ks = kw * 0.62f > 200 ? 200 / kw : 0.62f;
    txt_mid(&A_JP, JP_KANJI(w, KANJI_HUGE), cx, py + 248, 1, CA(INK, a), ks, 112);
    if (st >= 1) txt_fit(&A_LANG, TXT_MEAN(w, MEAN_BIG), cx, py + 312, 1, CA(GOLD, a), 36, pw - 30);
    txt_mid(&A_LANG, UI(st >= 3 ? STR_ST3 : STR_LOCKED, UI_SMALL), cx, py + 354, 1, CA(st >= 3 ? JADE : MUTED, a), 1, 16);
    int t = WORDS[w].theme;
    float nw = txt_w(&A_LANG, UI(theme_str(t), UI_SMALL));
    spr(THEME_SEAL[t], cx - nw / 2 - 14, py + 388, 0.3f, 0.3f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(theme_str(t), UI_SMALL), cx - nw / 2 + 2, py + 388, 0, CA(MUTED, a), 1, 16);
    Hint h[3] = {{SPR_BTN_DPAD, STR_CHOOSE}, {ok_glyph(), STR_GARDEN}, {back_glyph(), STR_BACK}};
    hints(h, 3, 940, 530, a);
}

static void set_scene(int s) { scene = s; scene_t = 0; }
static void open_ov(int o) { ov = o; ov_t = 0; ov_a = 0; ov_closing = 0; }
static void close_ov(int next) { ov_closing = 1; ov_next = next; }

static void toast(int str) { toast_str = str; toast_t = 0; }

static void start_quiz(int w)
{
    q_word = w; q_type = stage[w] == 0 ? Q_MEANING : stage[w] == 1 ? Q_READING : Q_WORD;
    q_answered = 0; q_ok = 0; q_sel = 0; q_shake = 0;
    int t = WORDS[w].theme, pool[10], np = 0;
    for (int i = 0; i < 10; i++) if (t * 10 + i != w) pool[np++] = t * 10 + i;
    for (int i = np - 1; i > 0; i--) { int j = rand() % (i + 1), tmp = pool[i]; pool[i] = pool[j]; pool[j] = tmp; }
    int pos = rand() % 4;
    for (int i = 0, k = 0; i < 4; i++) q_choice[i] = i == pos ? w : pool[k++];
    open_ov(OV_QUIZ);
}

static void start_grow(int w)
{
    g_word = w; g_from = stage[w]; g_to = stage[w] + 1;
    stage[w] = (unsigned char)g_to;
    game_save();
    open_ov(OV_GROW);
    float x, y, sc; slot_pos(w % 10, &x, &y, &sc);
    for (int i = 0; i < 9; i++) {
        Part *p = part_new(); if (!p) break;
        p->x = x + frange(-18, 18); p->y = y - 150 - frange(0, 70); p->vx = frange(-6, 6); p->vy = frange(60, 120); p->g = 520;
        p->life = (y - 18 - p->y) / 260.0f; if (p->life < 0.3f) p->life = 0.3f;
        p->s0 = p->s1 = frange(0.8f, 1.1f); p->sp = SPR_DROP; p->c = WHITE;
    }
}

static void start_bloom(int w)
{
    b_word = w;
    open_ov(OV_BLOOM);
    burst(480, 170, word_col(w), 44, 26, 1.3f);
}

static void showcase_garden(void)
{
    static const unsigned char pat[10] = {3, 3, 2, 3, 1, 3, 3, 3, 0, 2};
    for (int i = 0; i < WORD_COUNT; i++) {
        int b = i / 10, k = i % 10;
        stage[i] = pat[(k + b * 3) % 10];
        growv[i] = stage[i];
    }
    stage[24] = 3; growv[24] = 3; stage[14] = 3; growv[14] = 3; stage[0] = 3; growv[0] = 3; stage[10] = 3; growv[10] = 3;
    save_enabled = 0; showcase = 1;
}

static int first_unbloomed_slot(void)
{
    int t = cur_theme();
    for (int k = 0; k < 10; k++) if (stage[t * 10 + k] == 2) return k;
    for (int k = 0; k < 10; k++) if (stage[t * 10 + k] < 3) return k;
    return 0;
}

static void apply_screen(const char *s)
{
    if (!s[0]) return;
    if (!strcmp(s, "title")) { set_scene(SC_TITLE); return; }
    set_scene(SC_GARDEN);
    if (!strcmp(s, "herbarium")) { set_scene(SC_HERB); h_sel = focus_word(); if (stage[h_sel] < 3) h_sel = 24; return; }
    if (!strcmp(s, "card")) { focus = first_unbloomed_slot(); card_word = focus_word(); card_review = 0; open_ov(OV_CARD); }
    else if (!strcmp(s, "quiz")) { focus = first_unbloomed_slot(); start_quiz(focus_word()); q_sel = 1; }
    else if (!strcmp(s, "bloom")) { int w = focus_word(); stage[w] = 3; growv[w] = 3; start_bloom(w); }
    else if (!strcmp(s, "menu")) { open_ov(OV_MENU); m_sel = 0; }
}

static void tour_update(float dt)
{
    if (tour_step < 0) return;
    tour_t += dt;
    static const float dur[8] = {6, 5, 5, 4, 5.5f, 8, 6, 1};
    if (tour_t < dur[tour_step]) {
        if (tour_step == 1 && fmodf(tour_t, 1.2f) < dt) focus = (focus + 1) % 10;
        if (tour_step == 4 && !q_answered && tour_t > 2.5f) {
            for (int i = 0; i < 4; i++) if (q_choice[i] == q_word) q_sel = i;
            if (tour_t > 3.2f) { q_answered = 1; q_ok = 1; burst(480, 290, GOLD, 0, 14, 0.8f); }
        }
        if (tour_step == 6 && fmodf(tour_t, 1.0f) < dt) h_sel = (h_sel + 1) % WORD_COUNT;
        return;
    }
    tour_t = 0;
    tour_step = (tour_step + 1) % 8;
    ov = OV_NONE;
    switch (tour_step) {
    case 0: showcase_garden(); set_scene(SC_TITLE); bed = 0; bedx = 0; break;
    case 1: set_scene(SC_GARDEN); focus = 0; break;
    case 2: bed = 1; focus = 3; break;
    case 3: focus = first_unbloomed_slot(); card_word = focus_word(); card_review = 0; open_ov(OV_CARD); break;
    case 4: start_quiz(card_word); break;
    case 5: start_grow(q_word); break;
    case 6: set_scene(SC_HERB); h_sel = 20; break;
    case 7: set_scene(SC_TITLE); break;
    }
}

static void update_input(float dt)
{
    unsigned b = plat_buttons();
    pressed = b & ~prevb;
    unsigned dirs = b & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT);
    if (dirs && (dirs & prevb) == dirs) {
        rep_t += dt;
        if (rep_t > 0.38f) { pressed |= dirs; rep_t = 0.38f - 0.11f; }
    } else rep_t = 0;
    held = b; prevb = b;
}

static void game_update(float dt)
{
    T += dt; scene_t += dt; ov_t += dt;
    if (toast_t >= 0) { toast_t += dt; if (toast_t > 2.2f) toast_t = -1; }
    update_input(dt);
#ifdef __SWITCH__
    sw_touch();
#endif
    if (opt.tour && tour_step >= 0 && pressed) { tour_step = -1; opt.tour = 0; }
    tour_update(dt);
    ambient_update(dt);
    parts_update(dt);
    if (ov_closing) {
        ov_a -= dt / 0.22f;
        if (ov_a <= 0) { ov_a = 0; ov = OV_NONE; ov_closing = 0; if (ov_next) { int n = ov_next; ov_next = 0; open_ov(n); } }
    } else if (ov != OV_NONE) {
        ov_a += dt / 0.25f; if (ov_a > 1) ov_a = 1;
    }
    for (int i = 0; i < WORD_COUNT; i++) {
        if (!(ov == OV_GROW && i == g_word)) growv[i] += (stage[i] - growv[i]) * clampf(dt * 3, 0, 1);
        if (pop[i] > 0) { pop[i] -= dt * 1.2f; if (pop[i] < 0) pop[i] = 0; }
    }
    bedx += (bed - bedx) * clampf(dt * 7, 0, 1);
    if (fabsf(bed - bedx) < 0.001f) bedx = (float)bed;
    q_shake = q_shake > 0 ? q_shake - dt * 1.6f : 0;

    if (ov == OV_BLOOM) {
        static float acc;
        acc += dt;
        while (acc > 0.09f) {
            acc -= 0.09f;
            Part *p = part_new(); if (!p) break;
            float ang = frange(0, 2 * PI), r = frange(40, 90);
            p->x = 480 + cosf(ang) * r; p->y = 170 + sinf(ang) * r * 0.8f;
            p->vx = cosf(ang) * frange(20, 60); p->vy = sinf(ang) * frange(10, 40) + 10; p->g = 24; p->drag = 0.4f;
            p->life = frange(2.2f, 3.6f); p->rot = frange(0, 360); p->vr = frange(-90, 90);
            if (rand() % 3) { p->sp = SPR_PETAL; p->s0 = p->s1 = frange(0.5f, 0.9f); p->c = word_col(b_word); }
            else { p->sp = SPR_SPARK; p->s0 = frange(0.3f, 0.6f); p->s1 = 0.05f; p->add = 1; p->c = GOLD; }
        }
    }
    if (ov == OV_GROW) {
        float x, y, sc; slot_pos(g_word % 10, &x, &y, &sc);
        float k = smooth(0.55f, 1.55f, ov_t);
        growv[g_word] = g_from + (g_to - g_from) * k;
        if (ov_t > 0.55f && ov_t - dt <= 0.55f) {
            pop[g_word] = 1.0f;
            float tx, ty; plant_tip(g_word, x, y, sc, &tx, &ty);
            burst(x, ty, GOLD, 0, 12, 0.7f);
            toast(STR_GREW);
        }
        if (ov_t > 1.8f) {
            ov = OV_NONE;
            growv[g_word] = g_to;
            if (g_to >= 3) start_bloom(g_word);
        }
        return;
    }
    if (tour_step >= 0) return;

#ifdef __SWITCH__
    if (sw_update(dt)) return;
#endif
    int ok = pressed & BTN_OK, back = pressed & BTN_BACK;
    if (scene == SC_TITLE) {
        int both = (held & BTN_L) && (held & BTN_R), sel = (held & BTN_SELECT) != 0;
        if (both || sel) {
            lr_hold += both ? dt : dt * 0.5f;
            if (lr_hold > 1.0f) { lr_hold = 0; showcase_garden(); burst(480, 214, GOLD, 30, 30, 1.2f); set_scene(SC_GARDEN); }
        } else lr_hold = 0;
        if (ok || (pressed & BTN_START)) set_scene(SC_GARDEN);
        return;
    }
    if (ov == OV_CARD && !ov_closing) {
        if (ok) { if (card_review) close_ov(0); else { ov = OV_NONE; start_quiz(card_word); ov_a = 1; } }
        else if (back) close_ov(0);
        return;
    }
    if (ov == OV_QUIZ && !ov_closing) {
        if (!q_answered) {
            if (pressed & BTN_UP) q_sel = (q_sel + 3) % 4;
            if (pressed & BTN_DOWN) q_sel = (q_sel + 1) % 4;
            if (ok) {
                q_answered = 1; q_ok = q_choice[q_sel] == q_word;
                if (q_ok) burst(480, 34 + 252 + q_sel * 50, GOLD, 0, 16, 0.8f);
                else q_shake = 1;
            } else if (back) close_ov(0);
        } else if (ok || back) {
            if (q_ok) { ov = OV_NONE; start_grow(q_word); }
            else close_ov(0);
        }
        return;
    }
    if (ov == OV_BLOOM && !ov_closing) {
        if ((ok || back) && ov_t > 0.6f) {
            close_ov(0);
            float x, y, sc; slot_pos(b_word % 10, &x, &y, &sc);
            float tx, ty; plant_tip(b_word, x, y, sc, &tx, &ty);
            burst(x, ty, word_col(b_word), 18, 10, 0.6f);
        }
        return;
    }
    if (ov == OV_MENU && !ov_closing) {
        if (pressed & BTN_UP) m_sel = (m_sel + menu_items() - 1) % menu_items();
        if (pressed & BTN_DOWN) m_sel = (m_sel + 1) % menu_items();
        if (m_sel == 2 && (pressed & (BTN_LEFT | BTN_RIGHT | BTN_OK))) {
            int d = (pressed & BTN_LEFT) ? -1 : 1;
            lang_pref += d;
            if (lang_pref < -1) lang_pref = LANG_COUNT - 1;
            if (lang_pref >= LANG_COUNT) lang_pref = -1;
            opt.lang = -1;
            load_lang(effective_lang());
            game_save();
        } else if (ok) {
            if (m_sel == 0) close_ov(0);
            else if (m_sel == 1) { ov = OV_NONE; h_sel = focus_word(); set_scene(SC_HERB); }
            else if (m_sel == 3) { c_sel = 1; ov = OV_NONE; open_ov(OV_CONFIRM); ov_a = 1; }
        }
        if (back || (pressed & BTN_START)) close_ov(0);
        return;
    }
    if (ov == OV_CONFIRM && !ov_closing) {
        if (pressed & (BTN_LEFT | BTN_RIGHT)) c_sel ^= 1;
        if (ok && c_sel == 0) {
            memset(stage, 0, sizeof(stage));
            for (int i = 0; i < WORD_COUNT; i++) pop[i] = 0.6f;
            if (showcase) { showcase = 0; save_enabled = 1; }
            game_save();
            close_ov(0);
        } else if (ok || back) close_ov(0);
        return;
    }
    if (ov != OV_NONE) return;

    if (scene == SC_GARDEN) {
        int row = focus / 5, col = focus % 5;
        if (pressed & BTN_LEFT) col = (col + 4) % 5;
        if (pressed & BTN_RIGHT) col = (col + 1) % 5;
        if (pressed & (BTN_UP | BTN_DOWN)) row ^= 1;
        focus = row * 5 + col;
        if (pressed & BTN_L) { bed--; }
        if (pressed & BTN_R) { bed++; }
        if (ok && fabsf(bedx - bed) < 0.2f) { card_word = focus_word(); card_review = stage[card_word] >= 3; open_ov(OV_CARD); }
        if (pressed & BTN_TRI) { h_sel = focus_word(); set_scene(SC_HERB); }
        if (pressed & BTN_START) { m_sel = 0; open_ov(OV_MENU); }
    } else if (scene == SC_HERB) {
        int t = h_sel / 10, i = h_sel % 10;
        if (pressed & BTN_LEFT) i = (i + 9) % 10;
        if (pressed & BTN_RIGHT) i = (i + 1) % 10;
        if (pressed & BTN_UP) t = (t + THEME_COUNT - 1) % THEME_COUNT;
        if (pressed & BTN_DOWN) t = (t + 1) % THEME_COUNT;
        h_sel = t * 10 + i;
        if (ok) {
            int nb = h_sel / 10, cb = cur_theme();
            bed += nb - cb; bedx = (float)bed; focus = h_sel % 10;
            set_scene(SC_GARDEN);
        } else if (back || (pressed & BTN_TRI)) set_scene(SC_GARDEN);
        if (pressed & BTN_START) { m_sel = 0; set_scene(SC_GARDEN); open_ov(OV_MENU); }
    }
}

static void draw_toast(void)
{
    if (toast_t < 0) return;
    float a = smooth(0, 0.2f, toast_t) * (1 - smooth(1.7f, 2.2f, toast_t));
    float w = txt_w(&A_LANG, UI(toast_str, UI_BODY)) + 48;
    float y = 84 - 8 * (1 - a), cx = 700;
    rrect(cx - w / 2, y - 20, w, 40, 20, C4(8, 10, 20, (int)(200 * a)));
    rrect_line(cx - w / 2, y - 20, w, 40, 20, CA(JADE, 0.8f * a));
    txt_mid(&A_LANG, UI(toast_str, UI_BODY), cx, y, 1, CA(INK, a), 1, 22);
}

static void game_draw(void)
{
#ifndef __SWITCH__
    SDL_SetRenderDrawColor(R, 7, 7, 12, 255);
    SDL_RenderClear(R);
#else
    if (!sw_draw_scene()) {
#endif
    if (scene == SC_TITLE) draw_title();
    else if (scene == SC_GARDEN) draw_garden();
    else draw_herb();
#ifdef __SWITCH__
    }
#endif
    float a = ov_a;
#ifdef __SWITCH__
    if (!sw_draw_overlay(a))
#endif
    switch (ov) {
    case OV_CARD: draw_card(a); break;
    case OV_QUIZ: draw_quiz(a); break;
    case OV_BLOOM: draw_bloom(a); break;
    case OV_MENU: draw_menu(a); break;
    case OV_CONFIRM: draw_confirm(a); break;
    default: break;
    }
    draw_toast();
    float f = 1 - smooth(0, 0.35f, scene_t);
    if (f > 0) rect(0, 0, 960, 544, C4(7, 7, 12, (int)(255 * f)));
}

#ifndef __SWITCH__
int main(int argc, char **argv)
{
    memset(&opt, 0, sizeof(opt));
    opt.lang = -1; opt.enter_cross = -1;
    plat_init(argc, argv, &opt);
    {
        char path[300];
        save_path(path, sizeof(path), "wordgarden.cfg");
        char *cfg = read_text_file(path);
        if (cfg) { Options o2 = opt; opts_parse_cfg(&o2, cfg); free(cfg);
            if (opt.lang < 0) opt.lang = o2.lang;
            if (!opt.showcase) opt.showcase = o2.showcase;
            if (!opt.tour) opt.tour = o2.tour;
            if (!opt.screen[0]) memcpy(opt.screen, o2.screen, sizeof(opt.screen));
            if (!opt.bed) opt.bed = o2.bed;
            if (!opt.focus) opt.focus = o2.focus;
        }
    }
    GS = plat_scale();
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    SDL_Window *win = SDL_CreateWindow("Word Garden", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, plat_window_w(), plat_window_h(), 0);
    R = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    if (!R) R = SDL_CreateRenderer(win, -1, 0);
    plat_post_video();
    char path[300];
    snprintf(path, sizeof(path), "%s/sprites.wga", plat_asset_dir()); atlas_load(&A_SPR, path);
    snprintf(path, sizeof(path), "%s/bg.wga", plat_asset_dir()); atlas_load(&A_BG, path);
    snprintf(path, sizeof(path), "%s/text_jp.wga", plat_asset_dir()); atlas_load(&A_JP, path);
    srand(1234);
    ambient_init();
    game_load();
    load_lang(effective_lang());
    for (int i = 0; i < WORD_COUNT; i++) growv[i] = stage[i];
    if (opt.showcase) showcase_garden();
    if (opt.bed) { bed = opt.bed; bedx = (float)bed; }
    if (opt.focus) focus = opt.focus % 10;
    if (opt.tour) { showcase_garden(); tour_step = 0; tour_t = 0; set_scene(SC_TITLE); }
    apply_screen(opt.screen);
    if (opt.screen[0]) { scene_t = 5; ov_a = ov != OV_NONE ? 1 : 0; ov_t = 2; }

    Uint64 last = SDL_GetPerformanceCounter();
    int frame = 0;
    while (!plat_want_quit()) {
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - last) / (double)SDL_GetPerformanceFrequency());
        last = now;
        if (opt.shot[0]) dt = 1.0f / 60.0f;
        if (dt > 0.05f) dt = 0.05f;
        game_update(dt);
        if (!strcmp(opt.screen, "bloom") && ov == OV_NONE && scene == SC_GARDEN && T > 3) start_bloom(focus_word());
        game_draw();
        frame++;
        if (opt.shot[0] && frame >= (opt.shot_frames ? opt.shot_frames : 90)) {
            int w = plat_window_w(), h = plat_window_h();
            SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(R, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
            SDL_SaveBMP(s, opt.shot);
            SDL_FreeSurface(s);
            break;
        }
        SDL_RenderPresent(R);
    }
    atlas_free(&A_LANG); atlas_free(&A_JP); atlas_free(&A_BG); atlas_free(&A_SPR);
    SDL_DestroyRenderer(R); SDL_DestroyWindow(win);
    SDL_Quit();
    plat_shutdown();
    return 0;
}
#else
#include "game_switch.inc"
#endif
