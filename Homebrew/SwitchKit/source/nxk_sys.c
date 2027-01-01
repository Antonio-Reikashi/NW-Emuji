// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxk.h"
#include <switch.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static PadState pad;
static NkInput in;
static HidSixAxisSensorHandle six[4];
static HidVibrationDeviceHandle vib_hh[2], vib_dual[2], vib_full[2];
static int vib_ok[3];
static double rumble_until;
static int rumbling;
static const char *lang = "en";
static int touch_down, touch_moved;
static float touch_x0, touch_y0;
static double touch_t0;

double nk_now(void);

static void pick_system_lang(void)
{
    u64 code = 0;
    SetLanguage l;
    if (R_FAILED(setInitialize())) return;
    if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &l))) {
        switch (l) {
        case SetLanguage_JA: lang = "ja"; break;
        case SetLanguage_FR: case SetLanguage_FRCA: lang = "fr"; break;
        case SetLanguage_DE: lang = "de"; break;
        case SetLanguage_IT: lang = "it"; break;
        case SetLanguage_ES: case SetLanguage_ES419: lang = "es"; break;
        case SetLanguage_ZHCN: case SetLanguage_ZHHANS: lang = "zh"; break;
        case SetLanguage_ZHTW: case SetLanguage_ZHHANT: lang = "zh-Hant"; break;
        case SetLanguage_KO: lang = "ko"; break;
        case SetLanguage_PT: case SetLanguage_PTBR: lang = "pt"; break;
        case SetLanguage_NL: lang = "nl"; break;
        case SetLanguage_RU: lang = "ru"; break;
        default: lang = "en"; break;
        }
    }
    setExit();
}

void nk_sys_init(void)
{
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    hidGetSixAxisSensorHandles(&six[0], 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    hidGetSixAxisSensorHandles(&six[1], 1, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey);
    hidGetSixAxisSensorHandles(&six[2], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);
    for (int i = 0; i < 4; i++) hidStartSixAxisSensor(six[i]);
    vib_ok[0] = R_SUCCEEDED(hidInitializeVibrationDevices(vib_hh, 2, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld));
    vib_ok[1] = R_SUCCEEDED(hidInitializeVibrationDevices(vib_dual, 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual));
    vib_ok[2] = R_SUCCEEDED(hidInitializeVibrationDevices(vib_full, 1, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey));
    pick_system_lang();
}

static void send_vib(const HidVibrationValue *v)
{
    HidVibrationValue two[2] = {*v, *v};
    if (vib_ok[0]) hidSendVibrationValues(vib_hh, two, 2);
    if (vib_ok[1]) hidSendVibrationValues(vib_dual, two, 2);
    if (vib_ok[2]) hidSendVibrationValues(vib_full, two, 1);
}

void nk_sys_exit(void)
{
    if (rumbling) {
        HidVibrationValue z = {0, 160.0f, 0, 320.0f};
        send_vib(&z);
    }
    for (int i = 0; i < 4; i++) hidStopSixAxisSensor(six[i]);
}

void nk_rumble(float amp_low, float freq_low, float amp_high, float freq_high, float seconds)
{
    HidVibrationValue v = {amp_low, freq_low, amp_high, freq_high};
    send_vib(&v);
    rumbling = 1;
    rumble_until = nk_now() + seconds;
}

void nk_sys_frame(void)
{
    double now = nk_now();
    if (rumbling && now >= rumble_until) {
        HidVibrationValue z = {0, 160.0f, 0, 320.0f};
        send_vib(&z);
        rumbling = 0;
    }
    padUpdate(&pad);
    uint64_t raw = padGetButtons(&pad);
    uint64_t prev = in.held;
    uint64_t held = raw & 0xFFFF;
    if (raw & (HidNpadButton_LeftSL | HidNpadButton_RightSL)) held |= NK_SL;
    if (raw & (HidNpadButton_LeftSR | HidNpadButton_RightSR)) held |= NK_SR;
    if (raw != in.raw) in.changed_at = now;
    in.raw = raw;
    in.held = held;
    in.down = held & ~prev;
    in.up = prev & ~held;
    HidAnalogStickState l = padGetStickPos(&pad, 0), r = padGetStickPos(&pad, 1);
    in.lx = l.x / 32767.0f; in.ly = -l.y / 32767.0f;
    in.rx = r.x / 32767.0f; in.ry = -r.y / 32767.0f;
    in.style = (int)padGetStyleSet(&pad);

    HidTouchScreenState ts = {0};
    in.ntouch = 0;
    in.tap = 0;
    in.swipe = 0;
    if (hidGetTouchScreenStates(&ts, 1)) {
        int n = ts.count > NK_TOUCH_MAX ? NK_TOUCH_MAX : ts.count;
        for (int i = 0; i < n; i++) {
            in.tx[i] = (float)ts.touches[i].x;
            in.ty[i] = (float)ts.touches[i].y;
            in.tid[i] = (int)ts.touches[i].finger_id;
        }
        in.ntouch = n;
    }
    if (in.ntouch > 0) {
        if (!touch_down) {
            touch_down = 1; touch_moved = 0;
            touch_x0 = in.tx[0]; touch_y0 = in.ty[0]; touch_t0 = now;
            in.changed_at = now;
        }
        float dx = in.tx[0] - touch_x0, dy = in.ty[0] - touch_y0;
        if (dx * dx + dy * dy > 24.0f * 24.0f) touch_moved = 1;
        in.dragging = touch_moved;
        in.drag_x = in.tx[0]; in.drag_y = in.ty[0];
        in.drag_dx = dx; in.drag_dy = dy;
    } else if (touch_down) {
        touch_down = 0;
        if (!touch_moved && now - touch_t0 < 0.6) { in.tap = 1; in.tap_x = touch_x0; in.tap_y = touch_y0; }
        if (touch_moved) { in.swipe = 1; in.swipe_dx = in.drag_dx; in.swipe_dy = in.drag_dy; }
        in.dragging = 0;
        in.changed_at = now;
    }

    int idx = 1;
    if (in.style & HidNpadStyleTag_NpadHandheld) idx = 0;
    else if (in.style & HidNpadStyleTag_NpadJoyDual) idx = 3;
    HidSixAxisSensorState s = {0};
    in.motion = 0;
    if (hidGetSixAxisSensorStates(six[idx], &s, 1) && (s.delta_time || s.sampling_number)) {
        in.motion = 1;
        in.acc[0] = s.acceleration.x; in.acc[1] = s.acceleration.y; in.acc[2] = s.acceleration.z;
        in.gyro[0] = s.angular_velocity.x; in.gyro[1] = s.angular_velocity.y; in.gyro[2] = s.angular_velocity.z;
        in.sampling = s.sampling_number;
    }
}

const NkInput *nk_input(void) { return &in; }

const char *nk_lang_code(void) { return lang; }

int nk_pick_lang(const char *const *codes, int n, int fallback)
{
    for (int i = 0; i < n; i++) if (!strcmp(codes[i], lang)) return i;
    for (int i = 0; i < n; i++) if (!strncmp(codes[i], lang, 2)) return i;
    return fallback;
}

#ifdef NXK_TITLE_ID
static char save_dir_buf[128];
static int title_save;

static int title_save_ready(void)
{
    if (!title_save) title_save = R_SUCCEEDED(fsdevMountDeviceSaveData("save", NXK_TITLE_ID)) ? 1 : -1;
    return title_save > 0;
}

static void save_path(char *out, size_t cap, const char *app, const char *name)
{
    if (title_save_ready()) snprintf(out, cap, "save:/%s", name);
    else snprintf(out, cap, "sdmc:/switch/%s/%s", app, name);
}

const char *nk_save_dir(const char *app)
{
    if (title_save_ready()) {
        snprintf(save_dir_buf, sizeof(save_dir_buf), "save:");
        return save_dir_buf;
    }
    snprintf(save_dir_buf, sizeof(save_dir_buf), "sdmc:/switch/%s", app);
    mkdir("sdmc:/switch", 0777);
    mkdir(save_dir_buf, 0777);
    return save_dir_buf;
}

int nk_save_write(const char *app, const char *name, const void *data, size_t len)
{
    char path[192], tmp[200];
    nk_save_dir(app);
    save_path(path, sizeof(path), app, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    size_t ok = fwrite(data, 1, len, f);
    fclose(f);
    if (ok != len) { remove(tmp); return 0; }
    remove(path);
    if (rename(tmp, path) != 0) return 0;
    if (title_save > 0) fsdevCommitDevice("save");
    return 1;
}

int nk_save_read(const char *app, const char *name, void *data, size_t len)
{
    char path[192];
    save_path(path, sizeof(path), app, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(data, 1, len, f);
    fclose(f);
    return n == len;
}
#else
static char save_dir_buf[128];

const char *nk_save_dir(const char *app)
{
    snprintf(save_dir_buf, sizeof(save_dir_buf), "sdmc:/switch/%s", app);
    mkdir("sdmc:/switch", 0777);
    mkdir(save_dir_buf, 0777);
    return save_dir_buf;
}

int nk_save_write(const char *app, const char *name, const void *data, size_t len)
{
    char path[192], tmp[200];
    const char *dir = nk_save_dir(app);
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    size_t ok = fwrite(data, 1, len, f);
    fclose(f);
    if (ok != len) { remove(tmp); return 0; }
    remove(path);
    return rename(tmp, path) == 0;
}

int nk_save_read(const char *app, const char *name, void *data, size_t len)
{
    char path[192];
    snprintf(path, sizeof(path), "sdmc:/switch/%s/%s", app, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(data, 1, len, f);
    fclose(f);
    return n == len;
}

#endif

uint32_t nk_hash(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
