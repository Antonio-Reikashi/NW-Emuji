// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdatomic.h>
#if __APPLE__
#include <dispatch/dispatch.h>
#endif
typedef float nw_v4 __attribute__((vector_size(16)));
typedef int32_t nw_i4 __attribute__((vector_size(16)));
#define NW_POLYGONS 2048
#define NW_CORNERS 12
#define NW_BANDS 12
#define NW_BAND_LINES (NDS_LCD_H / NW_BANDS)
#define NW_DRAW_LINE 214
#define NW_FOG 0x40u
#define NW_LAYERED 0x80u
#define NW_STENCIL 0x4000u

enum { NW_Q, NW_Z, NW_U, NW_V, NW_R, NW_G, NW_B, NW_VALUES };
typedef struct { float x, y, value[NW_VALUES]; } nw_corner_t;
typedef struct {
    uint32_t attributes, texture, palette;
    int count, top, bottom;
    bool layered, straight, plain;
    nw_corner_t corner[NW_CORNERS];
} nw_polygon_t;
typedef struct { nw_polygon_t polygon[NW_POLYGONS]; int count; } nw_scene_t;
typedef struct { int scale; uint32_t *color, *attribute; int32_t *depth; } nw_canvas_t;
typedef struct {
    uint32_t control, clear, clearDepth, fogColor, fogOffset;
    int reference, scroll[2];
    uint16_t toon[32], edge[8];
    uint8_t fog[34];
    uint32_t flush;
    int order[NW_POLYGONS], count, canvases, tasks;
    nw_canvas_t canvas[2];
    const nw_scene_t *scene;
    atomic_int next;
    bool running;
    uint32_t texels[0x80000 / 4 + 1];
    uint32_t colors[0x20000 / 4];
} nw_drawing_t;

static nw_scene_t nw_scene[2];
static nw_drawing_t nw_drawing;
static int nw_open;
static bool nw_whole = true, nw_waiting;
static uint32_t nw_flush;
static int nw_view[4] = {0, 0, NDS_LCD_W, NDS_LCD_H};
static int32_t nw_depth[NDS_LCD_W * NDS_LCD_H];
static uint32_t nw_attribute[NDS_LCD_W * NDS_LCD_H];

static inline uint32_t nw_rgb(uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; }
static inline uint32_t nw_five(uint32_t c) { return c << 3 | c >> 2; }

static int nw_clip(float (*in)[9], int count, float (*out)[9], int axis, float sign) {
    int made = 0;
    for (int i = 0; i < count; i++) {
        const float *a = in[i], *b = in[(i + 1) % count];
        const float da = a[3] + sign * a[axis], db = b[3] + sign * b[axis];
        if (da >= 0) memcpy(out[made++], a, sizeof *out);
        if ((da >= 0) != (db >= 0)) {
            const float t = da / (da - db);
            for (int k = 0; k < 9; k++) out[made][k] = a[k] + (b[k] - a[k]) * t;
            made++;
        }
    }
    return made;
}

static bool nw_submit(nds_t *nds, const int *index, int count) {
    nw_scene_t *scene = &nw_scene[nw_open];
    if (nds->gpu.poly_ram_offset >= NW_POLYGONS || scene->count >= NW_POLYGONS) return true;
    const uint32_t attributes = nds->gpu.poly_attr;
    float corner[2][NW_CORNERS][9];
    unsigned out[6] = {0};
    for (int i = 0; i < count; i++) {
        const nds_vert_t *v = nds->gpu.vert_buffer + index[i];
        float *c = corner[0][i];
        for (int k = 0; k < 4; k++) c[k] = v->pos[k];
        c[4] = v->tex[0]; c[5] = v->tex[1];
        for (int k = 0; k < 3; k++) c[6 + k] = v->color[k] | v->color[k] >> 5;
        for (int k = 0; k < 3; k++) { out[k * 2] += c[k] > c[3]; out[k * 2 + 1] += c[k] < -c[3]; }
    }
    int at = 0;
    if (out[4] && !SB_BFE(attributes, 12, 1)) {
        float over = 0;
        for (int i = 0; i < count; i++) over = fmaxf(over, corner[0][i][2] - corner[0][i][3]);
        if (over > 1.f / 2048) return true;
    }
    static const int axes[6] = {2, 2, 0, 0, 1, 1}, tests[6] = {4, 5, 0, 1, 2, 3};
    for (int p = 0; p < 6; p++) {
        if (!out[tests[p]]) continue;
        count = nw_clip(corner[at], count, corner[!at], axes[p], p & 1 ? 1 : -1);
        at = !at;
        if (count < 3) return true;
    }
    nw_polygon_t *polygon = &scene->polygon[scene->count];
    double area = 0;
    for (int i = 0; i < count; i++) {
        const float *c = corner[at][i], *n = corner[at][(i + 1) % count];
        const double cw = fmaxf(c[3], 1.f / 4096), nextw = fmaxf(n[3], 1.f / 4096);
        area += (double)c[0] / cw * (n[1] / nextw) - (double)n[0] / nextw * (c[1] / cw);
    }
    if (area > 1e-9 && !SB_BFE(attributes, 6, 1)) return true;
    if (area < -1e-9 && !SB_BFE(attributes, 7, 1)) return true;

    int top = INT32_MAX, bottom = INT32_MIN;
    polygon->straight = polygon->plain = true;
    for (int i = 0; i < count; i++) {
        const float *c = corner[at][i];
        nw_corner_t *k = &polygon->corner[i];
        const float w = fmaxf(c[3], 1.f / 4096), q = 1 / w;
        k->x = nw_view[0] + (c[0] * q * 0.5f + 0.5f) * nw_view[2];
        k->y = nw_view[1] + (c[1] * q * 0.5f + 0.5f) * nw_view[3];
        k->value[NW_Q] = q;
        k->value[NW_Z] = fminf(fmaxf((floorf(c[2] * q * 16384) + 16383) * 512, 0), 16776704);
        k->value[NW_U] = c[4]; k->value[NW_V] = c[5];
        for (int n = 0; n < 3; n++) k->value[NW_R + n] = c[6 + n];
        polygon->straight &= q == polygon->corner[0].value[NW_Q];
        for (int n = NW_R; n <= NW_B; n++) polygon->plain &= k->value[n] == polygon->corner[0].value[n];
        const int y = (int)fminf(fmaxf(floorf(k->y), 0), NDS_LCD_H);
        if (y < top) top = y;
        if (y > bottom) bottom = y;
    }
    if (!polygon->straight) for (int i = 0; i < count; i++) for (int n = NW_U; n < NW_VALUES; n++) polygon->corner[i].value[n] *= polygon->corner[i].value[NW_Q];
    const int format = SB_BFE(nds->gpu.tex_image_param, 26, 3), alpha = SB_BFE(attributes, 16, 5);
    polygon->attributes = attributes;
    polygon->texture = nds->gpu.tex_image_param;
    polygon->palette = nds->gpu.tex_plt_base;
    polygon->count = count;
    polygon->top = top;
    polygon->bottom = bottom;
    polygon->layered = (alpha && alpha < 31) || ((format == 1 || format == 6) && !SB_BFE(attributes, 4, 1));
    scene->count++;
    return false;
}

static __attribute__((always_inline)) inline uint32_t nw_texel(const nw_drawing_t *d, uint32_t texture, uint32_t palette, int format, uint32_t x, uint32_t y, uint32_t width) {
    const uint8_t *texels = (const uint8_t *)d->texels;
    const uint16_t *colors = (const uint16_t *)d->colors;
    const uint32_t base = (texture & 0xffff) << 3, table = SB_BFE(palette, 0, 13) << (format == 2 ? 2 : 3);
    uint32_t alpha = 31, color;
#define NW_AT(offset) ((base + (offset)) & 0x7ffff)
#define NW_PICK(entry) colors[(table + (entry)) & 0xffff]
    switch (format) {
        case 1: { const uint32_t v = texels[NW_AT(y * width + x)]; alpha = v >> 5; alpha = alpha << 2 | alpha >> 1; color = NW_PICK(v & 31); break; }
        case 2: { const uint32_t v = texels[NW_AT((y * width + x) >> 2)] >> (x & 3) * 2 & 3; if (!v && texture >> 29 & 1) return 0; color = NW_PICK(v); break; }
        case 3: { const uint32_t v = texels[NW_AT((y * width + x) >> 1)] >> (x & 1) * 4 & 15; if (!v && texture >> 29 & 1) return 0; color = NW_PICK(v); break; }
        case 4: { const uint32_t v = texels[NW_AT(y * width + x)]; if (!v && texture >> 29 & 1) return 0; color = NW_PICK(v); break; }
        case 5: {
            const uint32_t from = NW_AT((x >> 2) * 4 + (y >> 2) * width);
            const uint32_t pick = texels[from + (y & 3)] >> (x & 3) * 2 & 3;
            const uint32_t half = 0x20000 + (from >> 1) - (from >= 0x20000 ? 0x10000 : 0);
            const uint32_t entry = *(const uint16_t *)(texels + (half & 0x7fffe)), mode = entry >> 14, first = (entry & 0x3fff) * 2;
            if (pick < 2 || mode == 2 || (mode == 0 && pick == 2)) color = NW_PICK(first + pick);
            else if (pick == 3 && mode < 2) return 0;
            else {
                const uint32_t a = NW_PICK(first), b = NW_PICK(first + 1), wa = mode == 1 ? 4 : pick == 2 ? 5 : 3, wb = 8 - wa;
                color = ((a & 31)*wa + (b & 31)*wb) >> 3 | (((a >> 5 & 31)*wa + (b >> 5 & 31)*wb) >> 3) << 5 | (((a >> 10 & 31)*wa + (b >> 10 & 31)*wb) >> 3) << 10;
            }
            break;
        }
        case 6: { const uint32_t v = texels[NW_AT(y * width + x)]; alpha = v >> 3; color = NW_PICK(v & 7); break; }
        default: color = *(const uint16_t *)(texels + (NW_AT((y * width + x) * 2) & 0x7fffe)); if (!(color >> 15)) return 0; break;
    }
#undef NW_AT
#undef NW_PICK
    return nw_rgb(nw_five(color & 31), nw_five(color >> 5 & 31), nw_five(color >> 10 & 31), alpha);
}

static inline uint32_t nw_turn(int at, int shift, bool repeat, bool flip) {
    const int size = 1 << shift;
    if (!repeat) return at < 0 ? 0 : at >= size ? size - 1 : at;
    const int turn = at >> shift;
    at &= size - 1;
    return flip && (turn & 1) ? size - 1 - at : at;
}

static inline uint32_t nw_level(float v) { return (uint32_t)fminf(fmaxf(v, 0), 255); }

static __attribute__((always_inline)) inline void nw_fill(const nw_drawing_t *d, const nw_canvas_t *canvas, const nw_polygon_t *p, int from, int to, const int format) {
    const int s = canvas->scale, width = NDS_LCD_W * s, count = p->count;
    float px[NW_CORNERS], py[NW_CORNERS], high = INFINITY, low = -INFINITY, left = INFINITY, right = -INFINITY;
    for (int i = 0; i < count; i++) {
        px[i] = p->corner[i].x * s;
        py[i] = p->corner[i].y * s;
        high = fminf(high, py[i]); low = fmaxf(low, py[i]);
        left = fminf(left, px[i]); right = fmaxf(right, px[i]);
    }
    const bool upright = right - left < s && low - high >= 2 * s, level = low - high < s && right - left >= 2 * s;
    int top = (int)ceilf(high - 0.5f), bottom = (int)ceilf(low - 0.5f);
    const int lines = low - high < 0.05f * s ? s : 1, thin = !upright ? 0 : right - left < 0.05f * s ? s : 1;
    const bool lying = level && bottom - top < lines;
    if (lying) { top = (int)floorf((high + low - lines + 1) * 0.5f); bottom = top + lines; }
    const int first = top > from ? top : from, last = bottom < to ? bottom : to;
    if (first >= last) return;

    const uint32_t attributes = p->attributes, texture = p->texture, id = SB_BFE(attributes, 24, 6);
    const int mode = SB_BFE(attributes, 4, 2);
    const bool wire = SB_BFE(attributes, 16, 5) == 0, highlight = SB_BFE(d->control, 1, 1), blending = SB_BFE(d->control, 3, 1);
    const uint32_t alpha = wire ? 31 : SB_BFE(attributes, 16, 5), fog = SB_BFE(attributes, 15, 1) ? NW_FOG : 0;
    const bool keeps = SB_BFE(attributes, 11, 1), equal = SB_BFE(attributes, 14, 1), byW = d->flush >> 1 & 1;
    const bool mask = mode == 3 && id == 0, shadow = mode == 3 && id != 0, straight = p->straight, plain = p->plain;
    const int slack = equal ? (byW ? 0xff : 0x200) : -1, floor = equal ? -slack : -0x2000000;
    const int su = 3 + SB_BFE(texture, 20, 3), sv = 3 + SB_BFE(texture, 23, 3);
    const bool ru = SB_BFE(texture, 16, 1), rv = SB_BFE(texture, 17, 1), fu = SB_BFE(texture, 18, 1), fv = SB_BFE(texture, 19, 1);
    const uint32_t flat[3] = {nw_level(p->corner[0].value[NW_R] * (straight ? 1 : 1 / p->corner[0].value[NW_Q]) + 0.5f),
                              nw_level(p->corner[0].value[NW_G] * (straight ? 1 : 1 / p->corner[0].value[NW_Q]) + 0.5f),
                              nw_level(p->corner[0].value[NW_B] * (straight ? 1 : 1 / p->corner[0].value[NW_Q]) + 0.5f)};
    const nw_v4 lane = {0, 1, 2, 3};
    const nw_v4 steady = (nw_v4){0} + 1 / p->corner[0].value[NW_Q];

    for (int y = first; y < last; y++) {
        float xs[2] = {INFINITY, -INFINITY}, slope[2] = {0, 0}, side[2][NW_VALUES];
        if (lying) {
            for (int i = 0; i < count; i++) {
                if (px[i] < xs[0]) { xs[0] = px[i]; memcpy(side[0], p->corner[i].value, sizeof side[0]); }
                if (px[i] > xs[1]) { xs[1] = px[i]; memcpy(side[1], p->corner[i].value, sizeof side[1]); }
            }
        } else for (int i = 0; i < count; i++) {
            int a = i, b = i + 1 == count ? 0 : i + 1;
            if (py[a] > py[b]) { const int t = a; a = b; b = t; }
            const float middle = y + 0.5f;
            if (middle < py[a] || middle >= py[b]) continue;
            const float lean = (px[b] - px[a]) / (py[b] - py[a]), t = (middle - py[a]) / (py[b] - py[a]), x = px[a] + (px[b] - px[a]) * t;
            const float *va = p->corner[a].value, *vb = p->corner[b].value;
            for (int k = 0; k < 2; k++) if (k ? x > xs[1] || (x == xs[1] && lean > slope[1]) : x < xs[0] || (x == xs[0] && lean < slope[0])) {
                xs[k] = x; slope[k] = lean;
                for (int n = 0; n < NW_VALUES; n++) side[k][n] = va[n] + (vb[n] - va[n]) * t;
            }
        }
        if (!(xs[0] <= xs[1])) continue;
        int start = (int)ceilf(xs[0] - 0.5f), end = (int)ceilf(xs[1] - 0.5f);
        if (end - start < thin) { start = (int)floorf((xs[0] + xs[1] - thin + 1) * 0.5f); end = start + thin; }
        if (end <= start) continue;
        const float across = xs[1] - xs[0] > 1.f / 256 ? 1 / (xs[1] - xs[0]) : 0;
        float grow[NW_VALUES];
        for (int n = 0; n < NW_VALUES; n++) grow[n] = (side[1][n] - side[0][n]) * across;
        const int stop = end < width ? end : width;
        int x = start < 0 ? 0 : start;
        const int wide[2] = {start + (int)fmaxf(s, ceilf(fabsf(slope[0]))), end - (int)fmaxf(s, ceilf(fabsf(slope[1])))};
        const bool rim = !wire || y < top + s || y >= bottom - s;
        int32_t *depth = canvas->depth + (size_t)y * width;
        uint32_t *row = canvas->color + (size_t)y * width, *notes = canvas->attribute + (size_t)y * width;
        for (; x < stop; x += 4) {
            const nw_v4 along = x + 0.5f - xs[0] + lane;
            nw_v4 w = steady;
            if (!straight) w = 1.0f / (side[0][NW_Q] + grow[NW_Q] * along);
            const nw_i4 z = __builtin_convertvector(byW ? w * 4096.f : side[0][NW_Z] + grow[NW_Z] * along, nw_i4);
            const int many = stop - x < 4 ? stop - x : 4;
            if (!mask) {
                const nw_i4 seen = {depth[x], many > 1 ? depth[x + 1] : -0x1000, many > 2 ? depth[x + 2] : -0x1000, many > 3 ? depth[x + 3] : -0x1000};
                const nw_i4 pass = (z <= seen + slack) & (z >= seen + floor);
                if (!(pass[0] | pass[1] | pass[2] | pass[3])) continue;
            }
            const nw_v4 scale = straight ? (nw_v4){1, 1, 1, 1} : w;
            nw_i4 u = {0}, t = {0};
            if (format) {
                const nw_v4 fu4 = (side[0][NW_U] + grow[NW_U] * along) * scale + 1.f / 64, fv4 = (side[0][NW_V] + grow[NW_V] * along) * scale + 1.f / 64;
                u = __builtin_convertvector(fu4 + 16384.f, nw_i4) - 16384;
                t = __builtin_convertvector(fv4 + 16384.f, nw_i4) - 16384;
            }
            nw_v4 r, g, b;
            if (!plain) {
                r = (side[0][NW_R] + grow[NW_R] * along) * scale + 0.5f;
                g = (side[0][NW_G] + grow[NW_G] * along) * scale + 0.5f;
                b = (side[0][NW_B] + grow[NW_B] * along) * scale + 0.5f;
            }
            for (int i = 0; i < many; i++) {
                const int at = x + i;
                const bool pass = z[i] <= depth[at] + slack && z[i] >= depth[at] + floor;
                if (mask) { if (!pass) notes[at] |= NW_STENCIL; continue; }
                if (!pass || (!rim && at >= wide[0] && at < wide[1])) continue;
                const uint32_t note = notes[at];
                if (shadow && (!(note & NW_STENCIL) || (note & 63) == id)) continue;
                uint32_t tr = 255, tg = 255, tb = 255, ta = 31;
                if (format) {
                    const uint32_t texel = nw_texel(d, texture, p->palette, format, nw_turn(u[i], su, ru, fu), nw_turn(t[i], sv, rv, fv), 1u << su);
                    ta = texel >> 24;
                    if (!ta && mode != 1) continue;
                    tr = texel & 255; tg = texel >> 8 & 255; tb = texel >> 16 & 255;
                }
                uint32_t cr = flat[0], cg = flat[1], cb = flat[2];
                if (!plain) { cr = nw_level(r[i]); cg = nw_level(g[i]); cb = nw_level(b[i]); }
                uint32_t oa = (ta + 1) * (alpha + 1) - 1;
                oa >>= 5;
                if (mode == 1) {
                    if (format) { cr = (tr*ta + cr*(31 - ta)) / 31; cg = (tg*ta + cg*(31 - ta)) / 31; cb = (tb*ta + cb*(31 - ta)) / 31; }
                    oa = alpha;
                } else if (mode == 2) {
                    const uint32_t entry = d->toon[cr >> 3], er = nw_five(entry & 31), eg = nw_five(entry >> 5 & 31), eb = nw_five(entry >> 10 & 31);
                    if (highlight) {
                        cg = tg*cr/255 + eg; cb = tb*cr/255 + eb; cr = tr*cr/255 + er;
                        if (cr > 255) cr = 255;
                        if (cg > 255) cg = 255;
                        if (cb > 255) cb = 255;
                    } else { cr = tr*er/255; cg = tg*eg/255; cb = tb*eb/255; }
                } else { cr = tr*cr/255; cg = tg*cg/255; cb = tb*cb/255; }
                if ((int)oa <= d->reference) continue;
                if (oa == 31) {
                    depth[at] = z[i];
                    row[at] = nw_rgb(cr, cg, cb, 31);
                    notes[at] = id | fog | (note & NW_STENCIL);
                    continue;
                }
                if (note & NW_LAYERED && (note >> 8 & 63) == id) continue;
                const uint32_t under = row[at], had = under >> 24;
                if (had) {
                    if (blending) {
                        const uint32_t over = oa + 1, rest = 31 - oa;
                        cr = (cr*over + (under & 255)*rest) >> 5; cg = (cg*over + (under >> 8 & 255)*rest) >> 5; cb = (cb*over + (under >> 16 & 255)*rest) >> 5;
                    }
                    if (oa < had) oa = had;
                }
                row[at] = nw_rgb(cr, cg, cb, oa);
                notes[at] = (note & (63 | NW_STENCIL)) | (note & fog) | NW_LAYERED | id << 8;
                if (keeps) depth[at] = z[i];
            }
        }
    }
}

static __attribute__((noinline)) void nw_draw_polygon(const nw_drawing_t *d, const nw_canvas_t *canvas, const nw_polygon_t *p, int from, int to) {
    switch (SB_BFE(d->control, 0, 1) ? SB_BFE(p->texture, 26, 3) : 0) {
        case 0: nw_fill(d, canvas, p, from, to, 0); break;
        case 1: nw_fill(d, canvas, p, from, to, 1); break;
        case 2: nw_fill(d, canvas, p, from, to, 2); break;
        case 3: nw_fill(d, canvas, p, from, to, 3); break;
        case 4: nw_fill(d, canvas, p, from, to, 4); break;
        case 5: nw_fill(d, canvas, p, from, to, 5); break;
        case 6: nw_fill(d, canvas, p, from, to, 6); break;
        default: nw_fill(d, canvas, p, from, to, 7); break;
    }
}

static void nw_clear_band(const nw_drawing_t *d, const nw_canvas_t *canvas, int from, int to) {
    const int s = canvas->scale, width = NDS_LCD_W * s;
    const size_t start = (size_t)from * width, end = (size_t)to * width;
    const uint32_t note = SB_BFE(d->clear, 24, 6);
    if (!SB_BFE(d->control, 14, 1)) {
        const uint32_t color = nw_rgb(nw_five(d->clear & 31), nw_five(d->clear >> 5 & 31), nw_five(d->clear >> 10 & 31), SB_BFE(d->clear, 16, 5));
        const uint32_t kept = note | (SB_BFE(d->clear, 15, 1) ? NW_FOG : 0);
        const int32_t depth = (int32_t)d->clearDepth;
        for (size_t i = start; i < end; i++) canvas->color[i] = color;
        for (size_t i = start; i < end; i++) canvas->depth[i] = depth;
        for (size_t i = start; i < end; i++) canvas->attribute[i] = kept;
        return;
    }
    const uint16_t *image = (const uint16_t *)d->texels + 0x20000, *distance = image + 0x10000;
    for (int y = from; y < to; y++) for (int x = 0; x < width; x++) {
        const uint32_t cell = (uint32_t)((y / s + d->scroll[1] & 255) << 8 | (x / s + d->scroll[0] & 255)), c = image[cell], z = distance[cell];
        const size_t at = (size_t)y * width + x;
        canvas->color[at] = nw_rgb(nw_five(c & 31), nw_five(c >> 5 & 31), nw_five(c >> 10 & 31), c >> 15 ? 31 : 0);
        canvas->depth[at] = (int32_t)((z & 0x7fff) == 0x7fff ? 0xffffff : (z & 0x7fff) << 9);
        canvas->attribute[at] = note | (z >> 15 ? NW_FOG : 0);
    }
}

static uint32_t nw_outline(const nw_drawing_t *d, const nw_canvas_t *canvas, int x, int y, uint32_t color) {
    const int s = canvas->scale, width = NDS_LCD_W * s, height = NDS_LCD_H * s;
    const size_t at = (size_t)y * width + x;
    const uint32_t id = canvas->attribute[at] & 63, rear = SB_BFE(d->clear, 24, 6);
    const int32_t z = canvas->depth[at], back = (int32_t)d->clearDepth;
    static const int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, -1, 1};
    for (int reach = s; reach > 0; reach = reach > 1 ? 1 : 0) for (int k = 0; k < 4; k++) {
        const int nx = x + dx[k] * reach, ny = y + dy[k] * reach;
        const bool inside = nx >= 0 && ny >= 0 && nx < width && ny < height;
        const size_t edge = (size_t)ny * width + nx;
        if ((inside ? canvas->attribute[edge] & 63 : rear) != id && z < (inside ? canvas->depth[edge] : back)) {
            const uint32_t c = d->edge[id >> 3];
            return nw_rgb(nw_five(c & 31), nw_five(c >> 5 & 31), nw_five(c >> 10 & 31), color >> 24);
        }
    }
    return color;
}

static void nw_finish_band(const nw_drawing_t *d, const nw_canvas_t *canvas, int from, int to) {
    const int width = NDS_LCD_W * canvas->scale;
    const bool edges = SB_BFE(d->control, 5, 1), fogged = SB_BFE(d->control, 7, 1), faint = SB_BFE(d->control, 6, 1);
    const int shift = SB_BFE(d->control, 8, 4);
    const uint32_t fr = nw_five(d->fogColor & 31), fg = nw_five(d->fogColor >> 5 & 31), fb = nw_five(d->fogColor >> 10 & 31), fa = SB_BFE(d->fogColor, 16, 5);
    for (int y = from; y < to; y++) for (int x = 0; x < width; x++) {
        const size_t at = (size_t)y * width + x;
        uint32_t c = canvas->color[at];
        if (!(edges || fogged)) { c -= c >> 5 & 0x070707; canvas->color[at] = (c & 0xffffff) | c >> 24 << 27; continue; }
        const uint32_t note = canvas->attribute[at];
        if (edges && !(note & NW_LAYERED) && c >> 24) c = nw_outline(d, canvas, x, y, c);
        if (fogged && note & NW_FOG) {
            uint32_t z = (uint32_t)canvas->depth[at], place = 0, part = 0;
            if (z >= d->fogOffset) {
                const uint64_t deep = (uint64_t)((z - d->fogOffset) >> 2) << shift;
                place = deep >> 17 >= 32 ? 32 : (uint32_t)(deep >> 17);
                part = place == 32 ? 0 : (uint32_t)deep & 0x1ffff;
            }
            uint32_t dense = (uint32_t)(((uint64_t)d->fog[place] * (0x20000 - part) + (uint64_t)d->fog[place + 1] * part) >> 17);
            if (dense >= 127) dense = 128;
            const uint32_t rest = 128 - dense;
            uint32_t r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255;
            if (!faint) { r = (fr*dense + r*rest) >> 7; g = (fg*dense + g*rest) >> 7; b = (fb*dense + b*rest) >> 7; }
            c = nw_rgb(r, g, b, (fa*dense + (c >> 24)*rest) >> 7);
        }
        c -= c >> 5 & 0x070707;
        canvas->color[at] = (c & 0xffffff) | c >> 24 << 27;
    }
}

static void nw_work(void *context) {
    nw_drawing_t *d = context;
    for (int task; (task = atomic_fetch_add(&d->next, 1)) < d->tasks;) {
        const nw_canvas_t *canvas = &d->canvas[task / NW_BANDS];
        const int lines = NW_BAND_LINES * canvas->scale, from = task % NW_BANDS * lines, to = from + lines;
        nw_clear_band(d, canvas, from, to);
        bool masking = false;
        for (int i = 0; i < d->count; i++) {
            const nw_polygon_t *p = &d->scene->polygon[d->order[i]];
            const bool mask = SB_BFE(p->attributes, 4, 2) == 3 && SB_BFE(p->attributes, 24, 6) == 0;
            if (mask && !masking) for (size_t k = (size_t)from * NDS_LCD_W * canvas->scale, end = (size_t)to * NDS_LCD_W * canvas->scale; k < end; k++) canvas->attribute[k] &= ~NW_STENCIL;
            masking = mask;
            if ((p->top - 1) * canvas->scale < to && (p->bottom + 2) * canvas->scale > from) nw_draw_polygon(d, canvas, p, from, to);
        }
        if (!SB_BFE(d->control, 5, 1)) nw_finish_band(d, canvas, from, to);
    }
}

static void nw_finish_task(void *context, size_t task) {
    nw_drawing_t *d = context;
    const nw_canvas_t *canvas = &d->canvas[task / NW_BANDS];
    const int lines = NW_BAND_LINES * canvas->scale, from = (int)(task % NW_BANDS) * lines;
    nw_finish_band(d, canvas, from, from + lines);
}

#if __APPLE__
static dispatch_group_t nw_crew;
static dispatch_queue_t nw_crew_queue(void) {
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        nw_crew = dispatch_group_create();
        queue = dispatch_queue_create("nw.nds.models", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_CONCURRENT, QOS_CLASS_USER_INTERACTIVE, 0));
    });
    return queue;
}
#endif

static void nw_models_join(void) {
    nw_drawing_t *d = &nw_drawing;
    if (!d->running) return;
    nw_work(d);
#if __APPLE__
    dispatch_group_wait(nw_crew, DISPATCH_TIME_FOREVER);
    if (SB_BFE(d->control, 5, 1)) dispatch_apply_f((size_t)d->tasks, nw_crew_queue(), d, nw_finish_task);
#else
    if (SB_BFE(d->control, 5, 1)) for (int i = 0; i < d->tasks; i++) nw_finish_task(d, (size_t)i);
#endif
    d->running = false;
}

static void nw_models_swap(void) {
    nw_waiting = nw_whole;
    if (nw_whole) nw_open = !nw_open;
    nw_scene[nw_open].count = 0;
    nw_whole = true;
}

static void nw_models_forget(nds_t *nds) {
    nw_models_join();
    nw_scene[nw_open].count = 0;
    nw_waiting = false;
    nw_whole = nds->gpu.curr_vert == 0;
    nw_view[0] = nw_view[1] = 0; nw_view[2] = NDS_LCD_W; nw_view[3] = NDS_LCD_H;
}

static void nw_models_viewport(uint32_t p) {
    const int x0 = SB_BFE(p, 0, 8), y0 = SB_BFE(p, 8, 8), x1 = SB_BFE(p, 16, 8), y1 = SB_BFE(p, 24, 8);
    if (x1 < x0 || y1 < y0 || y1 >= NDS_LCD_H) return;
    nw_view[0] = x0; nw_view[1] = NDS_LCD_H - 1 - y1; nw_view[2] = x1 - x0 + 1; nw_view[3] = y1 - y0 + 1;
}

static void nw_copy_page(nds_t *nds, uint32_t address, uint32_t *to) {
    uint64_t *key = &nds->mem.vram_translation_cache[SB_BFE(address, 14, 10) * 16 + ((NDS_MEM_4B | NDS_MEM_PPU) & 0xf)];
    if ((*key & ~1023ull) != nds->mem.curr_vram_translation_key) {
        *key = 1;
        nds_ppu_read32(nds, address);
        if (*key == 1) { memset(to, 0, 0x4000); return; }
        if (*key == 0) { for (uint32_t i = 0; i < 0x1000; i++) to[i] = nds_ppu_read32(nds, address + i * 4); return; }
    }
    memcpy(to, nds->mem.vram + (*key & 1023) * 0x4000, 0x4000);
}

static int nw_by_line(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static void nw_models_draw(nds_t *nds, uint32_t *shown, const nw_canvas_t *fine) {
    if (!nw_waiting) return;
    nw_models_join();
    nw_waiting = false;
    nw_drawing_t *d = &nw_drawing;
    const nw_scene_t *scene = &nw_scene[!nw_open];
    d->scene = scene;
    d->flush = nw_flush;
    d->control = nds9_io_read32(nds, NDS_DISP3DCNT);
    d->clear = nds9_io_read32(nds, NDS9_CLEAR_COLOR);
    const uint32_t depth = nds9_io_read16(nds, NDS9_CLEAR_DEPTH) & 0x7fff, scroll = nds9_io_read16(nds, NDS9_CLRIMAGE_OFFSET);
    d->clearDepth = depth == 0x7fff ? 0xffffff : depth << 9;
    d->scroll[0] = scroll & 255; d->scroll[1] = scroll >> 8;
    d->reference = SB_BFE(d->control, 2, 1) ? nds9_io_read8(nds, NDS9_ALPHA_TEST_REF) & 31 : 0;
    for (int i = 0; i < 32; i++) d->toon[i] = nds9_io_read16(nds, NDS9_TOON_TABLE + i * 2);
    for (int i = 0; i < 8; i++) d->edge[i] = nds9_io_read16(nds, NDS9_EDGE_COLOR + i * 2);
    for (int i = 0; i < 34; i++) d->fog[i] = nds9_io_read8(nds, NDS9_FOG_TABLE + (i == 0 ? 0 : i > 32 ? 31 : i - 1)) & 127;
    d->fogColor = nds9_io_read32(nds, NDS9_FOG_COLOR);
    d->fogOffset = (uint32_t)(nds9_io_read16(nds, NDS9_FOG_OFFSET) & 0x7fff) << 9;

    static uint64_t key[NW_POLYGONS];
    for (int i = 0; i < scene->count; i++) {
        const nw_polygon_t *p = &scene->polygon[i];
        const uint64_t line = p->layered ? 1u << 18 | (d->flush & 1 ? 0 : (uint32_t)(p->bottom << 8 | p->top)) : (uint32_t)(p->bottom << 8 | p->top);
        key[i] = line << 16 | (uint32_t)i;
    }
    qsort(key, (size_t)scene->count, sizeof *key, nw_by_line);
    for (int i = 0; i < scene->count; i++) d->order[i] = (int)(key[i] & 0xffff);
    d->count = scene->count;
    for (int i = 0; i < 32; i++) nw_copy_page(nds, NDS_VRAM_TEX_SLOT0 + i * 0x4000, d->texels + i * 0x1000);
    for (int i = 0; i < 6; i++) nw_copy_page(nds, NDS_VRAM_TEX_PAL_SLOT0 + i * 0x4000, d->colors + i * 0x1000);

    d->canvas[0] = (nw_canvas_t){1, shown, nw_attribute, nw_depth};
    d->canvases = 1;
    if (fine) d->canvas[d->canvases++] = *fine;
    d->tasks = d->canvases * NW_BANDS;
    atomic_store(&d->next, 0);
    d->running = true;
#if __APPLE__
    for (int i = fine ? fine->scale / 2 + 1 : 1; i > 0; i--) dispatch_group_async_f((nw_crew_queue(), nw_crew), nw_crew_queue(), d, nw_work);
#endif
}
