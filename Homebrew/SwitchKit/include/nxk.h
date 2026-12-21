// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NXK_H
#define NXK_H

#include <stdint.h>
#include <stddef.h>

typedef struct { uint8_t r, g, b, a; } NkCol;

static inline NkCol nk_rgba(int r, int g, int b, int a)
{
    NkCol c = {(uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a)};
    return c;
}

static inline NkCol nk_fade(NkCol c, float k)
{
    int v = (int)(c.a * k);
    c.a = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    return c;
}

enum { NK_ALPHA, NK_ADD };

int nk_init(void);
void nk_exit(void);
int nk_begin(NkCol clear);
void nk_end(void);
int nk_fb_w(void);
int nk_fb_h(void);
int nk_docked(void);
double nk_now(void);
float nk_frame_ms(void);

int nk_tex(int w, int h, int bpp, const void *px);
void nk_tex_free(int id);
void nk_tex_size(int id, int *w, int *h);
int nk_white(void);

void nk_view(float scale, float tx, float ty);
float nk_view_scale(void);
void nk_to_logical(float fx, float fy, float *lx, float *ly);
void nk_quad(int tex, const float xy[8], const float uv[8], const NkCol *col, int ncol, int blend);
void nk_rect(float x, float y, float w, float h, NkCol c);
void nk_grad(float x, float y, float w, float h, NkCol c0, NkCol c1, int vertical);
void nk_clip(float x, float y, float w, float h);
void nk_noclip(void);

#define NK_ATLAS_PAGES 8
typedef struct {
    int npages, bpp, n;
    int tex[NK_ATLAS_PAGES];
    short *e;
} NkAtlas;

int nk_atlas_load(NkAtlas *a, const char *path);
void nk_atlas_free(NkAtlas *a);
void nk_atlas_quad(const NkAtlas *a, int id, float x, float y, float w, float h, float rot, float px, float py, NkCol c, int blend);

void nk_set_asset_scale(float s);
float nk_asset_scale(void);
void nk_spr(const NkAtlas *a, int id, float x, float y, float sx, float sy, float rot, NkCol c, int blend);
float nk_spr_w(const NkAtlas *a, int id);
float nk_spr_h(const NkAtlas *a, int id);
void nk_txt(const NkAtlas *a, int id, float x, float cy, int align, NkCol c, float scale);
float nk_txt_w(const NkAtlas *a, int id);
float nk_txt_h(const NkAtlas *a, int id);
void nk_txt_fit(const NkAtlas *a, int id, float x, float cy, int align, NkCol c, float maxw);

typedef struct {
    const NkAtlas *atlas;
    int first;
    int count;
    const uint32_t *cps;
} NkFont;

float nk_font_w(const NkFont *f, const char *utf8);
void nk_font_txt(const NkFont *f, const char *utf8, float x, float cy, int align, NkCol c, float scale);

void nk_rrect(const NkAtlas *a, int disc, float x, float y, float w, float h, float r, NkCol c);

enum {
    NK_A = 1 << 0, NK_B = 1 << 1, NK_X = 1 << 2, NK_Y = 1 << 3,
    NK_LS = 1 << 4, NK_RS = 1 << 5, NK_L = 1 << 6, NK_R = 1 << 7,
    NK_ZL = 1 << 8, NK_ZR = 1 << 9, NK_PLUS = 1 << 10, NK_MINUS = 1 << 11,
    NK_LEFT = 1 << 12, NK_UP = 1 << 13, NK_RIGHT = 1 << 14, NK_DOWN = 1 << 15,
    NK_SL = 1 << 24, NK_SR = 1 << 25
};

#define NK_TOUCH_MAX 10
typedef struct {
    uint64_t raw, held, down, up;
    float lx, ly, rx, ry;
    int ntouch;
    float tx[NK_TOUCH_MAX], ty[NK_TOUCH_MAX];
    int tid[NK_TOUCH_MAX];
    int tap;
    float tap_x, tap_y;
    int dragging, swipe;
    float swipe_dx, swipe_dy;
    float drag_x, drag_y, drag_dx, drag_dy;
    float acc[3], gyro[3];
    int motion;
    int style;
    uint64_t sampling;
    double changed_at;
} NkInput;

const NkInput *nk_input(void);
void nk_rumble(float amp_low, float freq_low, float amp_high, float freq_high, float seconds);

enum { NK_SINE, NK_TRI, NK_SQUARE, NK_NOISE, NK_PLUCK };
int nk_audio_init(void);
void nk_audio_exit(void);
void nk_tone(int wave, float freq, float seconds, float volume, float pan, float attack, float release, float bend);
void nk_tone_at(float delay, int wave, float freq, float seconds, float volume, float pan, float attack, float release, float bend);
void nk_audio_volume(float v);
float nk_audio_peak(void);
float nk_audio_peak_lr(int ch);

const char *nk_lang_code(void);
int nk_pick_lang(const char *const *codes, int n, int fallback);

const char *nk_save_dir(const char *app);
int nk_save_write(const char *app, const char *name, const void *data, size_t len);
int nk_save_read(const char *app, const char *name, void *data, size_t len);
uint32_t nk_hash(const void *data, size_t len);

void *nk_read_file(const char *path, size_t *len);

#endif
