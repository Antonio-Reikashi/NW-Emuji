/* Word Garden - PSP platform layer (pspsdk). Same game, assets at half scale (480x272).
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#include "platform.h"
#include "gen_assets.h"
#include <pspkernel.h>
#include <pspctrl.h>
#include <psputility.h>
#include <psputility_sysparam.h>
#include <SDL2/SDL.h>
#include <string.h>
#include <stdio.h>

static int enter_circle = 0, sys_lang = -1;
static char assets[256] = "assets";

int plat_init(int argc, char **argv, Options *o)
{
    (void)o;
    if (argc > 0 && argv[0]) {
        const char *slash = strrchr(argv[0], '/');
        if (slash && (size_t)(slash - argv[0]) < sizeof(assets) - 8) {
            memcpy(assets, argv[0], slash - argv[0]);
            strcpy(assets + (slash - argv[0]), "/assets");
        }
    }
    int v = 0;
    if (sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_BUTTON_SWAP, &v) == PSP_SYSTEMPARAM_RETVAL_OK) enter_circle = (v == 0);
    if (sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &v) == PSP_SYSTEMPARAM_RETVAL_OK) {
        switch (v) {
        case PSP_SYSTEMPARAM_LANGUAGE_JAPANESE: sys_lang = LANG_JA; break;
        case PSP_SYSTEMPARAM_LANGUAGE_ENGLISH: sys_lang = LANG_EN; break;
        case PSP_SYSTEMPARAM_LANGUAGE_FRENCH: sys_lang = LANG_FR; break;
        case PSP_SYSTEMPARAM_LANGUAGE_SPANISH: sys_lang = LANG_ES; break;
        case PSP_SYSTEMPARAM_LANGUAGE_GERMAN: sys_lang = LANG_DE; break;
        case PSP_SYSTEMPARAM_LANGUAGE_ITALIAN: sys_lang = LANG_IT; break;
        case PSP_SYSTEMPARAM_LANGUAGE_PORTUGUESE: sys_lang = LANG_PT; break;
        case PSP_SYSTEMPARAM_LANGUAGE_KOREAN: sys_lang = LANG_KO; break;
        case PSP_SYSTEMPARAM_LANGUAGE_CHINESE_SIMPLIFIED: sys_lang = LANG_ZH; break;
        default: sys_lang = -1; break;
        }
    }
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    return 1;
}

void plat_post_video(void) {}

unsigned plat_buttons(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {}
    SceCtrlData p;
    memset(&p, 0, sizeof(p));
    sceCtrlPeekBufferPositive(&p, 1);
    unsigned b = 0, x = p.Buttons;
    if (x & PSP_CTRL_UP) b |= BTN_UP;
    if (x & PSP_CTRL_DOWN) b |= BTN_DOWN;
    if (x & PSP_CTRL_LEFT) b |= BTN_LEFT;
    if (x & PSP_CTRL_RIGHT) b |= BTN_RIGHT;
    if (x & (enter_circle ? PSP_CTRL_CIRCLE : PSP_CTRL_CROSS)) b |= BTN_OK;
    if (x & (enter_circle ? PSP_CTRL_CROSS : PSP_CTRL_CIRCLE)) b |= BTN_BACK;
    if (x & PSP_CTRL_TRIANGLE) b |= BTN_TRI;
    if (x & PSP_CTRL_SQUARE) b |= BTN_SQR;
    if (x & PSP_CTRL_START) b |= BTN_START;
    if (x & PSP_CTRL_SELECT) b |= BTN_SELECT;
    if (x & PSP_CTRL_LTRIGGER) b |= BTN_L;
    if (x & PSP_CTRL_RTRIGGER) b |= BTN_R;
    if (p.Lx < 40) b |= BTN_LEFT;
    if (p.Lx > 215) b |= BTN_RIGHT;
    if (p.Ly < 40) b |= BTN_UP;
    if (p.Ly > 215) b |= BTN_DOWN;
    return b;
}

int plat_confirm_is_circle(void) { return enter_circle; }
int plat_system_lang(void) { return sys_lang; }
const char *plat_asset_dir(void) { return assets; }
const char *plat_save_dir(void) { return "ms0:/PSP/SAVEDATA/NWGD00001"; }
int plat_make_save_dir(void) { sceIoMkdir("ms0:/PSP/SAVEDATA", 0777); sceIoMkdir("ms0:/PSP/SAVEDATA/NWGD00001", 0777); return 1; }
int plat_want_quit(void) { return 0; }
void plat_shutdown(void) { sceKernelExitGame(); }
int plat_window_w(void) { return 480; }
int plat_window_h(void) { return 272; }
float plat_scale(void) { return 0.5f; }
