/* Word Garden - platform layer (input, language, paths).
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#ifndef WG_PLATFORM_H
#define WG_PLATFORM_H

enum {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_OK = 1 << 4,
    BTN_BACK = 1 << 5,
    BTN_TRI = 1 << 6, BTN_SQR = 1 << 7,
    BTN_START = 1 << 8, BTN_SELECT = 1 << 9, BTN_L = 1 << 10, BTN_R = 1 << 11,
};

typedef struct {
    int lang;
    int showcase, tour;
    char screen[16];
    int bed, focus;
    int enter_cross;
    char shot[256];
    int shot_frames;
} Options;

int plat_init(int argc, char **argv, Options *o);
void plat_post_video(void);
unsigned plat_buttons(void);
int plat_confirm_is_circle(void);
int plat_system_lang(void);
const char *plat_asset_dir(void);
const char *plat_save_dir(void);
int plat_make_save_dir(void);
int plat_want_quit(void);
void plat_shutdown(void);
int plat_window_w(void);
int plat_window_h(void);
float plat_scale(void);

void opts_parse_cfg(Options *o, const char *text);

#ifdef __SWITCH__
enum { SND_MOVE, SND_OPEN, SND_BACK, SND_OK, SND_BAD, SND_WATER, SND_GROW, SND_BLOOM, SND_SWISH };
int plat_frame_begin(void);
void plat_frame_end(void);
float plat_frame_dt(void);
int plat_tap(float *x, float *y);
int plat_swipe(float *dx, float *dy);
void plat_sound(int id);
void plat_set_sound(int on);
void plat_request_quit(void);
long plat_day(void);
#endif

#endif
