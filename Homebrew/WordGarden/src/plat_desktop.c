/* Word Garden - desktop platform (development and screenshot rendering only).
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#include "platform.h"
#include "gen_assets.h"
#include <SDL2/SDL.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>

static char assets[512] = "build/assets-vita";
static char savedir[512] = "build/save-desktop";
static float scale = 1.0f;
static int quit, enter_cross;

int plat_init(int argc, char **argv, Options *o)
{
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(a, "--assets")) { strncpy(assets, v, sizeof(assets) - 1); i++; }
        else if (!strcmp(a, "--save")) { strncpy(savedir, v, sizeof(savedir) - 1); i++; }
        else if (!strcmp(a, "--scale")) { scale = (float)atof(v); i++; }
        else if (!strcmp(a, "--shot")) { strncpy(o->shot, v, sizeof(o->shot) - 1); i++; }
        else if (!strcmp(a, "--frames")) { o->shot_frames = atoi(v); i++; }
        else if (a[0] == '-' && a[1] == '-') {
            char kv[300];
            snprintf(kv, sizeof(kv), "%s=%s", a + 2, (v[0] && v[0] != '-') ? v : "1");
            opts_parse_cfg(o, kv);
            if (v[0] && v[0] != '-') i++;
        }
    }
    enter_cross = o->enter_cross == 1;
    return 1;
}

void plat_post_video(void) {}

unsigned plat_buttons(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev))
        if (ev.type == SDL_QUIT) quit = 1;
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    unsigned b = 0;
    if (k[SDL_SCANCODE_UP]) b |= BTN_UP;
    if (k[SDL_SCANCODE_DOWN]) b |= BTN_DOWN;
    if (k[SDL_SCANCODE_LEFT]) b |= BTN_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) b |= BTN_RIGHT;
    if (k[SDL_SCANCODE_Z] || k[SDL_SCANCODE_SPACE]) b |= BTN_OK;
    if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_BACKSPACE]) b |= BTN_BACK;
    if (k[SDL_SCANCODE_A]) b |= BTN_TRI;
    if (k[SDL_SCANCODE_S]) b |= BTN_SQR;
    if (k[SDL_SCANCODE_RETURN]) b |= BTN_START;
    if (k[SDL_SCANCODE_RSHIFT]) b |= BTN_SELECT;
    if (k[SDL_SCANCODE_Q]) b |= BTN_L;
    if (k[SDL_SCANCODE_W]) b |= BTN_R;
    if (k[SDL_SCANCODE_ESCAPE]) quit = 1;
    return b;
}

int plat_confirm_is_circle(void) { return !enter_cross; }
int plat_system_lang(void) { return -1; }
const char *plat_asset_dir(void) { return assets; }
const char *plat_save_dir(void) { return savedir; }
int plat_make_save_dir(void) { mkdir(savedir, 0755); return 1; }
int plat_want_quit(void) { return quit; }
void plat_shutdown(void) {}
int plat_window_w(void) { return (int)(960 * scale); }
int plat_window_h(void) { return (int)(544 * scale); }
float plat_scale(void) { return scale; }
