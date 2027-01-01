// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "machine.h"

static void psgTables(Machine *m) {
    static const uint16_t level[16] = { 0, 900, 1340, 1910, 2770, 4050, 5550, 8970, 11080, 17350, 23110, 29480, 37380, 45040, 55590, 65535 };
    for (int i = 0; i < 16; i++) m->volume[i] = level[i] * 9000 / 65535;
    const double centre = (FIR_TAPS * FIR_PHASES - 1) / 2.0, cut = 19000.0 / 125000.0 / FIR_PHASES;
    for (int p = 0; p < FIR_PHASES; p++) {
        double w[FIR_TAPS], sum = 0;
        for (int t = 0; t < FIR_TAPS; t++) {
            double x = t * FIR_PHASES + (FIR_PHASES - 1 - p) - centre, a = 2 * M_PI * cut * x;
            double u = (t * FIR_PHASES + (FIR_PHASES - 1 - p)) / (double)(FIR_TAPS * FIR_PHASES - 1);
            double window = 0.42 - 0.5 * cos(2 * M_PI * u) + 0.08 * cos(4 * M_PI * u);
            w[t] = (fabs(x) < 1e-9 ? 1 : sin(a) / a) * window;
            sum += w[t];
        }
        for (int t = 0; t < FIR_TAPS; t++) m->fir[p][t] = (int16_t)lrint(w[t] / sum * 32000);
    }
}

static void psgReset(PSG *p, uint64_t now) {
    memset(p, 0, sizeof *p);
    p->lfsr = 1;
    p->time = now;
    p->reg[7] = 0x3f;
}

static inline uint8_t envLevel(const PSG *p) {
    return p->envStep ^ p->envAttack;
}

static inline void envAdvance(PSG *p) {
    if (p->envHold) return;
    if (p->envStep) {
        p->envStep--;
        return;
    }
    uint8_t shape = p->reg[13];
    if (!(shape & 8)) {
        p->envHold = true;
        p->envStep = 0;
        p->envAttack = 0;
        return;
    }
    if (shape & 1) {
        p->envHold = true;
        if (shape & 2) p->envAttack ^= 15;
        p->envStep = 0;
        return;
    }
    if (shape & 2) p->envAttack ^= 15;
    p->envStep = 15;
}

static void psgStep(Machine *m) {
    PSG *p = &m->psg;
    for (int i = 0; i < 3; i++) {
        uint16_t period = (uint16_t)((p->reg[i * 2 + 1] & 15) << 8 | p->reg[i * 2]);
        if (++p->tone[i] >= period) {
            p->tone[i] = 0;
            p->out[i] ^= 1;
        }
    }
    p->half ^= 1;
    if (p->half) {
        if (++p->noise >= (p->reg[6] & 31)) {
            p->noise = 0;
            p->lfsr = p->lfsr >> 1 | ((p->lfsr ^ p->lfsr >> 3) & 1) << 16;
        }
        uint16_t period = (uint16_t)(p->reg[12] << 8 | p->reg[11]);
        if (++p->envCount >= period) {
            p->envCount = 0;
            envAdvance(p);
        }
    }
    int32_t v[3];
    uint8_t mix = p->reg[7];
    for (int i = 0; i < 3; i++) {
        bool on = (p->out[i] | (mix >> i & 1)) && ((p->lfsr & 1) | (mix >> (i + 3) & 1));
        uint8_t a = p->reg[8 + i];
        v[i] = on ? m->volume[a & 16 ? envLevel(p) & 15 : a & 15] : 0;
    }
    p->histPos = (p->histPos + 1) % FIR_TAPS;
    p->hist[p->histPos][0] = (int16_t)(v[0] + v[1] * 3 / 4 + v[2] / 3);
    p->hist[p->histPos][1] = (int16_t)(v[2] + v[1] * 3 / 4 + v[0] / 3);
    p->phase += 48;
    if (p->phase < 125) return;
    p->phase -= 125;
    if (m->audioCount >= AUDIO_MAX) return;
    const int16_t *f = m->fir[p->phase < FIR_PHASES ? p->phase : FIR_PHASES - 1];
    int64_t sum[2] = { 0, 0 };
    for (int t = 0, k = p->histPos; t < FIR_TAPS; t++) {
        sum[0] += f[t] * p->hist[k][0];
        sum[1] += f[t] * p->hist[k][1];
        k = k ? k - 1 : FIR_TAPS - 1;
    }
    for (int s = 0; s < 2; s++) {
        int32_t x = (int32_t)(sum[s] >> 15);
        p->dcOut[s] = (x - p->dcIn[s]) * 256 + p->dcOut[s] - p->dcOut[s] / 512;
        p->dcIn[s] = x;
        int32_t y = p->dcOut[s] / 256;
        m->audio[m->audioCount][s] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
    }
    m->audioCount++;
}

static void psgSync(Machine *m) {
    while (m->psg.time + 8 <= m->now) {
        m->psg.time += 8;
        psgStep(m);
    }
}

static void psgWrite(Machine *m, uint8_t v) {
    static const uint8_t mask[16] = { 255, 15, 255, 15, 255, 15, 31, 255, 31, 31, 31, 255, 255, 15, 255, 255 };
    PSG *p = &m->psg;
    if (p->sel > 15) return;
    psgSync(m);
    p->reg[p->sel] = v & mask[p->sel];
    if (p->sel == 13) {
        p->envCount = 0;
        p->envStep = 15;
        p->envAttack = v & 4 ? 15 : 0;
        p->envHold = false;
    }
}
