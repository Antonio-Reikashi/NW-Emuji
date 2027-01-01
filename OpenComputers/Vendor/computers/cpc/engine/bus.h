// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "fdc.h"
#include "sound.h"
#include "tape.h"
#include "video.h"
#include "z80.h"

static void memoryMap(Machine *m) {
    static const uint8_t banks[8][4] = {
        { 0, 1, 2, 3 }, { 0, 1, 2, 7 }, { 4, 5, 6, 7 }, { 0, 3, 2, 7 }, { 0, 4, 2, 3 }, { 0, 5, 2, 3 }, { 0, 6, 2, 3 }, { 0, 7, 2, 3 }
    };
    const uint8_t *b = banks[m->model == MODEL_6128 ? m->ga.ram & 7 : 0];
    for (int i = 0; i < 4; i++) m->rmap[i] = m->wmap[i] = m->ram[b[i]];
    if (!(m->ga.config & 4)) m->rmap[0] = m->romLow;
    if (!(m->ga.config & 8)) m->rmap[3] = m->ga.rom == 7 && m->hasDos ? m->romDos : m->romBasic;
}

static inline uint8_t busRead(Machine *m, uint16_t a) { return m->rmap[a >> 14][a & 0x3fff]; }
static inline void busWrite(Machine *m, uint16_t a, uint8_t v) { m->wmap[a >> 14][a & 0x3fff] = v; }
static inline void busWait(Machine *m) { tick(m); }
static inline bool busIrq(const Machine *m) { return m->ga.irq; }
static inline void busAck(Machine *m) {
    m->ga.irq = false;
    m->ga.intCount &= 31;
}

static void gateWrite(Machine *m, uint8_t v) {
    GateArray *g = &m->ga;
    switch (v >> 6) {
    case 0: g->pen = v & 16 ? 16 : v & 15; break;
    case 1: g->ink[g->pen] = v & 31; break;
    case 2:
        g->config = v & 15;
        if (v & 16) {
            g->intCount = 0;
            g->irq = false;
        }
        memoryMap(m);
        break;
    default:
        g->ram = v & 7;
        memoryMap(m);
    }
}

static uint8_t keyboardRow(const Machine *m) {
    uint8_t row = m->ppi.c & 15;
    if (row > 9) return 0xff;
    uint8_t v = m->keys[row] | m->keysHit[row] | m->typed[row];
    if (row == 9) v |= m->joy[0];
    if (row == 6) v |= m->joy[1];
    return (uint8_t)~v;
}

static void psgBus(Machine *m) {
    uint8_t mode = m->ppi.c >> 6;
    if (mode == 3) m->psg.sel = m->ppi.a;
    else if (mode == 2) psgWrite(m, m->ppi.a);
}

static uint8_t ppiRead(Machine *m, unsigned port) {
    PPI *p = &m->ppi;
    switch (port) {
    case 0:
        if (!(p->control & 16)) return p->a;
        if (p->c >> 6 != 1) return 0xff;
        if (m->psg.sel == 14) return m->psg.reg[7] & 0x40 ? m->psg.reg[14] & keyboardRow(m) : keyboardRow(m);
        return m->psg.sel < 16 ? m->psg.reg[m->psg.sel] : 0xff;
    case 1:
        if (!(p->control & 2)) return p->b;
        tapeSync(m);
        return (uint8_t)((m->crtc.vs ? 1 : 0) | 0x0e | (m->ntsc ? 0 : 0x10) | 0x60 | (m->tape.level ? 0x80 : 0));
    case 2: {
        uint8_t v = p->c;
        if (p->control & 8) v |= 0xf0;
        if (p->control & 1) v |= 0x0f;
        return v;
    }
    default: return 0xff;
    }
}

static void ppiPortC(Machine *m, uint8_t v) {
    uint8_t was = m->ppi.c;
    m->ppi.c = v;
    tapeMotor(m, v & 16);
    if ((was ^ v) & 0xc0 || v >> 6 >= 2) psgBus(m);
}

static void ppiWrite(Machine *m, unsigned port, uint8_t v) {
    PPI *p = &m->ppi;
    switch (port) {
    case 0:
        p->a = v;
        if (!(p->control & 16)) psgBus(m);
        break;
    case 1: p->b = v; break;
    case 2: ppiPortC(m, v); break;
    default:
        if (v & 0x80) {
            p->control = v;
            p->a = p->b = 0;
            ppiPortC(m, 0);
        } else {
            uint8_t bit = 1 << (v >> 1 & 7);
            ppiPortC(m, v & 1 ? p->c | bit : p->c & ~bit);
        }
    }
}

static uint8_t busIn(Machine *m, uint16_t port) {
    uint8_t v = 0xff;
    if (!(port & 0x4000)) {
        if ((port & 0x300) == 0x200) v &= crtcStatus(&m->crtc);
        if ((port & 0x300) == 0x300) v &= crtcRead(&m->crtc);
    }
    if (!(port & 0x0800)) v &= ppiRead(m, port >> 8 & 3);
    if (!(port & 0x0480) && (port & 0x100) && m->hasDos) v &= port & 1 ? fdcRead(m) : fdcStatus(m);
    return v;
}

static void busOut(Machine *m, uint16_t port, uint8_t v) {
    if ((port & 0xc000) == 0x4000) gateWrite(m, v);
    if (!(port & 0x4000)) {
        if (!(port & 0x300)) m->crtc.sel = v & 31;
        if ((port & 0x300) == 0x100) crtcWrite(m, v);
    }
    if (!(port & 0x2000)) {
        m->ga.rom = v;
        memoryMap(m);
    }
    if (!(port & 0x0800)) ppiWrite(m, port >> 8 & 3, v);
    if (!(port & 0x0480) && m->hasDos) {
        if (!(port & 0x100)) fdcMotor(m, v & 1);
        else if (port & 1) fdcWrite(m, v);
    }
}

static void machineReset(Machine *m, bool cold) {
    uint8_t type = m->crtc.type;
    if (cold) memset(m->ram, 0, sizeof m->ram);
    zReset(&m->cpu);
    memset(&m->crtc, 0, sizeof m->crtc);
    m->crtc.type = type;
    static const uint8_t start[14] = { 63, 40, 46, 0x8e, 38, 0, 25, 30, 0, 7, 0, 0, 0x30, 0 };
    memcpy(m->crtc.reg, start, sizeof start);
    memset(&m->ga, 0, sizeof m->ga);
    memset(m->ga.ink, 0x14, sizeof m->ga.ink);
    m->ppi = (PPI){ .control = 0x9b };
    psgReset(&m->psg, m->now);
    m->audioCount = 0;
    tapeSync(m);
    m->tape.motor = false;
    memset(&m->fdc, 0, sizeof m->fdc);
    memset(m->keys, 0, sizeof m->keys);
    memset(m->keysHit, 0, sizeof m->keysHit);
    memset(m->keysUp, 0, sizeof m->keysUp);
    memset(m->typed, 0, sizeof m->typed);
    memoryMap(m);
}
