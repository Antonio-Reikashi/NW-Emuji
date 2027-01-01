// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxk.h"
#include <switch.h>
#include <malloc.h>
#include <math.h>
#include <string.h>

#define RATE 48000
#define FRAMES 480
#define NBUF 4
#define NVOICE 16
#define PLUCK_MAX 1024

typedef struct {
    int on, wave;
    float freq, freq_to, phase, t, dur, vol, gl, gr, att, rel;
    uint32_t seed;
    float pl[PLUCK_MAX];
    int pl_len, pl_pos;
} Voice;

static AudioOutBuffer bufs[NBUF];
static int16_t *data[NBUF];
static Voice voices[NVOICE];
static Mutex mtx;
static Thread thread;
static volatile int running;
static int started;
static float master = 0.8f;
static volatile float peak_l, peak_r;

static float rnd(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return (float)(*s >> 8) / 8388608.0f - 1.0f;
}

static void mix(int16_t *out)
{
    static float acc[FRAMES * 2];
    memset(acc, 0, sizeof(acc));
    const float dt = 1.0f / RATE;
    mutexLock(&mtx);
    for (int v = 0; v < NVOICE; v++) {
        Voice *s = &voices[v];
        if (!s->on) continue;
        for (int i = 0; i < FRAMES; i++) {
            if (s->t < 0) { s->t += dt; continue; }
            if (s->t >= s->dur + s->rel) { s->on = 0; break; }
            float env = s->t < s->att ? s->t / s->att : 1.0f;
            if (s->t > s->dur) env *= 1.0f - (s->t - s->dur) / s->rel;
            float f = s->freq;
            if (s->freq_to != s->freq) {
                float k = s->t / s->dur;
                if (k > 1) k = 1;
                f = s->freq + (s->freq_to - s->freq) * k;
            }
            float x;
            switch (s->wave) {
            case NK_TRI: x = 1.0f - 4.0f * fabsf(s->phase - 0.5f); break;
            case NK_SQUARE: x = s->phase < 0.5f ? 0.6f : -0.6f; break;
            case NK_NOISE: x = rnd(&s->seed); break;
            case NK_PLUCK: {
                int p = s->pl_pos, q = (p + 1) % s->pl_len;
                x = s->pl[p];
                s->pl[p] = 0.4985f * (s->pl[p] + s->pl[q]);
                s->pl_pos = q;
                break;
            }
            default: x = sinf(s->phase * 6.2831853f); break;
            }
            s->phase += f * dt;
            if (s->phase >= 1.0f) s->phase -= 1.0f;
            x *= env * s->vol;
            acc[i * 2] += x * s->gl;
            acc[i * 2 + 1] += x * s->gr;
            s->t += dt;
        }
    }
    mutexUnlock(&mtx);
    float pl = 0, pr = 0;
    for (int i = 0; i < FRAMES * 2; i++) {
        float x = acc[i] * master;
        x = x / (1.0f + fabsf(x) * 0.25f);
        if (x > 1) x = 1;
        if (x < -1) x = -1;
        float ax = fabsf(x);
        if (i & 1) { if (ax > pr) pr = ax; } else { if (ax > pl) pl = ax; }
        out[i] = (int16_t)(x * 32000.0f);
    }
    peak_l = pl > peak_l ? pl : peak_l * 0.9f;
    peak_r = pr > peak_r ? pr : peak_r * 0.9f;
}

static void audio_thread(void *arg)
{
    (void)arg;
    while (running) {
        AudioOutBuffer *rel = NULL;
        u32 count = 0;
        if (R_FAILED(audoutWaitPlayFinish(&rel, &count, 100000000ULL)) || !rel || !count) continue;
        while (rel && count) {
            mix((int16_t *)rel->buffer);
            audoutAppendAudioOutBuffer(rel);
            rel = NULL; count = 0;
            if (R_FAILED(audoutGetReleasedAudioOutBuffer(&rel, &count))) break;
        }
    }
}

int nk_audio_init(void)
{
    if (started) return 1;
    if (R_FAILED(audoutInitialize())) return 0;
    if (R_FAILED(audoutStartAudioOut())) { audoutExit(); return 0; }
    mutexInit(&mtx);
    size_t size = (FRAMES * 2 * sizeof(int16_t) + 0xfff) & ~(size_t)0xfff;
    for (int i = 0; i < NBUF; i++) {
        data[i] = (int16_t *)memalign(0x1000, size);
        memset(data[i], 0, size);
        bufs[i].next = NULL;
        bufs[i].buffer = data[i];
        bufs[i].buffer_size = size;
        bufs[i].data_size = FRAMES * 2 * sizeof(int16_t);
        bufs[i].data_offset = 0;
        audoutAppendAudioOutBuffer(&bufs[i]);
    }
    running = 1;
    if (R_FAILED(threadCreate(&thread, audio_thread, NULL, NULL, 0x8000, 0x2B, -2)) || R_FAILED(threadStart(&thread))) {
        running = 0;
        audoutStopAudioOut();
        audoutExit();
        return 0;
    }
    started = 1;
    return 1;
}

void nk_audio_exit(void)
{
    if (!started) return;
    running = 0;
    threadWaitForExit(&thread);
    threadClose(&thread);
    audoutStopAudioOut();
    audoutExit();
    for (int i = 0; i < NBUF; i++) free(data[i]);
    started = 0;
}

void nk_tone(int wave, float freq, float seconds, float volume, float pan, float attack, float release, float bend)
{
    nk_tone_at(0, wave, freq, seconds, volume, pan, attack, release, bend);
}

void nk_tone_at(float delay, int wave, float freq, float seconds, float volume, float pan, float attack, float release, float bend)
{
    if (!started || volume <= 0) return;
    mutexLock(&mtx);
    int pick = 0;
    float oldest = -1;
    for (int v = 0; v < NVOICE; v++) {
        if (!voices[v].on) { pick = v; oldest = 1e9f; break; }
        if (voices[v].t > oldest) { oldest = voices[v].t; pick = v; }
    }
    Voice *s = &voices[pick];
    uint32_t seed = s->seed ? s->seed : 0x2545F491u + (uint32_t)pick * 977u;
    memset(s, 0, offsetof(Voice, pl));
    s->seed = seed;
    s->wave = wave;
    s->freq = freq;
    s->freq_to = bend > 0 ? freq * bend : freq;
    s->dur = seconds;
    s->vol = volume;
    s->att = attack > 0.0005f ? attack : 0.0005f;
    s->rel = release > 0.001f ? release : 0.001f;
    if (pan < -1) pan = -1;
    if (pan > 1) pan = 1;
    s->gl = sqrtf(0.5f * (1.0f - pan));
    s->gr = sqrtf(0.5f * (1.0f + pan));
    if (wave == NK_PLUCK) {
        int n = (int)(RATE / (freq > 50 ? freq : 50));
        if (n > PLUCK_MAX) n = PLUCK_MAX;
        if (n < 2) n = 2;
        s->pl_len = n;
        s->pl_pos = 0;
        for (int i = 0; i < n; i++) s->pl[i] = rnd(&s->seed);
    }
    s->t = delay > 0 ? -delay : 0;
    s->on = 1;
    mutexUnlock(&mtx);
}

void nk_audio_volume(float v) { master = v < 0 ? 0 : v > 1 ? 1 : v; }
float nk_audio_peak(void) { return peak_l > peak_r ? peak_l : peak_r; }
float nk_audio_peak_lr(int ch) { return ch ? peak_r : peak_l; }
