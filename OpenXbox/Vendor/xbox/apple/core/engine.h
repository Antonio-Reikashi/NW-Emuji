// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef XBOXC_ENGINE_H_
#define XBOXC_ENGINE_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FrameView {
    int slot;
    uint32_t gen, swap_id, w, h;
    uint64_t value;
    void *texture;
} FrameView;

bool engine_frame_take(FrameView *out);
void engine_frame_wait(const FrameView *f);
void engine_frame_give(const FrameView *f);

void present_surface(void *layer, uint32_t width, uint32_t height);
void present_start(void);
void present_stop(void);
void present_wake(void);
void present_redraw(void);
float engine_aspect(void);
void present_modes(int upscale, int frame_gen);
void present_counts(uint32_t *presented, uint32_t *generated);

void audio_silent(bool on);
void audio_muted(bool on);
void audio_hold(bool on);

#ifdef __cplusplus
}
#endif

#endif
