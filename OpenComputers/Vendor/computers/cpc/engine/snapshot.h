// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bus.h"

static int snapshotCheck(const uint8_t *p, uint32_t n, int *model) {
    if (n < 256 || memcmp(p, "MV - SNA", 8)) return NWC_UNSUPPORTED;
    uint32_t kb = rd16(p + 0x6b);
    if (kb > 576 || (kb & 15)) return NWC_DAMAGED;
    if (p[0x10] >= 2 && p[0x6d] > 3) return NWC_UNSUPPORTED;
    if (n < 256 + (uint64_t)kb * 1024 && !(p[0x10] >= 3 && !kb)) return NWC_DAMAGED;
    if (p[0x10] < 3 && kb < 64) return NWC_DAMAGED;
    *model = p[0x10] >= 2 && p[0x6d] < 3 ? p[0x6d] : MODEL_6128;
    if (kb > 64) *model = MODEL_6128;
    if (p[0x10] >= 3)
        for (uint32_t at = 256 + kb * 1024; at + 8 <= n;) {
            uint32_t length = rd32(p + at + 4);
            if (length > n - at - 8) break;
            if (!memcmp(p + at, "MEM1", 4)) *model = MODEL_6128;
            at += 8 + length;
        }
    return NWC_OK;
}

static void snapshotUnpack(uint8_t *out, const uint8_t *p, uint32_t n) {
    if (n == 65536) {
        memcpy(out, p, n);
        return;
    }
    uint32_t at = 0;
    for (uint32_t i = 0; i < n && at < 65536;) {
        uint8_t v = p[i++];
        if (v != 0xe5) {
            out[at++] = v;
            continue;
        }
        if (i >= n) break;
        unsigned count = p[i++];
        if (!count) {
            out[at++] = 0xe5;
            continue;
        }
        if (i >= n) break;
        v = p[i++];
        while (count-- && at < 65536) out[at++] = v;
    }
}

static int snapshotApply(Machine *m, const uint8_t *p, uint32_t n) {
    int model;
    int e = snapshotCheck(p, n, &model);
    if (e) return e;
    CPU *c = &m->cpu;
    memset(m->ram, 0, sizeof m->ram);
    uint32_t bytes = rd16(p + 0x6b) * 1024u, use = bytes < sizeof m->ram ? bytes : sizeof m->ram;
    memcpy(m->ram, p + 256, use);
    if (p[0x10] >= 3)
        for (uint32_t at = 256 + bytes; at + 8 <= n;) {
            uint32_t length = rd32(p + at + 4);
            if (length > n - at - 8) break;
            if (!memcmp(p + at, "MEM0", 4)) snapshotUnpack(m->ram[0], p + at + 8, length);
            if (!memcmp(p + at, "MEM1", 4)) snapshotUnpack(m->ram[4], p + at + 8, length);
            at += 8 + length;
        }
    c->f = p[0x11]; c->a = p[0x12]; c->bc = rd16(p + 0x13); c->de = rd16(p + 0x15); c->hl = rd16(p + 0x17);
    c->r = p[0x19]; c->i = p[0x1a]; c->iff1 = p[0x1b] & 1; c->iff2 = p[0x1c] & 1;
    c->ix = rd16(p + 0x1d); c->iy = rd16(p + 0x1f); c->sp = rd16(p + 0x21); c->pc = rd16(p + 0x23);
    c->im = p[0x25] > 2 ? 1 : p[0x25];
    c->af2 = rd16(p + 0x26); c->bc2 = rd16(p + 0x28); c->de2 = rd16(p + 0x2a); c->hl2 = rd16(p + 0x2c);
    c->halted = c->eiDelay = false;
    m->ga.pen = p[0x2e] & 16 ? 16 : p[0x2e] & 15;
    for (int i = 0; i < 17; i++) m->ga.ink[i] = p[0x2f + i] & 31;
    m->ga.config = p[0x40] & 15;
    m->ga.mode = p[0x40] & 3;
    m->ga.ram = p[0x41] & 7;
    m->ga.rom = p[0x55];
    if (p[0x10] >= 3 && p[0xa4] < 5) m->crtc.type = p[0xa4];
    m->crtc.sel = p[0x42] & 31;
    for (int i = 0; i < 16; i++) m->crtc.reg[i] = p[0x43 + i] & crtcMask[i];
    m->ppi = (PPI){ p[0x56], p[0x57], p[0x58], p[0x59] | 0x80 };
    m->psg.sel = p[0x5a];
    for (int i = 0; i < 16; i++) {
        uint8_t sel = m->psg.sel;
        m->psg.sel = (uint8_t)i;
        psgWrite(m, p[0x5b + i]);
        m->psg.sel = sel;
    }
    tapeMotor(m, m->ppi.c & 16);
    if (p[0x10] >= 3) {
        fdcMotor(m, p[0x9c] & 1);
        for (int i = 0; i < 2; i++) m->fdc.cyl[i] = p[0x9d + i] < MAX_TRACKS ? p[0x9d + i] : 0;
        m->ga.intCount = p[0xb3] % 52;
        m->ga.irq = p[0xb4] & 1;
    }
    memoryMap(m);
    return NWC_OK;
}
