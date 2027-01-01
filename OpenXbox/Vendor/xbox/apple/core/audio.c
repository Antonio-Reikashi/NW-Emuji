// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.h"
#include "native/core/irq.h"

#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int apu_out_open(int capacity_bytes, int samples, pthread_cond_t *wake);
void apu_out_close(void);
int apu_out_queued(void);
void apu_out_push(const void *frame, int bytes);
void apu_out_stats(uint32_t *callbacks, uint32_t *short_callbacks);
void nc_audio_set_paused(bool on);

enum { kFrame = 4, kRate = 48000, kFade = 192 };

static struct {
    uint8_t *ring;
    uint32_t capacity;
    int samples;
    _Atomic uint64_t head, tail;
    pthread_cond_t *wake;
    AudioUnit unit;
    bool running;
    pthread_t drain;
    bool draining;
    atomic_bool quit, muted, held, silent;
    atomic_uint calls, shorts;
    int16_t last[2];
    bool gap;
    pthread_mutex_t lock;
} g = {.lock = PTHREAD_MUTEX_INITIALIZER};

static bool still(void)
{
    return atomic_load(&g.held) || nc_paused();
}

static uint32_t take(int16_t *out, uint32_t frames)
{
    const uint64_t tail = atomic_load_explicit(&g.tail, memory_order_relaxed);
    const uint64_t have = (atomic_load_explicit(&g.head, memory_order_acquire) - tail) / kFrame;
    const uint32_t n = have < frames ? (uint32_t)have : frames;
    for (uint32_t done = 0; done < n * kFrame;) {
        const uint32_t at = (uint32_t)((tail + done) % g.capacity), left = g.capacity - at;
        const uint32_t part = n * kFrame - done < left ? n * kFrame - done : left;
        if (out) {
            memcpy((uint8_t *)out + done, g.ring + at, part);
        }
        done += part;
    }
    atomic_store_explicit(&g.tail, tail + n * kFrame, memory_order_release);
    atomic_fetch_add_explicit(&g.calls, 1, memory_order_relaxed);
    if (n < frames) {
        atomic_fetch_add_explicit(&g.shorts, 1, memory_order_relaxed);
    }
    pthread_cond_broadcast(g.wake);
    return n;
}

static OSStatus render(void *ref, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *at, UInt32 bus,
                       UInt32 frames, AudioBufferList *list)
{
    int16_t *out = list->mBuffers[0].mData;
    if (still()) {
        memset(out, 0, frames * kFrame);
        g.gap = true;
        return noErr;
    }
    const uint32_t n = take(out, frames);
    if (n && g.gap) {
        for (uint32_t i = 0; i < n && i < kFade; i++) {
            out[i * 2] = (int16_t)(out[i * 2] * (int)i / kFade);
            out[i * 2 + 1] = (int16_t)(out[i * 2 + 1] * (int)i / kFade);
        }
        g.gap = false;
    }
    if (n) {
        g.last[0] = out[n * 2 - 2];
        g.last[1] = out[n * 2 - 1];
    }
    for (uint32_t i = n; i < frames; i++) {
        const int fall = (int)(i - n) < kFade && !g.gap ? kFade - (int)(i - n) : 0;
        out[i * 2] = (int16_t)(g.last[0] * fall / kFade);
        out[i * 2 + 1] = (int16_t)(g.last[1] * fall / kFade);
    }
    if (n < frames) {
        g.gap = true;
        g.last[0] = g.last[1] = 0;
    }
    if (atomic_load_explicit(&g.muted, memory_order_relaxed)) {
        memset(out, 0, frames * kFrame);
    }
    return noErr;
}

static void *drain_main(void *unused)
{
    pthread_setname_np(pthread_self(), "Xbox Silent Audio");
    const int64_t period = (int64_t)g.samples * 1000000000 / kRate;
    int64_t next = (int64_t)clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    while (!atomic_load(&g.quit)) {
        next += period;
        const int64_t left = next - (int64_t)clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (left > 0) {
            const struct timespec ts = {(time_t)(left / 1000000000), (long)(left % 1000000000)};
            nanosleep(&ts, NULL);
        } else if (left < -period) {
            next -= left;
        }
        if (!still()) {
            take(NULL, (uint32_t)g.samples);
        }
    }
    return NULL;
}

static bool unit_open(void)
{
    AudioComponentDescription want = {.componentType = kAudioUnitType_Output,
                                      .componentManufacturer = kAudioUnitManufacturer_Apple};
#if TARGET_OS_IPHONE
    want.componentSubType = kAudioUnitSubType_RemoteIO;
#else
    want.componentSubType = kAudioUnitSubType_DefaultOutput;
#endif
    AudioComponent found = AudioComponentFindNext(NULL, &want);
    if (!found || AudioComponentInstanceNew(found, &g.unit) != noErr) {
        g.unit = NULL;
        return false;
    }
    const AudioStreamBasicDescription form = {
        .mSampleRate = kRate, .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
        .mBytesPerPacket = kFrame, .mFramesPerPacket = 1, .mBytesPerFrame = kFrame,
        .mChannelsPerFrame = 2, .mBitsPerChannel = 16};
    const AURenderCallbackStruct call = {render, NULL};
    if (AudioUnitSetProperty(g.unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &form, sizeof(form)) ||
        AudioUnitSetProperty(g.unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &call,
                             sizeof(call)) ||
        AudioUnitInitialize(g.unit)) {
        AudioComponentInstanceDispose(g.unit);
        g.unit = NULL;
        return false;
    }
    return true;
}

static void unit_run(bool on)
{
    if (g.unit && on != g.running) {
        if (on) {
            g.running = AudioOutputUnitStart(g.unit) == noErr;
        } else {
            AudioOutputUnitStop(g.unit);
            g.running = false;
        }
    }
}

int apu_out_open(int capacity_bytes, int samples, pthread_cond_t *wake)
{
    pthread_mutex_lock(&g.lock);
    g.capacity = (uint32_t)capacity_bytes;
    g.samples = samples;
    g.wake = wake;
    g.ring = calloc(1, (size_t)capacity_bytes);
    atomic_store(&g.head, 0);
    atomic_store(&g.tail, 0);
    atomic_store(&g.quit, false);
    g.gap = true;
    if (g.ring) {
        if (!atomic_load(&g.silent) && unit_open()) {
            unit_run(!atomic_load(&g.held));
        } else {
            g.draining = pthread_create(&g.drain, NULL, drain_main, NULL) == 0;
        }
    }
    pthread_mutex_unlock(&g.lock);
    return samples * kFrame;
}

void apu_out_close(void)
{
    pthread_mutex_lock(&g.lock);
    if (g.unit) {
        unit_run(false);
        AudioUnitUninitialize(g.unit);
        AudioComponentInstanceDispose(g.unit);
        g.unit = NULL;
    }
    if (g.draining) {
        atomic_store(&g.quit, true);
        pthread_join(g.drain, NULL);
        g.draining = false;
    }
    free(g.ring);
    g.ring = NULL;
    g.capacity = 0;
    g.wake = NULL;
    pthread_mutex_unlock(&g.lock);
}

int apu_out_queued(void)
{
    return (int)(atomic_load_explicit(&g.head, memory_order_acquire) -
                 atomic_load_explicit(&g.tail, memory_order_acquire));
}

void apu_out_push(const void *frame, int bytes)
{
    const uint64_t head = atomic_load_explicit(&g.head, memory_order_relaxed);
    if (!g.ring || bytes <= 0 ||
        head + (uint64_t)bytes - atomic_load_explicit(&g.tail, memory_order_acquire) > g.capacity) {
        return;
    }
    const uint32_t at = (uint32_t)(head % g.capacity), left = g.capacity - at;
    const uint32_t first = (uint32_t)bytes < left ? (uint32_t)bytes : left;
    memcpy(g.ring + at, frame, first);
    memcpy(g.ring, (const uint8_t *)frame + first, (uint32_t)bytes - first);
    atomic_store_explicit(&g.head, head + (uint64_t)bytes, memory_order_release);
}

void apu_out_stats(uint32_t *calls, uint32_t *shorts)
{
    *calls = atomic_exchange(&g.calls, 0);
    *shorts = atomic_exchange(&g.shorts, 0);
}

void nc_audio_set_paused(bool on)
{
    audio_hold(on);
}

void audio_silent(bool on)
{
    atomic_store(&g.silent, on);
}

void audio_muted(bool on)
{
    atomic_store(&g.muted, on);
}

void audio_hold(bool on)
{
    atomic_store(&g.held, on);
    pthread_mutex_lock(&g.lock);
    unit_run(!on);
    pthread_mutex_unlock(&g.lock);
}
