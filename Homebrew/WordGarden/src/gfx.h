/* Word Garden - thin drawing layer on SDL2 (SDL_Renderer).
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#ifndef WG_GFX_H
#define WG_GFX_H
#ifdef __SWITCH__
#include <stdint.h>
typedef uint8_t Uint8;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
#else
#include <SDL2/SDL.h>
#endif

typedef struct { Uint8 r, g, b, a; } Col;
static inline Col C4(int r, int g, int b, int a) { Col c = {(Uint8)r, (Uint8)g, (Uint8)b, (Uint8)(a < 0 ? 0 : a > 255 ? 255 : a)}; return c; }
static inline Col CA(Col c, float a) { int v = (int)(c.a * a); c.a = (Uint8)(v < 0 ? 0 : v > 255 ? 255 : v); return c; }

#define ATLAS_MAX_PAGES 8
typedef struct {
    int npages, bpp, n;
#ifdef __SWITCH__
    int pages[ATLAS_MAX_PAGES];
#else
    SDL_Texture *pages[ATLAS_MAX_PAGES];
#endif
    short *e;
} Atlas;

#ifndef __SWITCH__
extern SDL_Renderer *R;
#endif
extern float GS;
extern Atlas A_SPR, A_BG, A_JP, A_LANG;

int atlas_load(Atlas *a, const char *path);
void atlas_free(Atlas *a);

void spr(int id, float x, float y, float sx, float sy, float rot, Col c, int additive);
float spr_w(int id);
float spr_h(int id);

void txt(const Atlas *a, int id, float x, float y, int align, Col c, float scale);
void txt_mid(const Atlas *a, int id, float x, float cy, int align, Col c, float scale, float size);
void txt_fit(const Atlas *a, int id, float x, float cy, int align, Col c, float size, float maxw);
float txt_w(const Atlas *a, int id);
void txt_box(const Atlas *a, int id, float x, float cy, int align, Col c, float scale);
float txt_img_h(const Atlas *a, int id);

void rect(float x, float y, float w, float h, Col c);
void grad_v(float x, float y, float w, float h, Col top, Col bot);
void grad_h(float x, float y, float w, float h, Col left, Col right);
void rrect(float x, float y, float w, float h, float r, Col c);
void rrect_line(float x, float y, float w, float h, float r, Col c);
void panel(float x, float y, float w, float h, float r, float alpha);
void bg_draw(int which, Col c);

#endif
