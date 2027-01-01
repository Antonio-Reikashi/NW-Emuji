// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxk.h"
#include "assets.h"
#include <switch.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define W 1280
#define H 720
#define PI 3.14159265f

static const NkCol BG = {10, 15, 28, 255}, PANEL = {22, 32, 46, 235}, LINE = {255, 255, 255, 34};
static const NkCol INK = {247, 242, 235, 255}, MUTED = {181, 173, 185, 255}, GOLD = {235, 204, 151, 255};
static const NkCol JADE = {143, 224, 200, 255}, ROSE = {240, 150, 130, 255}, SKY = {150, 196, 255, 255};

static NkAtlas ui, text;
static NkFont fs, fm, fl;
static float T;

typedef struct { char name[8]; int down; double t; float held; } LogLine;
static LogLine logv[9];
static int nlog;
static double down_at[32];

static float reach[2][32];
static float trail[2][24][2];
static int trail_pos;
static float ft[120];
static int ft_pos;
static float plus_hold;
static int quit;
static float vib_flash[2];

static int lat_open, lat_cue;
static double lat_t0;
static int lat_beat = -1;
static float lat_flash;
static float lat_off[12];
static int lat_n, lat_pos;
static float lat_last;

static const char *const BTN_NAMES[16] = {"A", "B", "X", "Y", "LS", "RS", "L", "R", "ZL", "ZR", "+", "−", "←", "↑", "→", "↓"};

static void t(int s, int st, float x, float cy, int align, NkCol c) { nk_txt(&text, TXT(s, st), x, cy, align, c, 1.0f); }
static float tw(int s, int st) { return nk_txt_w(&text, TXT(s, st)); }
static void rr(float x, float y, float w, float h, float r, NkCol c) { nk_rrect(&ui, SPR_DISC, x, y, w, h, r, c); }
static void rl(float x, float y, float w, float h, float r, NkCol c) { nk_rrect(&ui, SPR_RING, x, y, w, h, r, c); }
static void dot(float x, float y, float r, NkCol c) { nk_spr(&ui, SPR_DISC, x, y, r / 32.0f, r / 32.0f, 0, c, NK_ALPHA); }
static void glow(float x, float y, float r, NkCol c) { nk_spr(&ui, SPR_GLOW, x, y, r / 32.0f, r / 32.0f, 0, c, NK_ADD); }

static void line(float x0, float y0, float x1, float y1, float w, NkCol c)
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    float nx = -dy / len * w * 0.5f, ny = dx / len * w * 0.5f;
    float xy[8] = {x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny};
    float uv[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    nk_quad(nk_white(), xy, uv, &c, 1, NK_ALPHA);
}

static void circle(float cx, float cy, float r, float w, NkCol c)
{
    const int n = 64;
    for (int i = 0; i < n; i++) {
        float a0 = i * 2 * PI / n, a1 = (i + 1) * 2 * PI / n;
        line(cx + cosf(a0) * r, cy + sinf(a0) * r, cx + cosf(a1) * r, cy + sinf(a1) * r, w, c);
    }
}

static void panel(float x, float y, float w, float h, int title)
{
    rr(x + 2, y + 5, w, h, 18, nk_rgba(0, 0, 0, 90));
    rr(x, y, w, h, 18, PANEL);
    rl(x, y, w, h, 18, LINE);
    if (title >= 0) t(title, ST_H1, x + 20, y + 26, 0, INK);
}

static void log_add(const char *name, int down, float held)
{
    memmove(&logv[1], &logv[0], sizeof(LogLine) * 8);
    snprintf(logv[0].name, sizeof(logv[0].name), "%s", name);
    logv[0].down = down;
    logv[0].t = nk_now();
    logv[0].held = held;
    if (nlog < 9) nlog++;
}

static void stick_panel(float x, float y, int which, int title, float sx, float sy, int click)
{
    panel(x, y, 300, 320, title);
    float cx = x + 150, cy = y + 178, r = 104;
    circle(cx, cy, r, 2.0f, nk_rgba(255, 255, 255, 60));
    line(cx - r, cy, cx + r, cy, 1.0f, nk_rgba(255, 255, 255, 30));
    line(cx, cy - r, cx, cy + r, 1.0f, nk_rgba(255, 255, 255, 30));
    circle(cx, cy, r * 0.15f, 1.5f, nk_fade(JADE, 0.7f));
    for (int i = 0; i < 32; i++) {
        float a0 = i * 2 * PI / 32, a1 = (i + 1) * 2 * PI / 32;
        float r0 = reach[which][i] * r, r1 = reach[which][(i + 1) % 32] * r;
        if (r0 > 0 && r1 > 0) line(cx + cosf(a0) * r0, cy + sinf(a0) * r0, cx + cosf(a1) * r1, cy + sinf(a1) * r1, 2.0f, nk_fade(GOLD, 0.55f));
    }
    for (int i = 0; i < 24; i++) {
        int k = (trail_pos - i + 24) % 24;
        dot(cx + trail[which][k][0] * r, cy + trail[which][k][1] * r, 3.0f, nk_fade(SKY, 0.5f * (1 - i / 24.0f)));
    }
    float px = cx + sx * r, py = cy + sy * r;
    glow(px, py, 30, nk_fade(click ? GOLD : SKY, 0.5f));
    dot(px, py, 11, click ? GOLD : INK);
    char buf[64];
    float mag = sqrtf(sx * sx + sy * sy), ang = atan2f(-sy, sx) * 180 / PI;
    if (ang < 0) ang += 360;
    snprintf(buf, sizeof(buf), "X %+.2f  Y %+.2f", sx, -sy);
    nk_font_txt(&fs, buf, cx, y + 296, 1, INK, 1);
    snprintf(buf, sizeof(buf), "%3.0f%%  %3.0f°", mag * 100, ang);
    nk_font_txt(&fs, buf, x + 280, y + 26, 2, MUTED, 1);
    t(STR_DEADZONE, ST_SMALL, x + 16, y + 62, 0, nk_fade(JADE, 0.8f));
    t(STR_REACH, ST_SMALL, x + 284, y + 62, 2, nk_fade(GOLD, 0.8f));
}

static void btn(float x, float y, float w, float h, const char *label, int on)
{
    if (on) glow(x + w / 2, y + h / 2, (w > h ? w : h) * 0.9f, nk_fade(GOLD, 0.45f));
    rr(x, y, w, h, h / 2, on ? GOLD : nk_rgba(36, 50, 70, 255));
    rl(x, y, w, h, h / 2, on ? nk_fade(INK, 0.9f) : nk_rgba(255, 255, 255, 50));
    nk_font_txt(&fm, label, x + w / 2, y + h / 2, 1, on ? nk_rgba(20, 24, 34, 255) : INK, h < 30 ? 0.75f : 1.0f);
}

static void diagram(float x, float y, uint64_t held, const NkInput *in)
{
    panel(x, y, 600, 320, STR_BUTTONS);
    float cx = x + 300;
    rr(cx - 230, y + 96, 460, 170, 70, nk_rgba(16, 24, 38, 255));
    rl(cx - 230, y + 96, 460, 170, 70, nk_rgba(255, 255, 255, 40));
    dot(cx - 190, y + 260, 52, nk_rgba(16, 24, 38, 255));
    dot(cx + 190, y + 260, 52, nk_rgba(16, 24, 38, 255));
    btn(cx - 250, y + 52, 96, 24, "ZL", held & NK_ZL);
    btn(cx - 240, y + 80, 110, 26, "L", held & NK_L);
    btn(cx + 154, y + 52, 96, 24, "ZR", held & NK_ZR);
    btn(cx + 130, y + 80, 110, 26, "R", held & NK_R);
    btn(cx - 92, y + 122, 44, 26, "−", held & NK_MINUS);
    btn(cx + 48, y + 122, 44, 26, "+", held & NK_PLUS);
    btn(cx - 44, y + 236, 40, 22, "SL", held & NK_SL);
    btn(cx + 4, y + 236, 40, 22, "SR", held & NK_SR);
    float lx = cx - 160, ly = y + 150;
    dot(lx, ly, 34, nk_rgba(8, 12, 22, 255));
    circle(lx, ly, 34, 2, nk_rgba(255, 255, 255, 50));
    dot(lx + in->lx * 12, ly + in->ly * 12, 24, (held & NK_LS) ? GOLD : nk_rgba(60, 76, 100, 255));
    float rx = cx + 80, ry = y + 216;
    dot(rx, ry, 34, nk_rgba(8, 12, 22, 255));
    circle(rx, ry, 34, 2, nk_rgba(255, 255, 255, 50));
    dot(rx + in->rx * 12, ry + in->ry * 12, 24, (held & NK_RS) ? GOLD : nk_rgba(60, 76, 100, 255));
    float dx = cx - 80, dy = y + 216;
    btn(dx - 15, dy - 50, 30, 30, "↑", held & NK_UP);
    btn(dx - 15, dy + 20, 30, 30, "↓", held & NK_DOWN);
    btn(dx - 50, dy - 15, 30, 30, "←", held & NK_LEFT);
    btn(dx + 20, dy - 15, 30, 30, "→", held & NK_RIGHT);
    float ax = cx + 160, ay = y + 150;
    btn(ax - 18, ay - 56, 36, 36, "X", held & NK_X);
    btn(ax - 18, ay + 20, 36, 36, "B", held & NK_B);
    btn(ax - 56, ay - 18, 36, 36, "Y", held & NK_Y);
    btn(ax + 20, ay - 18, 36, 36, "A", held & NK_A);
    int style = in->style, s = STR_ST_NONE;
    if (style & HidNpadStyleTag_NpadHandheld) s = STR_ST_HANDHELD;
    else if (style & HidNpadStyleTag_NpadJoyDual) s = STR_ST_DUAL;
    else if (style & HidNpadStyleTag_NpadFullKey) s = STR_ST_FULL;
    else if (style & (HidNpadStyleTag_NpadJoyLeft | HidNpadStyleTag_NpadJoyRight)) s = STR_ST_SINGLE;
    t(s, ST_SMALL, x + 580, y + 26, 2, MUTED);
    char buf[48];
    snprintf(buf, sizeof(buf), "0x%04X", (unsigned)(in->raw & 0xFFFF));
    nk_font_txt(&fs, buf, x + 580, y + 300, 2, nk_fade(MUTED, 0.7f), 1);
}

static void bar(float x, float y, float w, float v, NkCol c)
{
    rr(x, y, w, 10, 5, nk_rgba(255, 255, 255, 20));
    float m = x + w / 2, e = m + (v > 1 ? 1 : v < -1 ? -1 : v) * w / 2;
    if (e > m) rr(m, y, e - m, 10, 5, c); else rr(e, y, m - e, 10, 5, c);
    nk_rect(m - 1, y - 2, 2, 14, nk_rgba(255, 255, 255, 90));
}

static void motion_panel(float x, float y, const NkInput *in)
{
    panel(x, y, 400, 284, STR_MOTION);
    if (!in->motion) {
        t(STR_NOMOTION, ST_BODY, x + 200, y + 150, 1, MUTED);
        return;
    }
    t(STR_ACCEL, ST_SMALL, x + 20, y + 64, 0, MUTED);
    t(STR_GYRO, ST_SMALL, x + 20, y + 164, 0, MUTED);
    static const char *ax[3] = {"X", "Y", "Z"};
    char buf[32];
    for (int i = 0; i < 3; i++) {
        float yy = y + 84 + i * 24;
        nk_font_txt(&fs, ax[i], x + 20, yy + 5, 0, INK, 1);
        bar(x + 44, yy, 180, in->acc[i] / 2.0f, SKY);
        snprintf(buf, sizeof(buf), "%+.2f g", in->acc[i]);
        nk_font_txt(&fs, buf, x + 236, yy + 5, 0, INK, 1);
        yy = y + 184 + i * 24;
        nk_font_txt(&fs, ax[i], x + 20, yy + 5, 0, INK, 1);
        bar(x + 44, yy, 180, in->gyro[i] / 2.0f, JADE);
        snprintf(buf, sizeof(buf), "%+.2f", in->gyro[i]);
        nk_font_txt(&fs, buf, x + 236, yy + 5, 0, INK, 1);
    }
    float cx = x + 344, cy = y + 150, r = 38;
    circle(cx, cy, r, 2, nk_rgba(255, 255, 255, 60));
    float roll = atan2f(in->acc[0], -in->acc[2]);
    float pitch = in->acc[1];
    if (pitch > 1) pitch = 1;
    if (pitch < -1) pitch = -1;
    float c = cosf(roll), s = sinf(roll);
    line(cx - c * r, cy - s * r + pitch * r * 0.8f, cx + c * r, cy + s * r + pitch * r * 0.8f, 3, GOLD);
    dot(cx, cy, 4, INK);
}

static void touch_panel(float x, float y, const NkInput *in)
{
    panel(x, y, 400, 284, STR_TOUCH);
    char buf[48];
    snprintf(buf, sizeof(buf), "%d", in->ntouch);
    nk_font_txt(&fl, buf, x + 380, y + 28, 2, in->ntouch ? GOLD : MUTED, 1);
    if (!in->ntouch) t(STR_TOUCH_HINT, ST_SMALL, x + 20, y + 66, 0, MUTED);
    for (int i = 0; i < in->ntouch && i < 4; i++) {
        snprintf(buf, sizeof(buf), "#%d  %4.0f, %3.0f", in->tid[i], in->tx[i], in->ty[i]);
        nk_font_txt(&fs, buf, x + 20, y + 66 + i * 22, 0, INK, 1);
    }
    t(STR_VIBRATION, ST_BODY, x + 20, y + 168, 0, INK);
    for (int i = 0; i < 2; i++) {
        float bx = x + 20 + i * 186, by = y + 188;
        float f = vib_flash[i];
        rr(bx, by, 174, 56, 16, nk_rgba(40 + (int)(80 * f), 56 + (int)(60 * f), 78, 255));
        rl(bx, by, 174, 56, 16, f > 0 ? GOLD : LINE);
        t(i ? STR_VIB_HIGH : STR_VIB_LOW, ST_BODY, bx + 87, by + 28, 1, INK);
    }
    t(STR_VIB_HINT, ST_SMALL, x + 200, y + 264, 1, nk_fade(MUTED, 0.8f));
}

static void log_panel(float x, float y)
{
    panel(x, y, 400, 284, STR_LOG);
    double now = nk_now();
    char buf[48];
    for (int i = 0; i < nlog && i < 7; i++) {
        LogLine *l = &logv[i];
        float yy = y + 64 + i * 22;
        NkCol c = nk_fade(l->down ? INK : MUTED, 1.0f - i * 0.09f);
        if (l->down) snprintf(buf, sizeof(buf), "%-3.3s ↓  %.2f s", l->name, now - l->t);
        else snprintf(buf, sizeof(buf), "%-3.3s ↑  %4.0f ms", l->name, l->held * 1000);
        nk_font_txt(&fs, buf, x + 20, yy, 0, c, 1);
    }
    float gx = x + 20, gy = y + 228, gw = 360, gh = 40;
    t(STR_FRAMETIME, ST_SMALL, gx, y + 214, 0, MUTED);
    float sum = 0, mx = 0;
    for (int i = 0; i < 120; i++) { sum += ft[i]; if (ft[i] > mx) mx = ft[i]; }
    snprintf(buf, sizeof(buf), "%.1f ms  max %.1f", sum / 120, mx);
    nk_font_txt(&fs, buf, x + 380, y + 214, 2, INK, 1);
    nk_rect(gx, gy + gh - gh * 16.7f / 50.0f, gw, 1, nk_fade(JADE, 0.6f));
    for (int i = 0; i < 120; i++) {
        float v = ft[(ft_pos + i) % 120];
        float h = v / 50.0f * gh;
        if (h > gh) h = gh;
        nk_rect(gx + i * 3, gy + gh - h, 2, h, v > 20 ? ROSE : nk_fade(SKY, 0.8f));
    }
}

static void topbar(void)
{
    nk_grad(0, 0, W, 64, nk_rgba(0, 0, 0, 110), nk_rgba(0, 0, 0, 0), 1);
    nk_font_txt(&fl, "Emuji Controller Lab", 28, 32, 0, INK, 1);
    float x = W - 28;
    char buf[32];
    snprintf(buf, sizeof(buf), "%dx%d", nk_fb_w(), nk_fb_h());
    nk_font_txt(&fs, buf, x, 32, 2, MUTED, 1);
    x -= nk_font_w(&fs, buf) + 14;
    int m = nk_docked() ? STR_MODE_TV : STR_MODE_HH;
    t(m, ST_SMALL, x, 32, 2, INK);
    x -= tw(m, ST_SMALL) + 26;
    float pk = nk_audio_peak();
    t(STR_SOUND, ST_SMALL, x - 64, 32, 2, MUTED);
    rr(x - 56, 27, 56, 10, 5, nk_rgba(255, 255, 255, 24));
    rr(x - 56, 27, 56 * (pk > 1 ? 1 : pk) + 0.5f, 10, 5, JADE);
    float qx = 392, qw = 230;
    rr(qx, 16, qw, 32, 16, nk_rgba(8, 10, 20, 170));
    rl(qx, 16, qw, 32, 16, nk_rgba(255, 255, 255, 30));
    btn(qx + 6, 20, 24, 24, "+", 0);
    t(STR_QUIT_HOLD, ST_SMALL, qx + 38, 32, 0, INK);
    if (plus_hold > 0) rr(qx + 6, 44, (qw - 12) * (plus_hold / 1.5f > 1 ? 1 : plus_hold / 1.5f), 3, 1.5f, GOLD);
    float lx = qx + qw + 12, lw = tw(STR_LATENCY, ST_SMALL) + 52;
    rr(lx, 16, lw, 32, 16, nk_rgba(8, 10, 20, 170));
    rl(lx, 16, lw, 32, 16, nk_rgba(255, 255, 255, 30));
    btn(lx + 6, 20, 24, 24, "−", 0);
    t(STR_LATENCY, ST_SMALL, lx + 38, 32, 0, INK);
}

static void lat_stats(float *avg, float *sd)
{
    float s = 0, s2 = 0;
    for (int i = 0; i < lat_n; i++) s += lat_off[i];
    *avg = lat_n ? s / lat_n : 0;
    for (int i = 0; i < lat_n; i++) s2 += (lat_off[i] - *avg) * (lat_off[i] - *avg);
    *sd = lat_n > 1 ? sqrtf(s2 / (lat_n - 1)) : 0;
}

static void latency_overlay(void)
{
    nk_rect(0, 0, W, H, nk_rgba(4, 6, 12, 200));
    float px = 240, py = 90, pw = 800, ph = 560;
    panel(px, py, pw, ph, STR_LATENCY);
    t(STR_LAT_HINT, ST_BODY, px + pw / 2, py + 70, 1, MUTED);
    float cx = px + pw / 2, cy = py + 200;
    int pic = lat_cue != 2;
    float f = pic ? lat_flash : 0;
    glow(cx, cy, 120, nk_fade(GOLD, 0.6f * f));
    dot(cx, cy, 64, nk_rgba(30 + (int)(205 * f), 40 + (int)(164 * f), 56 + (int)(95 * f), 255));
    circle(cx, cy, 64, 2, nk_fade(GOLD, 0.7f));
    char buf[48];
    float avg, sd;
    lat_stats(&avg, &sd);
    if (lat_n) {
        snprintf(buf, sizeof(buf), "%+.0f ms", lat_last);
        nk_font_txt(&fl, buf, cx, py + 310, 1, INK, 1.3f);
        t(lat_last >= 0 ? STR_LATE : STR_EARLY, ST_SMALL, cx, py + 344, 1, lat_last >= 0 ? ROSE : SKY);
    }
    float tx = px + 80, tw2 = pw - 160, ty = py + 400;
    nk_rect(tx, ty, tw2, 2, nk_rgba(255, 255, 255, 60));
    nk_rect(tx + tw2 / 2 - 1, ty - 14, 2, 30, GOLD);
    nk_font_txt(&fs, "-200", tx, ty + 26, 1, MUTED, 1);
    nk_font_txt(&fs, "0", tx + tw2 / 2, ty + 26, 1, MUTED, 1);
    nk_font_txt(&fs, "+200 ms", tx + tw2, ty + 26, 1, MUTED, 1);
    for (int i = 0; i < lat_n; i++) {
        float v = lat_off[i];
        if (v < -200) v = -200;
        if (v > 200) v = 200;
        dot(tx + tw2 / 2 + v / 200.0f * tw2 / 2, ty + 1, 7, nk_fade(i == (lat_pos + 11) % 12 ? GOLD : SKY, 0.8f));
    }
    snprintf(buf, sizeof(buf), "%+.0f ms", avg);
    t(STR_LAT_AVG, ST_SMALL, px + 200, py + 470, 1, MUTED);
    nk_font_txt(&fm, lat_n ? buf : "-", px + 200, py + 498, 1, INK, 1);
    snprintf(buf, sizeof(buf), "%.0f ms", sd);
    t(STR_LAT_SPREAD, ST_SMALL, px + 400, py + 470, 1, MUTED);
    nk_font_txt(&fm, lat_n > 1 ? buf : "-", px + 400, py + 498, 1, INK, 1);
    t(STR_CUE, ST_SMALL, px + 600, py + 470, 1, MUTED);
    int cue = lat_cue == 0 ? STR_CUE_BOTH : lat_cue == 1 ? STR_CUE_PIC : STR_CUE_SND;
    t(cue, ST_BODY, px + 600, py + 498, 1, INK);
    btn(px + 600 - tw(cue, ST_BODY) / 2 - 42, py + 486, 30, 24, "L", 0);
    btn(px + 600 + tw(cue, ST_BODY) / 2 + 12, py + 486, 30, 24, "R", 0);
    float bx = px + pw - 150;
    btn(bx, py + 14, 30, 24, "B", 0);
    t(STR_CLOSE, ST_SMALL, bx + 38, py + 26, 0, INK);
}

static void latency_update(const NkInput *in)
{
    const double period = 0.75;
    double now = nk_now();
    int beat = (int)floor((now - lat_t0) / period);
    if (beat != lat_beat) {
        lat_beat = beat;
        lat_flash = 1;
        if (lat_cue != 1) nk_tone(NK_SINE, 1760, 0.03f, 0.5f, 0, 0.001f, 0.03f, 1);
    }
    lat_flash *= 0.82f;
    if ((in->down & NK_B) || (in->down & NK_MINUS)) { lat_open = 0; return; }
    if (in->down & NK_L) lat_cue = (lat_cue + 2) % 3;
    if (in->down & NK_R) lat_cue = (lat_cue + 1) % 3;
    uint64_t hits = in->down & ~(uint64_t)(NK_B | NK_MINUS | NK_L | NK_R | NK_PLUS);
    if (hits || in->tap || (in->ntouch && in->changed_at == now)) {
        double rel = now - lat_t0;
        double nearest = floor(rel / period + 0.5) * period;
        float off = (float)((rel - nearest) * 1000.0);
        lat_last = off;
        lat_off[lat_pos] = off;
        lat_pos = (lat_pos + 1) % 12;
        if (lat_n < 12) lat_n++;
    }
}

static void update(const NkInput *in)
{
    for (int i = 0; i < 16; i++) {
        uint64_t b = 1ULL << i;
        if (in->down & b) {
            down_at[i] = nk_now();
            log_add(BTN_NAMES[i], 1, 0);
            if (!lat_open) nk_tone(NK_TRI, 330.0f * powf(2.0f, i / 12.0f), 0.05f, 0.18f, 0, 0.002f, 0.06f, 1);
        }
        if (in->up & b) log_add(BTN_NAMES[i], 0, (float)(nk_now() - down_at[i]));
    }
    if (in->down & NK_SL) log_add("SL", 1, 0);
    if (in->down & NK_SR) log_add("SR", 1, 0);
    for (int s = 0; s < 2; s++) {
        float x = s ? in->rx : in->lx, y = s ? in->ry : in->ly;
        float m = sqrtf(x * x + y * y);
        if (m > 0.2f) {
            float a = atan2f(y, x);
            if (a < 0) a += 2 * PI;
            int k = (int)(a / (2 * PI) * 32) % 32;
            if (m > reach[s][k]) reach[s][k] = m;
        }
    }
    trail_pos = (trail_pos + 1) % 24;
    trail[0][trail_pos][0] = in->lx; trail[0][trail_pos][1] = in->ly;
    trail[1][trail_pos][0] = in->rx; trail[1][trail_pos][1] = in->ry;
    if ((in->down & NK_LS) && !(in->held & NK_RS)) memset(reach[0], 0, sizeof(reach[0]));
    if ((in->down & NK_RS) && !(in->held & NK_LS)) memset(reach[1], 0, sizeof(reach[1]));
    if (((in->down & NK_LS) && (in->held & NK_RS)) || ((in->down & NK_RS) && (in->held & NK_LS))) {
        nk_rumble(0.5f, 160, 0.5f, 320, 0.3f);
        vib_flash[0] = vib_flash[1] = 1;
    }
    if (in->tap) {
        for (int i = 0; i < 2; i++) {
            float bx = 440 + 20 + i * 186, by = 416 + 188;
            if (in->tap_x >= bx && in->tap_x < bx + 174 && in->tap_y >= by && in->tap_y < by + 56) {
                if (i == 0) nk_rumble(0.7f, 160, 0, 320, 0.3f);
                else nk_rumble(0, 160, 0.7f, 320, 0.3f);
                vib_flash[i] = 1;
            }
        }
        if (!lat_open && in->tap_x >= 634 && in->tap_x < 820 && in->tap_y < 56) {
            lat_open = 1;
            lat_t0 = nk_now();
            lat_beat = -1;
        }
    }
    for (int i = 0; i < 2; i++) vib_flash[i] *= 0.92f;
    if (!lat_open && (in->down & NK_MINUS)) {
        lat_open = 1;
        lat_t0 = nk_now();
        lat_beat = -1;
    } else if (lat_open) {
        latency_update(in);
    }
    if (in->held & NK_PLUS) {
        plus_hold += nk_frame_ms() / 1000.0f;
        if (plus_hold >= 1.5f) quit = 1;
    } else plus_hold = 0;
}

static void draw(const NkInput *in)
{
    nk_grad(0, 0, W, H, nk_rgba(14, 28, 52, 255), BG, 1);
    topbar();
    stick_panel(20, 76, 0, STR_LSTICK, in->lx, in->ly, (in->held & NK_LS) != 0);
    diagram(340, 76, in->held, in);
    stick_panel(960, 76, 1, STR_RSTICK, in->rx, in->ry, (in->held & NK_RS) != 0);
    motion_panel(20, 416, in);
    touch_panel(440, 416, in);
    log_panel(860, 416);
    if (lat_open) latency_overlay();
    for (int i = 0; i < in->ntouch; i++) {
        glow(in->tx[i], in->ty[i], 60, nk_fade(GOLD, 0.5f));
        circle(in->tx[i], in->ty[i], 38, 3, GOLD);
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", in->tid[i]);
        nk_font_txt(&fm, buf, in->tx[i], in->ty[i] - 54, 1, INK, 1);
    }
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!nk_init()) return 1;
    nk_audio_init();
    nk_set_asset_scale(ASSET_SCALE);
    nk_atlas_load(&ui, "romfs:/ui.wga");
    int lang = nk_pick_lang(LANG_CODES, LANG_COUNT, 1);
    char path[64];
    snprintf(path, sizeof(path), "romfs:/text_%s.wga", LANG_CODES[lang]);
    if (!nk_atlas_load(&text, path)) nk_atlas_load(&text, "romfs:/text_en.wga");
    fs = (NkFont){&ui, F_S_FIRST, F_S_COUNT, F_S_CPS};
    fm = (NkFont){&ui, F_M_FIRST, F_M_COUNT, F_M_CPS};
    fl = (NkFont){&ui, F_L_FIRST, F_L_COUNT, F_L_CPS};
    while (!quit && nk_begin(BG)) {
        const NkInput *in = nk_input();
        T += nk_frame_ms() / 1000.0f;
        ft[ft_pos] = nk_frame_ms();
        ft_pos = (ft_pos + 1) % 120;
        nk_view(nk_fb_w() / (float)W, 0, 0);
        update(in);
        draw(in);
        nk_end();
    }
    nk_atlas_free(&text);
    nk_atlas_free(&ui);
    nk_audio_exit();
    nk_exit();
    return 0;
}
