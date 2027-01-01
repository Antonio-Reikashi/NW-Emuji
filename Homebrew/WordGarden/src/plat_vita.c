/* Word Garden - PS Vita platform layer (vitasdk).
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#include "platform.h"
#include "gen_assets.h"
#include <psp2/ctrl.h>
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <SDL2/SDL.h>
#include <string.h>

int _newlib_heap_size_user = 96 * 1024 * 1024;

static int enter_circle = 1, sys_lang = -1;

int plat_init(int argc, char **argv, Options *o)
{
    (void)argc; (void)argv; (void)o;
    SceAppUtilInitParam ip; SceAppUtilBootParam bp;
    memset(&ip, 0, sizeof(ip)); memset(&bp, 0, sizeof(bp));
    sceAppUtilInit(&ip, &bp);
    int v = 0;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &v) >= 0)
        enter_circle = (v == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE);
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &v) >= 0) {
        switch (v) {
        case SCE_SYSTEM_PARAM_LANG_JAPANESE: sys_lang = LANG_JA; break;
        case SCE_SYSTEM_PARAM_LANG_ENGLISH_US: case SCE_SYSTEM_PARAM_LANG_ENGLISH_GB: sys_lang = LANG_EN; break;
        case SCE_SYSTEM_PARAM_LANG_FRENCH: sys_lang = LANG_FR; break;
        case SCE_SYSTEM_PARAM_LANG_SPANISH: sys_lang = LANG_ES; break;
        case SCE_SYSTEM_PARAM_LANG_GERMAN: sys_lang = LANG_DE; break;
        case SCE_SYSTEM_PARAM_LANG_ITALIAN: sys_lang = LANG_IT; break;
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT: case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR: sys_lang = LANG_PT; break;
        case SCE_SYSTEM_PARAM_LANG_KOREAN: sys_lang = LANG_KO; break;
        case SCE_SYSTEM_PARAM_LANG_CHINESE_S: sys_lang = LANG_ZH; break;
        default: sys_lang = -1; break;
        }
    }
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    return 1;
}

void plat_post_video(void) {}

unsigned plat_buttons(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {}
    SceCtrlData p;
    memset(&p, 0, sizeof(p));
    sceCtrlPeekBufferPositive(0, &p, 1);
    unsigned b = 0, x = p.buttons;
    if (x & SCE_CTRL_UP) b |= BTN_UP;
    if (x & SCE_CTRL_DOWN) b |= BTN_DOWN;
    if (x & SCE_CTRL_LEFT) b |= BTN_LEFT;
    if (x & SCE_CTRL_RIGHT) b |= BTN_RIGHT;
    if (x & (enter_circle ? SCE_CTRL_CIRCLE : SCE_CTRL_CROSS)) b |= BTN_OK;
    if (x & (enter_circle ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE)) b |= BTN_BACK;
    if (x & SCE_CTRL_TRIANGLE) b |= BTN_TRI;
    if (x & SCE_CTRL_SQUARE) b |= BTN_SQR;
    if (x & SCE_CTRL_START) b |= BTN_START;
    if (x & SCE_CTRL_SELECT) b |= BTN_SELECT;
    if (x & SCE_CTRL_LTRIGGER) b |= BTN_L;
    if (x & SCE_CTRL_RTRIGGER) b |= BTN_R;
    if (p.lx < 40) b |= BTN_LEFT;
    if (p.lx > 215) b |= BTN_RIGHT;
    if (p.ly < 40) b |= BTN_UP;
    if (p.ly > 215) b |= BTN_DOWN;
    return b;
}

int plat_confirm_is_circle(void) { return enter_circle; }
int plat_system_lang(void) { return sys_lang; }
const char *plat_asset_dir(void) { return "app0:assets"; }
const char *plat_save_dir(void) { return "ux0:data/WordGarden"; }
int plat_make_save_dir(void) { sceIoMkdir("ux0:data", 0777); sceIoMkdir("ux0:data/WordGarden", 0777); return 1; }
int plat_want_quit(void) { return 0; }
void plat_shutdown(void) { sceAppUtilShutdown(); sceKernelExitProcess(0); }
int plat_window_w(void) { return 960; }
int plat_window_h(void) { return 544; }
float plat_scale(void) { return 1.0f; }
