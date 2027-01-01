// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#define NW_FINE_VRAM (256u*1024u)
#define NW_TAG_3D 1u
#define NW_TAG_DONE 0xffffffffu
#define NW_HELD 0x10000u

typedef struct { uint32_t color, tag; } nw_layer_t;
typedef struct {
    int scale, cells, width, height;
    uint32_t *shown, *attribute;
    int32_t *depth;
    uint32_t *screen[2];
    uint32_t *captured;
    uint32_t *capturedBase;
    nw_layer_t layers[2][NDS_LCD_W][3];
    uint32_t composed[16], displayed[16];
    bool detail;
} nw_fine_t;
static nw_fine_t *nw_fine;

static void nw_fine_release(void) {
    nw_models_join();
    nw_fine_t *f = nw_fine;
    nw_fine = NULL;
    if (!f) return;
    free(f->shown); free(f->attribute); free(f->depth); free(f->screen[0]); free(f->screen[1]);
    free(f->captured); free(f->capturedBase); free(f);
}

static void nw_fine_reload(nds_t *nds) {
    nw_fine_t *f = nw_fine;
    if (!f) return;
    const int s = f->scale;
    for (int y = 0; y < f->height; y++) for (int x = 0; x < f->width; x++) {
        const int from = (y / s) * NDS_LCD_W + x / s, to = y * f->width + x;
        const uint8_t *top = nds->framebuffer_top + from * 4, *bottom = nds->framebuffer_bottom + from * 4;
        f->screen[0][to] = nw_rgb(top[0], top[1], top[2], 255);
        f->screen[1][to] = nw_rgb(bottom[0], bottom[1], bottom[2], 255);
        memcpy(f->shown + to, nds->framebuffer_3d_disp + from * 4, 4);
    }
    memset(f->capturedBase, 0, NW_FINE_VRAM * sizeof *f->capturedBase);
    for (int e = 0; e < 2; e++) {
        const uint32_t backdrop = *(uint16_t *)(nds->mem.palette + GBA_BG_PALETTE + e * 1024) | 5u << 17;
        for (int x = 0; x < NDS_LCD_W; x++) for (int k = 0; k < 3; k++) f->layers[e][x][k] = (nw_layer_t){backdrop, 0};
    }
}

static void nw_fine_apply(nds_t *nds, unsigned scale) {
    if (scale == (nw_fine ? (unsigned)nw_fine->scale : 1u)) return;
    nw_fine_release();
    if (scale < 2) return;
    nw_fine_t *f = calloc(1, sizeof(*f));
    if (!f) return;
    f->scale = (int)scale;
    f->cells = f->scale * f->scale;
    f->width = NDS_LCD_W * f->scale;
    f->height = NDS_LCD_H * f->scale;
    const size_t pixels = (size_t)f->width * f->height;
    f->shown = malloc(pixels * 4);
    f->attribute = malloc(pixels * 4);
    f->depth = malloc(pixels * 4);
    f->screen[0] = malloc(pixels * 4);
    f->screen[1] = malloc(pixels * 4);
    f->captured = malloc((size_t)NW_FINE_VRAM * f->cells * 4);
    f->capturedBase = malloc(NW_FINE_VRAM * sizeof *f->capturedBase);
    nw_fine = f;
    if (!f->shown || !f->attribute || !f->depth || !f->screen[0] || !f->screen[1] || !f->captured || !f->capturedBase) {
        nw_fine_release();
        return;
    }
    nw_fine_reload(nds);
}

static void nw_fine_draw(nds_t *nds) {
    nw_fine_t *f = nw_fine;
    nw_models_draw(nds, (uint32_t *)nds->framebuffer_3d_disp, f ? &(nw_canvas_t){f->scale, f->shown, f->attribute, f->depth} : NULL);
}

static uint32_t nw_fine_source(nds_t *nds, uint32_t address) {
    const int lookup = SB_BFE(address,14,10)*16 + ((NDS_MEM_2B|NDS_MEM_PPU)&0xf);
    const uint64_t key = nds->mem.vram_translation_cache[lookup];
    if ((key & ~1023ull) != nds->mem.curr_vram_translation_key) return 0;
    const uint32_t index = (uint32_t)(((key & 1023)*16*1024 + SB_BFE(address,0,14)) >> 1);
    if (index >= NW_FINE_VRAM || nw_fine->capturedBase[index] != (((const uint16_t *)nds->mem.vram)[index] | NW_HELD)) return 0;
    return index + 2;
}

static inline void nw_fine_object(int engine, int x, uint32_t color, uint32_t tag) {
    nw_layer_t *l = nw_fine->layers[engine][x];
    if (color >> 17 > l[0].color >> 17) l[0] = (nw_layer_t){color, tag};
}

static inline void nw_fine_layer(int engine, int x, uint32_t color, uint32_t tag) {
    nw_layer_t *l = nw_fine->layers[engine][x], in = {color, tag};
    for (int k = 0; k < 3; k++) if (in.color > l[k].color) { nw_layer_t out = l[k]; l[k] = in; in = out; }
}

static inline void nw_fine_model(int x, int y, int priority) {
    nw_fine_t *f = nw_fine;
    const int s = f->scale;
    const uint32_t *cell = f->shown + ((size_t)y * f->width + x) * s;
    uint32_t alpha = cell[0] >> 27;
    for (int sy = 0; sy < s && !alpha; sy++) for (int sx = 0; sx < s; sx++) alpha |= cell[sy * f->width + sx] >> 27;
    if (alpha) nw_fine_layer(0, x, 1u << 16 | (uint32_t)(5 - priority) << 28 | 4u << 25, NW_TAG_3D);
}

static inline uint32_t nw_wide(uint32_t c) { return nw_rgb(SB_BFE(c,0,5)*8, SB_BFE(c,5,5)*8, SB_BFE(c,10,5)*8, 255); }

static inline uint32_t nw_dim(uint32_t c) { return (c - (c >> 3 & 0x1f1f1f)) | 0xff000000u; }

static inline uint32_t nw_mix(uint32_t a, uint32_t b, uint32_t wa, uint32_t wb) {
    const uint32_t rb = ((a & 0xff00ff)*wa + (b & 0xff00ff)*wb) >> 8 & 0xff00ff, g = ((a >> 8 & 255)*wa + (b >> 8 & 255)*wb) & 0xff00;
    return rb | g | 0xff000000u;
}

static inline uint32_t nw_shift(uint32_t c, int amount, bool lighter) {
    int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255;
    if (lighter) { r += (248 - r)*amount/16; g += (248 - g)*amount/16; b += (248 - b)*amount/16; }
    else { r -= r*amount/16; g -= g*amount/16; b -= b*amount/16; }
    return nw_rgb(r, g, b, 255);
}

static inline uint32_t nw_blend(nds_t *nds, uint32_t io, uint32_t windows, uint32_t control, bool models, uint32_t first, uint32_t second, uint32_t a, uint32_t b, uint32_t alpha) {
    const uint32_t type = SB_BFE(first,17,3), type2 = SB_BFE(second,17,3);
    const bool mixes = SB_BFE(control,8+type2,1);
    int mode = SB_BFE(control,6,2);
    if (SB_BFE(first,16,1) && mixes) mode = 1;
    else if (!SB_BFE(windows,5,1) || !SB_BFE(control,type,1)) return a;
    if (mode == 1 && mixes) {
        if (models && type == 0) { const uint32_t eva = alpha + 8; return nw_mix(a, b, eva, 256 - eva); }
        const uint16_t weights = nds9_io_read16(nds, GBA_BLDALPHA + io);
        uint32_t eva = SB_BFE(weights,0,5)*16, evb = SB_BFE(weights,8,5)*16;
        if (eva > 256) eva = 256;
        if (evb > 256) evb = 256;
        if (eva + evb <= 256) return nw_mix(a, b, eva, evb);
        uint32_t red = ((a & 255)*eva + (b & 255)*evb) >> 8, green = ((a >> 8 & 255)*eva + (b >> 8 & 255)*evb) >> 8, blue = ((a >> 16 & 255)*eva + (b >> 16 & 255)*evb) >> 8;
        return nw_rgb(red > 248 ? 248 : red, green > 248 ? 248 : green, blue > 248 ? 248 : blue, 255);
    }
    if (mode > 1) {
        const int evy = SB_BFE(nds9_io_read16(nds, GBA_BLDY + io),0,5);
        return nw_shift(a, evy > 16 ? 16 : evy, mode == 2);
    }
    return a;
}

static __attribute__((always_inline)) inline void nw_fine_pixel(nds_t *nds, int engine, int x, int y, uint32_t windows, uint32_t io, int display, uint32_t dispcnt, bool models, const int s) {
    nw_fine_t *f = nw_fine;
    const nw_layer_t *l = f->layers[engine][x];
    const int cells = s * s;
    const uint32_t control = nds9_io_read16(nds, GBA_BLDCNT + io);
    f->detail = l[0].tag || (l[1].tag && (SB_BFE(l[0].color,16,1) || (SB_BFE(control,6,2) == 1 && SB_BFE(windows,5,1) && SB_BFE(control,SB_BFE(l[0].color,17,3),1))));
    if (!f->detail) {
        const uint32_t c = nw_blend(nds, io, windows, control, models, l[0].color, l[1].color, nw_wide(l[0].color), nw_wide(l[1].color), 255);
        for (int sub = 0; sub < cells; sub++) f->composed[sub] = c;
    } else {
        const size_t stride = (size_t)f->width;
        const uint32_t *model = f->shown + ((size_t)y * stride + x) * s;
        uint32_t color[3][16];
        for (int k = 0; k < 3; k++) {
            if (l[k].tag == NW_TAG_3D) for (int sy = 0; sy < s; sy++) for (int sx = 0; sx < s; sx++) color[k][sy*s + sx] = model[sy*stride + sx];
            else if (l[k].tag) memcpy(color[k], f->captured + (size_t)(l[k].tag - 2)*cells, (size_t)cells * 4);
            else { const uint32_t c = nw_wide(l[k].color); for (int sub = 0; sub < cells; sub++) color[k][sub] = c; }
        }
        uint32_t solid = 0xff000000u;
        for (int sub = 0; sub < cells; sub++) solid &= color[0][sub];
        const bool plain = solid >= 0xf8000000u && !(SB_BFE(control,6,2) > 1 && SB_BFE(windows,5,1) && SB_BFE(control,0,1));
        if (l[0].tag == NW_TAG_3D && plain) for (int sub = 0; sub < cells; sub++) f->composed[sub] = color[0][sub] | 0xff000000u;
        else for (int sub = 0; sub < cells; sub++) {
            int a = 0, b = 1;
            if (l[0].tag == NW_TAG_3D && color[0][sub] >> 27 == 0) a = 1, b = 2;
            else if (l[1].tag == NW_TAG_3D && color[1][sub] >> 27 == 0) b = 2;
            f->composed[sub] = nw_blend(nds, io, windows, control, models, l[a].color, l[b].color, color[a][sub], color[b][sub], l[a].tag == NW_TAG_3D ? color[a][sub] >> 24 : 255) | 0xff000000u;
        }
    }
    if (display == 2 && engine == 0) {
        const uint32_t index = (uint32_t)(x + y*NDS_LCD_W + SB_BFE(dispcnt,18,2)*64*1024);
        const uint16_t value = ((const uint16_t *)nds->mem.vram)[index];
        const bool known = f->capturedBase[index] == (value | NW_HELD);
        for (int sub = 0; sub < cells; sub++) f->displayed[sub] = known ? f->captured[(size_t)index*cells + sub] : nw_wide(value);
    } else if (display == 0) for (int sub = 0; sub < cells; sub++) f->displayed[sub] = nw_rgb(248,248,248,255);
    else for (int sub = 0; sub < cells; sub++) f->displayed[sub] = f->composed[sub];
}

static void nw_fine_compose(nds_t *nds, int engine, int x, int y, uint32_t windows, uint32_t io, int display, uint32_t dispcnt, bool models) {
    if (nw_fine->scale == 2) nw_fine_pixel(nds, engine, x, y, windows, io, display, dispcnt, models, 2);
    else nw_fine_pixel(nds, engine, x, y, windows, io, display, dispcnt, models, 4);
}

static void nw_fine_capture(nds_t *nds, int x, int y, uint32_t control, uint32_t address, uint16_t value, int width) {
    nw_fine_t *f = nw_fine;
    const uint32_t held = nw_fine_source(nds, 0x06800000 + SB_BFE(control,26,2)*0x8000 + y*width*2 + x*2);
    const int lookup = SB_BFE(address,14,10)*16 + ((NDS_MEM_2B|NDS_MEM_PPU|NDS_MEM_WRITE)&0xf);
    const uint64_t key = nds->mem.vram_translation_cache[lookup];
    if ((key & ~1023ull) != nds->mem.curr_vram_translation_key) return;
    const uint32_t index = (uint32_t)(((key & 1023)*16*1024 + SB_BFE(address,0,14)) >> 1);
    if (index >= NW_FINE_VRAM) return;
    const bool model = SB_BFE(control,24,1), mixing = SB_BFE(control,29,2) >= 2;
    if (!model && !f->detail && !mixing) { f->capturedBase[index] = 0; return; }
    uint32_t *cell = f->captured + (size_t)index*f->cells;
    int eva = SB_BFE(control,0,5), evb = SB_BFE(control,8,5);
    if (eva > 16) eva = 16;
    if (evb > 16) evb = 16;
    const uint32_t *shown = f->shown + ((size_t)y*f->width + x)*f->scale;
    for (int sub = 0; sub < f->cells; sub++) {
        uint32_t c = model ? shown[(sub / f->scale)*f->width + sub % f->scale] : f->composed[sub];
        if (mixing) {
            const uint32_t other = held ? f->captured[(size_t)(held - 2)*f->cells + sub] : 0;
            int r = ((int)(c & 255)*eva + (int)(other & 255)*evb)/16, g = ((int)(c >> 8 & 255)*eva + (int)(other >> 8 & 255)*evb)/16, b = ((int)(c >> 16 & 255)*eva + (int)(other >> 16 & 255)*evb)/16;
            c = nw_rgb(r > 248 ? 248 : r, g > 248 ? 248 : g, b > 248 ? 248 : b, 255);
        }
        cell[sub] = c | 0xff000000u;
    }
    f->capturedBase[index] = mixing && !held ? 0 : value | NW_HELD;
}

static void nw_fine_store(nds_t *nds, int engine, bool bottom, int x, int y, uint32_t brightness, uint32_t backdrop) {
    nw_fine_t *f = nw_fine;
    const int mode = SB_BFE(brightness,14,2), s = f->scale;
    if (mode == 1 || mode == 2) {
        int factor = SB_BFE(brightness,0,5);
        if (factor > 16) factor = 16;
        for (int sub = 0; sub < f->cells; sub++) {
            uint32_t c = f->displayed[sub];
            if (mode == 1) {
                int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255;
                r += (504 - r)*factor/16; g += (504 - g)*factor/16; b += (504 - b)*factor/16;
                c = nw_rgb(r > 248 ? 248 : r, g > 248 ? 248 : g, b > 248 ? 248 : b, 255);
            } else c = nw_shift(c, factor, false);
            f->displayed[sub] = c;
        }
    }
    uint32_t *to = f->screen[bottom] + ((size_t)y*f->width + x)*s;
    const uint32_t *from = f->displayed;
    if (s == 2) {
        for (int i = 0; i < 2; i++, to += f->width, from += 2) { to[0] = nw_dim(from[0]); to[1] = nw_dim(from[1]); }
    } else for (int i = 0; i < 4; i++, to += f->width, from += 4) for (int k = 0; k < 4; k++) to[k] = nw_dim(from[k]);
    nw_layer_t *l = f->layers[engine][x];
    l[0] = l[1] = l[2] = (nw_layer_t){backdrop, 0};
}
