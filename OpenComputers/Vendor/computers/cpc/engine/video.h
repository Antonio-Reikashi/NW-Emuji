// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "machine.h"

#define VIEW_X 160
#define VIEW_Y 32
#define LINE_PX 1024
#define BLACK 32

static const uint8_t crtcMask[18] = {
    0xff, 0xff, 0xff, 0xff, 0x7f, 0x1f, 0x7f, 0x7f, 0xff,
    0x1f, 0x7f, 0x1f, 0x3f, 0xff, 0x3f, 0xff, 0x3f, 0xff
};

static const uint8_t hardwareColour[32] = {
    13, 13, 19, 25, 1, 7, 10, 16, 7, 25, 24, 26, 6, 8, 15, 17,
    1, 19, 18, 20, 0, 2, 9, 11, 4, 22, 21, 23, 3, 5, 12, 14
};

static void paletteBuild(Machine *m) {
    static const uint8_t level[3] = { 0, 0x7f, 0xff };
    for (int i = 0; i < 32; i++) {
        unsigned c = hardwareColour[i];
        uint32_t r = level[c / 3 % 3], g = level[c / 9], b = level[c % 3];
        if (m->green) {
            uint32_t y = c * 255 / 26;
            r = y / 10;
            g = y;
            b = y / 4;
        }
        m->palette[i] = 0xff000000u | b << 16 | g << 8 | r;
    }
    m->palette[BLACK] = 0xff000000u;
}

static inline void beamRetrace(Machine *m) {
    m->beam.y = 0;
    m->front ^= 1;
    m->frameDone = true;
}

static inline void beamLine(Machine *m, int32_t x) {
    m->beam.x = x;
    if (++m->beam.y >= 340) beamRetrace(m);
}

static void crtcVsyncStart(Machine *m) {
    CRTC *c = &m->crtc;
    if (c->vs) return;
    c->vs = true;
    c->vsCount = 0;
    m->ga.hsSinceVs = 0;
    if (m->beam.y >= 240) beamRetrace(m);
}

static inline uint8_t crtcVsyncWidth(const CRTC *c) {
    uint8_t w = c->type == 1 || c->type == 2 ? 0 : c->reg[3] >> 4;
    return w ? w : 16;
}

static inline uint8_t crtcHsyncWidth(const CRTC *c) {
    uint8_t w = c->reg[3] & 15;
    return w || c->type < 2 ? w : 16;
}

static void crtcRowStart(Machine *m) {
    CRTC *c = &m->crtc;
    if (c->c4 == c->reg[6]) c->vde = false;
    if (c->c4 == c->reg[7]) crtcVsyncStart(m);
}

static void crtcFrameStart(Machine *m) {
    CRTC *c = &m->crtc;
    c->inAdjust = false;
    c->adjust = 0;
    c->c4 = 0;
    c->c9 = 0;
    c->vde = true;
    c->maRow = (uint16_t)(c->reg[12] << 8 | c->reg[13]);
    crtcRowStart(m);
}

static void crtcNewLine(Machine *m) {
    CRTC *c = &m->crtc;
    if (c->vs && ++c->vsCount >= crtcVsyncWidth(c)) c->vs = false;
    if (c->inAdjust && ++c->adjust >= c->reg[5]) {
        crtcFrameStart(m);
    } else if (c->c9 == c->reg[9]) {
        c->c9 = 0;
        if (!c->inAdjust && c->c4 == c->reg[4]) {
            if (c->reg[5]) {
                c->inAdjust = true;
                c->adjust = 0;
                c->c4 = (c->c4 + 1) & 127;
                crtcRowStart(m);
            } else {
                crtcFrameStart(m);
            }
        } else {
            c->c4 = (c->c4 + 1) & 127;
            crtcRowStart(m);
        }
    } else {
        c->c9 = (c->c9 + 1) & 31;
    }
    if (c->type == 1 && c->c4 == 0 && !c->inAdjust) c->maRow = (uint16_t)(c->reg[12] << 8 | c->reg[13]);
}

static void crtcWrite(Machine *m, uint8_t v) {
    CRTC *c = &m->crtc;
    if (c->sel > 15 || (c->sel > 13 && c->type > 2)) return;
    c->reg[c->sel] = v & crtcMask[c->sel];
    if (c->sel == 7 && c->c4 == c->reg[7] && c->type != 2) crtcVsyncStart(m);
    if (c->sel == 6 && c->type == 1) c->vde = c->c4 < c->reg[6] && !c->inAdjust;
}

static uint8_t crtcRead(const CRTC *c) {
    uint8_t s = c->sel;
    if (c->type > 2) {
        static const uint8_t map[8] = { 16, 17, 10, 11, 12, 13, 14, 15 };
        return c->reg[map[s & 7]];
    }
    if (s == 31 && c->type == 1) return 0xff;
    if (s >= 14 && s <= 17) return c->reg[s];
    if ((s == 12 || s == 13) && c->type == 0) return c->reg[s];
    return 0;
}

static uint8_t crtcStatus(const CRTC *c) {
    if (c->type == 1) return c->vde ? 0 : 0x20;
    if (c->type > 2) return crtcRead(c);
    return 0xff;
}

static inline void gateHsyncEnd(Machine *m) {
    GateArray *g = &m->ga;
    g->intCount++;
    if (g->hsSinceVs < 64) g->hsSinceVs++;
    if (g->hsSinceVs == 2) {
        if (g->intCount >= 32) g->irq = true;
        g->intCount = 0;
    }
    if (g->intCount >= 52) {
        g->intCount = 0;
        g->irq = true;
    }
}

static inline void pixelsByte(const Machine *m, uint32_t *d, uint8_t v) {
    const uint8_t *ink = m->ga.ink;
    const uint32_t *pal = m->palette;
    switch (m->ga.mode) {
    case 0: {
        uint32_t a = pal[ink[(v >> 7 & 1) | (v >> 2 & 2) | (v >> 3 & 4) | (v << 2 & 8)]];
        uint32_t b = pal[ink[(v >> 6 & 1) | (v >> 1 & 2) | (v >> 2 & 4) | (v << 3 & 8)]];
        d[0] = d[1] = d[2] = d[3] = a;
        d[4] = d[5] = d[6] = d[7] = b;
        break;
    }
    case 1:
        for (int i = 0; i < 4; i++) d[i * 2] = d[i * 2 + 1] = pal[ink[(v >> (7 - i) & 1) | ((v >> (3 - i) & 1) << 1)]];
        break;
    case 2: {
        uint32_t c[2] = { pal[ink[0]], pal[ink[1]] };
        for (int i = 0; i < 8; i++) d[i] = c[v >> (7 - i) & 1];
        break;
    }
    default: {
        uint32_t a = pal[ink[(v >> 7 & 1) | (v >> 2 & 2)]];
        uint32_t b = pal[ink[(v >> 6 & 1) | (v >> 1 & 2)]];
        d[0] = d[1] = d[2] = d[3] = a;
        d[4] = d[5] = d[6] = d[7] = b;
    }
    }
}

static inline void videoDraw(Machine *m, bool de) {
    int32_t x = m->beam.x - VIEW_X, y = m->beam.y - VIEW_Y;
    if (y < 0 || y >= FB_H || x <= -16 || x >= FB_W) return;
    uint32_t tmp[16];
    uint32_t *row = m->fb[m->front ^ 1] + y * FB_W;
    bool whole = x >= 0 && x <= FB_W - 16;
    uint32_t *d = whole ? row + x : tmp;
    const CRTC *c = &m->crtc;
    if (c->hs || m->ga.hsSinceVs < 26) {
        for (int i = 0; i < 16; i++) d[i] = m->palette[BLACK];
    } else if (de) {
        uint32_t a = (c->ma & 0x3000u) << 2 | (c->c9 & 7u) << 11 | (c->ma & 0x3ffu) << 1;
        const uint8_t *p = &m->ram[a >> 14][a & 0x3fff];
        pixelsByte(m, d, p[0]);
        pixelsByte(m, d + 8, p[1]);
    } else {
        uint32_t b = m->palette[m->ga.ink[16]];
        for (int i = 0; i < 16; i++) d[i] = b;
    }
    if (!whole) for (int i = 0; i < 16; i++) if (x + i >= 0 && x + i < FB_W) row[x + i] = tmp[i];
}

static inline void tick(Machine *m) {
    CRTC *c = &m->crtc;
    GateArray *g = &m->ga;
    Beam *b = &m->beam;
    m->now++;

    if (c->c0 == c->reg[0]) {
        c->c0 = 0;
        crtcNewLine(m);
        c->hde = true;
        c->ma = c->maRow;
    } else {
        c->c0++;
        c->ma = (c->ma + 1) & 0x3fff;
    }
    if (c->c0 == c->reg[1]) {
        c->hde = false;
        if (c->c9 == c->reg[9]) c->maRow = c->ma;
    }
    bool wasHs = c->hs;
    if (c->hs && ((++c->hsCount) & 15) == (crtcHsyncWidth(c) & 15)) c->hs = false;
    if (c->c0 == c->reg[2] && !c->hs && crtcHsyncWidth(c)) {
        c->hs = true;
        c->hsCount = 0;
        g->hsTicks = 0;
    }

    b->x += 16;
    b->sinceSync++;
    if (c->hs) {
        if (g->hsTicks < 16) g->hsTicks++;
        if (g->hsTicks == 3) g->mode = g->config & 3;
    }
    bool pulse = c->hs && g->hsTicks >= 3 && g->hsTicks < 7;
    if (!pulse && g->hsTicks >= 3 && g->hsTicks < 32) {
        int width = c->hs ? 4 : g->hsTicks - 2;
        if (width > 4) width = 4;
        g->hsTicks |= 32;
        if (b->sinceSync >= 48) {
            b->sinceSync = 0;
            beamLine(m, 8 * width);
        }
    } else if (b->x >= 72 * 16) {
        b->sinceSync = 8;
        beamLine(m, b->x - LINE_PX);
    }
    if (wasHs && !c->hs) gateHsyncEnd(m);

    uint8_t skew = c->type == 1 || c->type == 2 ? 0 : c->reg[8] >> 4 & 3;
    c->deDelay = (uint8_t)(c->deDelay << 1 | (c->hde && c->vde));
    if (m->draw) videoDraw(m, skew != 3 && (c->deDelay >> skew & 1));
}
