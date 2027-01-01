// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform.h"
#include "gen_assets_switch.h"
#include "nxk.h"
#include <switch.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static int want_quit, sound_on = 1;
static float view_s = 1, view_x;

int plat_init(int argc, char **argv, Options *o)
{
    (void)argc; (void)argv; (void)o;
    if (!nk_init()) return 0;
    nk_audio_init();
    return 1;
}

int plat_frame_begin(void)
{
    if (want_quit) return 0;
    if (!nk_begin(nk_rgba(7, 7, 12, 255))) return 0;
    float lw = 960 * plat_scale(), lh = 544 * plat_scale();
    view_s = nk_fb_h() / lh;
    view_x = (nk_fb_w() - lw * view_s) * 0.5f;
    nk_view(view_s, view_x, 0);
    return 1;
}

void plat_frame_end(void) { nk_end(); }

float plat_frame_dt(void) { return nk_frame_ms() / 1000.0f; }

void plat_post_video(void) {}

unsigned plat_buttons(void)
{
    const NkInput *in = nk_input();
    uint64_t x = in->held;
    unsigned b = 0;
    if (x & NK_UP) b |= BTN_UP;
    if (x & NK_DOWN) b |= BTN_DOWN;
    if (x & NK_LEFT) b |= BTN_LEFT;
    if (x & NK_RIGHT) b |= BTN_RIGHT;
    if (x & NK_A) b |= BTN_OK;
    if (x & NK_B) b |= BTN_BACK;
    if (x & NK_X) b |= BTN_TRI;
    if (x & NK_Y) b |= BTN_SQR;
    if (x & NK_PLUS) b |= BTN_START;
    if (x & NK_MINUS) b |= BTN_SELECT;
    if (x & (NK_L | NK_ZL)) b |= BTN_L;
    if (x & (NK_R | NK_ZR)) b |= BTN_R;
    if (in->lx < -0.55f) b |= BTN_LEFT;
    if (in->lx > 0.55f) b |= BTN_RIGHT;
    if (in->ly < -0.55f) b |= BTN_UP;
    if (in->ly > 0.55f) b |= BTN_DOWN;
    return b;
}

static void to_logical(float tx, float ty, float *x, float *y)
{
    float fx = tx * nk_fb_w() / 1280.0f, fy = ty * nk_fb_h() / 720.0f;
    *x = (fx - view_x) / view_s / plat_scale();
    *y = fy / view_s / plat_scale();
}

int plat_tap(float *x, float *y)
{
    const NkInput *in = nk_input();
    if (!in->tap) return 0;
    to_logical(in->tap_x, in->tap_y, x, y);
    return 1;
}

int plat_swipe(float *dx, float *dy)
{
    const NkInput *in = nk_input();
    if (!in->swipe) return 0;
    float k = nk_fb_w() / 1280.0f / view_s / plat_scale();
    *dx = in->swipe_dx * k;
    *dy = in->swipe_dy * k;
    return 1;
}

void plat_sound(int id)
{
    if (!sound_on) return;
    switch (id) {
    case SND_MOVE: nk_tone(NK_PLUCK, 1568.0f, 0.15f, 0.10f, 0, 0.001f, 0.1f, 1); break;
    case SND_OPEN:
        nk_tone(NK_PLUCK, 784.0f, 0.4f, 0.22f, -0.2f, 0.001f, 0.3f, 1);
        nk_tone_at(0.06f, NK_PLUCK, 1174.7f, 0.4f, 0.18f, 0.2f, 0.001f, 0.3f, 1);
        break;
    case SND_BACK: nk_tone(NK_PLUCK, 587.3f, 0.3f, 0.16f, 0, 0.001f, 0.2f, 1); break;
    case SND_OK:
        nk_tone(NK_PLUCK, 784.0f, 0.5f, 0.32f, -0.2f, 0.001f, 0.4f, 1);
        nk_tone_at(0.08f, NK_PLUCK, 987.8f, 0.5f, 0.28f, 0, 0.001f, 0.4f, 1);
        nk_tone_at(0.16f, NK_PLUCK, 1174.7f, 0.6f, 0.26f, 0.2f, 0.001f, 0.5f, 1);
        break;
    case SND_BAD: nk_tone(NK_TRI, 220.0f, 0.18f, 0.22f, 0, 0.01f, 0.15f, 0.8f); break;
    case SND_WATER:
        for (int i = 0; i < 4; i++) nk_tone_at(0.12f * i, NK_SINE, 900.0f + 180.0f * i, 0.05f, 0.12f, -0.4f + 0.25f * i, 0.002f, 0.06f, 1.8f);
        break;
    case SND_GROW:
        nk_tone(NK_PLUCK, 1046.5f, 0.6f, 0.26f, 0, 0.001f, 0.5f, 1);
        nk_tone_at(0.05f, NK_SINE, 2093.0f, 0.25f, 0.06f, 0, 0.02f, 0.3f, 1);
        break;
    case SND_BLOOM: {
        static const float ch[5] = {523.3f, 659.3f, 784.0f, 1046.5f, 1318.5f};
        for (int i = 0; i < 5; i++) nk_tone_at(0.07f * i, NK_PLUCK, ch[i], 0.9f, 0.24f, -0.4f + 0.2f * i, 0.001f, 0.8f, 1);
        nk_tone_at(0.3f, NK_SINE, 2093.0f, 0.6f, 0.05f, 0, 0.1f, 0.6f, 1);
        break;
    }
    case SND_SWISH: nk_tone(NK_NOISE, 1.0f, 0.10f, 0.05f, 0, 0.04f, 0.10f, 1); break;
    default: break;
    }
}

void plat_set_sound(int on) { sound_on = on; }
void plat_request_quit(void) { want_quit = 1; }
long plat_day(void) { return (long)(time(NULL) / 86400); }

int plat_confirm_is_circle(void) { return 1; }

int plat_system_lang(void)
{
    const char *sys = nk_lang_code();
    for (int i = 0; i < LANG_COUNT; i++) if (!strcmp(LANG_CODES[i], sys)) return i;
    return -1;
}

const char *plat_asset_dir(void) { return "romfs:"; }
const char *plat_save_dir(void) { return "sdmc:/switch/WordGarden"; }
int plat_make_save_dir(void) { mkdir("sdmc:/switch", 0777); mkdir("sdmc:/switch/WordGarden", 0777); return 1; }
int plat_want_quit(void) { return want_quit; }

void plat_shutdown(void)
{
    nk_audio_exit();
    nk_exit();
}

int plat_window_w(void) { return nk_fb_w(); }
int plat_window_h(void) { return nk_fb_h(); }
float plat_scale(void) { return 2.0f; }
