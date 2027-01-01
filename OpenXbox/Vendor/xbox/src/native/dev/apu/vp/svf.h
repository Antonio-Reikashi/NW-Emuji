// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_VOICE_FILTER_H
#define NW_VOICE_FILTER_H

#include <math.h>

enum { F_LP = 1, F_BP = 3 };

typedef struct {
    float f, q;
    float h, b, l;
    int kind;
} sv_filter;

static inline float svf_round(float v)
{
    const float unit = 524288.0f;
    return floorf(v * unit + 0.5f) / unit;
}

static inline void setup_svf(sv_filter *s, float cutoff, float damping, int kind)
{
    s->f = cutoff;
    s->q = damping;
    s->kind = kind;
}

static inline float run_svf(sv_filter *s, float x)
{
    const float high = svf_round(x - s->l - s->q * s->b);
    const float band = svf_round(s->b + s->f * high);
    const float low = svf_round(s->l + s->f * band);
    s->h = high;
    s->b = band;
    s->l = low;
    return s->kind == F_LP ? low : band;
}

#endif
