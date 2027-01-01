// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxk.h"
#include "assets.h"
#include <switch.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 1280
#define H 720
#define ROUND 10
#define APP "EmujiKana"

static const NkCol BG = {9, 14, 26, 255}, PANEL = {22, 32, 46, 235}, LINE = {255, 255, 255, 34};
static const NkCol INK = {247, 242, 235, 255}, MUTED = {181, 173, 185, 255}, GOLD = {235, 204, 151, 255};
static const NkCol JADE = {143, 224, 200, 255}, ROSE = {240, 150, 130, 255}, SEAL = {212, 65, 47, 255};

enum { SC_MENU, SC_QUIZ, SC_RESULT, SC_CHART };

typedef struct {
    char magic[4];
    uint8_t version, script, dir, set;
    uint8_t best[3][3][2];
    uint16_t seen[KANA_COUNT][2], right[KANA_COUNT][2];
    uint32_t rounds;
    uint32_t sum;
} Save;

static Save sv;
static NkAtlas ui, text, kg;
static NkFont fs, fm, fl;
static float T, scene_t;
static int scene = SC_MENU, quit;
static int m_sel;
static int c_script, c_sel;

typedef struct { int k, s, d, choice[4], answer, picked; } Q;
static Q qs[ROUND];
static int q_cur, q_score, q_done, new_best;
static float q_t, fb_t;
static float toast_t = -1;

static void t(int s, int st, float x, float cy, int align, NkCol c) { nk_txt(&text, TXT(s, st), x, cy, align, c, 1.0f); }
static float tw(int s, int st) { return nk_txt_w(&text, TXT(s, st)); }
static void rr(float x, float y, float w, float h, float r, NkCol c) { nk_rrect(&ui, SPR_DISC, x, y, w, h, r, c); }
static void rl(float x, float y, float w, float h, float r, NkCol c) { nk_rrect(&ui, SPR_RING, x, y, w, h, r, c); }
static void glow(float x, float y, float r, NkCol c) { nk_spr(&ui, SPR_GLOW, x, y, r / 32.0f, r / 32.0f, 0, c, NK_ADD); }
static int inside(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float smooth(float a, float b, float x) { float k = clampf((x - a) / (b - a), 0, 1); return k * k * (3 - 2 * k); }

static void save_now(void)
{
    memcpy(sv.magic, "EKS1", 4);
    sv.version = 1;
    sv.sum = nk_hash(&sv, offsetof(Save, sum));
    if (nk_save_write(APP, "kana.sav", &sv, sizeof(sv))) toast_t = 0;
}

static void load_save(void)
{
    Save s;
    if (nk_save_read(APP, "kana.sav", &s, sizeof(s)) && !memcmp(s.magic, "EKS1", 4) && s.sum == nk_hash(&s, offsetof(Save, sum))) {
        sv = s;
        if (sv.script > 2) sv.script = 0;
        if (sv.dir > 2) sv.dir = 0;
        if (sv.set > 1) sv.set = 0;
    } else {
        memset(&sv, 0, sizeof(sv));
    }
}

static int mastery(int k, int s)
{
    int seen = sv.seen[k][s], right = sv.right[k][s];
    if (!seen) return 0;
    return (right >= 3 && right * 5 >= seen * 4) ? 2 : 1;
}

static void sfx_move(void) { nk_tone(NK_TRI, 660, 0.025f, 0.12f, 0, 0.002f, 0.04f, 1); }
static void sfx_ok(void) { nk_tone(NK_PLUCK, 880, 0.5f, 0.5f, -0.2f, 0.001f, 0.3f, 1); nk_tone(NK_PLUCK, 1318.5f, 0.6f, 0.4f, 0.2f, 0.001f, 0.3f, 1); }
static void sfx_bad(void) { nk_tone(NK_SQUARE, 220, 0.16f, 0.16f, 0, 0.005f, 0.08f, 0.8f); }
static void sfx_fanfare(int good)
{
    static const float a[4] = {523.25f, 659.25f, 783.99f, 1046.5f};
    for (int i = 0; i < (good ? 4 : 2); i++) nk_tone(NK_PLUCK, a[i], 0.4f + i * 0.15f, 0.42f, -0.3f + i * 0.2f, 0.001f, 0.4f, 1);
}

static int pool_size(void) { return sv.set ? KANA_COUNT : KANA_BASIC; }

static int pick_kana(int used[KANA_COUNT], int s)
{
    float w[KANA_COUNT], total = 0;
    int n = pool_size();
    for (int k = 0; k < n; k++) {
        if (used[k]) { w[k] = 0; continue; }
        int seen = sv.seen[k][s], right = sv.right[k][s];
        float acc = seen ? (float)right / seen : 0;
        w[k] = 1.0f + 3.0f * (1.0f - acc) + (seen ? 0 : 1.5f);
        total += w[k];
    }
    float r = (float)rand() / RAND_MAX * total;
    for (int k = 0; k < n; k++) {
        r -= w[k];
        if (w[k] > 0 && r <= 0) return k;
    }
    for (int k = 0; k < n; k++) if (!used[k]) return k;
    return 0;
}

static void start_round(void)
{
    int used[KANA_COUNT] = {0};
    int n = pool_size();
    for (int i = 0; i < ROUND; i++) {
        Q *q = &qs[i];
        q->s = sv.script == 2 ? rand() % 2 : sv.script;
        q->d = sv.dir == 2 ? rand() % 2 : sv.dir;
        q->k = pick_kana(used, q->s);
        used[q->k] = 1;
        q->answer = rand() % 4;
        q->picked = -1;
        for (int c = 0; c < 4; c++) {
            if (c == q->answer) { q->choice[c] = q->k; continue; }
            for (int tries = 0; tries < 200; tries++) {
                int o = rand() % n, ok = KANA[o].roma != KANA[q->k].roma;
                for (int j = 0; j < c && ok; j++) if (q->choice[j] == o || KANA[q->choice[j]].roma == KANA[o].roma) ok = 0;
                if (o == q->k) ok = 0;
                if (ok) { q->choice[c] = o; break; }
                q->choice[c] = (q->k + 1 + c) % n;
            }
        }
    }
    q_cur = 0; q_score = 0; q_done = 0; q_t = 0; fb_t = -1; c_sel = 0;
    scene = SC_QUIZ; scene_t = 0;
}

static void choice_rect(int i, float *x, float *y, float *w, float *h)
{
    *w = 300; *h = 150;
    *x = 640 - 310 + (i % 2) * 320;
    *y = 380 + (i / 2) * 166;
}

static void answer(int i)
{
    Q *q = &qs[q_cur];
    if (q->picked >= 0) return;
    q->picked = i;
    int ok = i == q->answer;
    if (sv.seen[q->k][q->s] < 60000) sv.seen[q->k][q->s]++;
    if (ok && sv.right[q->k][q->s] < 60000) sv.right[q->k][q->s]++;
    if (ok) { q_score++; sfx_ok(); } else sfx_bad();
    fb_t = 0;
}

static void next_question(void)
{
    if (q_cur + 1 < ROUND) { q_cur++; c_sel = 0; fb_t = -1; q_t = 0; return; }
    q_done = 1;
    uint8_t *b = &sv.best[sv.script][sv.dir][sv.set];
    new_best = q_score > *b;
    if (new_best) *b = (uint8_t)q_score;
    sv.rounds++;
    save_now();
    sfx_fanfare(q_score >= 7);
    scene = SC_RESULT; scene_t = 0;
}

static void panel(float x, float y, float w, float h)
{
    rr(x + 2, y + 6, w, h, 22, nk_rgba(0, 0, 0, 90));
    rr(x, y, w, h, 22, PANEL);
    rl(x, y, w, h, 22, LINE);
}

static void key(float x, float cy, const char *label, int str)
{
    float w = nk_font_w(&fs, label) + 18;
    if (w < 28) w = 28;
    rr(x, cy - 13, w, 26, 13, nk_rgba(36, 50, 70, 255));
    rl(x, cy - 13, w, 26, 13, nk_rgba(255, 255, 255, 60));
    nk_font_txt(&fs, label, x + w / 2, cy, 1, INK, 1);
    t(str, ST_SMALL, x + w + 8, cy, 0, nk_fade(INK, 0.86f));
}

static float key_w(const char *label, int str)
{
    float w = nk_font_w(&fs, label) + 18;
    return (w < 28 ? 28 : w) + 8 + tw(str, ST_SMALL);
}

static void hints(const char *const *labels, const int *strs, int n)
{
    float total = 0;
    for (int i = 0; i < n; i++) total += key_w(labels[i], strs[i]) + (i ? 22 : 0);
    float x = W - 30 - total;
    rr(x - 14, H - 54, total + 28, 36, 18, nk_rgba(8, 10, 20, 170));
    for (int i = 0; i < n; i++) {
        key(x, H - 36, labels[i], strs[i]);
        x += key_w(labels[i], strs[i]) + 22;
    }
}

static void background(void)
{
    nk_grad(0, 0, W, H, nk_rgba(16, 34, 64, 255), BG, 1);
    for (int i = 0; i < 18; i++) {
        float x = fmodf(i * 211.7f + T * (8 + i % 5), W + 80) - 40;
        float y = 80 + fmodf(i * 97.3f, 560) + sinf(T * 0.6f + i) * 10;
        glow(x, y, 26 + (i % 4) * 8, nk_rgba(120, 160, 255, 14));
    }
}

static const int MENU_ITEMS[6] = {STR_SCRIPT, STR_DIRECTION, STR_SET, STR_START, STR_CHART, STR_QUIT};

static void menu_rect(int i, float *x, float *y, float *w, float *h) { *x = 90; *y = 300 + i * 62; *w = 560; *h = 50; }

static int value_str(int i)
{
    if (i == 0) return sv.script == 0 ? STR_HIRAGANA : sv.script == 1 ? STR_KATAKANA : STR_BOTH;
    if (i == 1) return sv.dir == 0 ? STR_DIR_K2R : sv.dir == 1 ? STR_DIR_R2K : STR_DIR_MIX;
    return sv.set ? STR_SET_ALL : STR_SET_BASIC;
}

static void draw_menu(void)
{
    float a = smooth(0, 0.4f, scene_t);
    nk_txt(&kg, KG_TITLE, 90, 140, 0, nk_fade(INK, a), 0.8f);
    rr(316, 106, 70, 70, 14, nk_fade(SEAL, a));
    nk_txt(&kg, KG_MID(0, 1), 351, 141, 1, nk_fade(nk_rgba(255, 244, 236, 255), a), 0.85f);
    nk_font_txt(&fl, "Emuji Kana", 92, 214, 0, nk_fade(GOLD, a), 1);
    t(STR_TAGLINE, ST_BODY, 92, 256, 0, nk_fade(MUTED, a));
    for (int i = 0; i < 6; i++) {
        float x, y, w, h;
        menu_rect(i, &x, &y, &w, &h);
        int sel = i == m_sel;
        if (sel) {
            rr(x, y, w, h, h / 2, nk_rgba(GOLD.r, GOLD.g, GOLD.b, 44));
            rl(x, y, w, h, h / 2, GOLD);
        }
        t(MENU_ITEMS[i], i >= 3 ? ST_H1 : ST_BODY, x + 28, y + h / 2, 0, sel ? INK : (i >= 3 ? INK : MUTED));
        if (i < 3) {
            int v = value_str(i);
            t(v, ST_BODY, x + w - 46, y + h / 2, 2, GOLD);
            if (sel) {
                nk_font_txt(&fm, "<", x + w - 58 - tw(v, ST_BODY), y + h / 2, 2, GOLD, 1);
                nk_font_txt(&fm, ">", x + w - 22, y + h / 2, 2, GOLD, 1);
            }
        }
    }
    float px = 720, py = 300, pw = 470, ph = 360;
    panel(px, py, pw, ph);
    int s = sv.script == 1 ? 1 : 0;
    t(s ? STR_KATAKANA : STR_HIRAGANA, ST_H1, px + 28, py + 40, 0, INK);
    int cnt[3] = {0, 0, 0};
    for (int k = 0; k < pool_size(); k++) cnt[mastery(k, s)]++;
    static const int lab[3] = {STR_LEARNED, STR_LEARNING, STR_UNSEEN};
    const NkCol col[3] = {JADE, GOLD, MUTED};
    const int order[3] = {2, 1, 0};
    float bx = px + 28, bw = pw - 56;
    float x = bx;
    for (int i = 0; i < 3; i++) {
        float w = bw * cnt[order[i]] / (float)pool_size();
        if (w > 0) rr(x, py + 76, w, 16, 8, col[i]);
        x += w;
    }
    char buf[32];
    for (int i = 0; i < 3; i++) {
        float yy = py + 128 + i * 40;
        rr(bx, yy - 8, 16, 16, 8, col[i]);
        t(lab[i], ST_BODY, bx + 28, yy, 0, INK);
        snprintf(buf, sizeof(buf), "%d", cnt[order[i]]);
        nk_font_txt(&fm, buf, px + pw - 28, yy, 2, INK, 1);
    }
    t(STR_BEST, ST_BODY, bx, py + 270, 0, MUTED);
    snprintf(buf, sizeof(buf), "%d/%d", sv.best[sv.script][sv.dir][sv.set], ROUND);
    nk_font_txt(&fl, buf, px + pw - 28, py + 270, 2, GOLD, 1);
    int acc_seen = 0, acc_right = 0;
    for (int k = 0; k < KANA_COUNT; k++) for (int j = 0; j < 2; j++) { acc_seen += sv.seen[k][j]; acc_right += sv.right[k][j]; }
    t(STR_ACCURACY, ST_BODY, bx, py + 318, 0, MUTED);
    snprintf(buf, sizeof(buf), acc_seen ? "%d%%" : "-", acc_seen ? acc_right * 100 / acc_seen : 0);
    nk_font_txt(&fm, buf, px + pw - 28, py + 318, 2, INK, 1);
    static const char *const L[3] = {"A", "<>", "+"};
    static const int S[3] = {STR_CHOOSE, STR_CHANGE, STR_QUIT};
    hints(L, S, 3);
}

static void draw_quiz(void)
{
    Q *q = &qs[q_cur];
    char buf[32];
    for (int i = 0; i < ROUND; i++) {
        float x = 640 - (ROUND - 1) * 14 + i * 28;
        NkCol c = i < q_cur ? (qs[i].picked == qs[i].answer ? JADE : ROSE) : i == q_cur ? GOLD : nk_rgba(255, 255, 255, 50);
        nk_spr(&ui, SPR_DISC, x, 44, i == q_cur ? 0.22f : 0.16f, i == q_cur ? 0.22f : 0.16f, 0, c, NK_ALPHA);
    }
    snprintf(buf, sizeof(buf), "%d/%d", q_cur + 1, ROUND);
    nk_font_txt(&fm, buf, W - 40, 44, 2, MUTED, 1);
    t(q->s ? STR_KATAKANA : STR_HIRAGANA, ST_SMALL, 40, 44, 0, MUTED);
    int answered = q->picked >= 0, ok = answered && q->picked == q->answer;
    int hs = !answered ? (q->d == 0 ? STR_Q_K2R : STR_Q_R2K) : ok ? STR_CORRECT : STR_WRONG;
    t(hs, ST_H1, 640, 100, 1, !answered ? INK : ok ? JADE : ROSE);
    float in = smooth(0, 0.25f, q_t);
    float cy = 228 + (1 - in) * 12;
    panel(640 - 170, 128, 340, 210);
    if (answered && ok) glow(640, 233, 220 * smooth(0, 0.3f, fb_t), nk_fade(JADE, 0.35f));
    if (q->d == 0) nk_txt(&kg, KG_HUGE(q->k, q->s), 640, cy, 1, nk_fade(INK, in), 0.8f);
    else nk_txt(&kg, KG_ROMA(KANA[q->k].roma), 640, cy, 1, nk_fade(GOLD, in), 1.0f);
    for (int i = 0; i < 4; i++) {
        float x, y, w, h;
        choice_rect(i, &x, &y, &w, &h);
        int sel = i == c_sel && !answered, right = i == q->answer;
        NkCol fill = nk_rgba(255, 255, 255, 14), line = nk_rgba(255, 255, 255, 34), tc = INK;
        float shake = 0;
        if (sel) { fill = nk_rgba(GOLD.r, GOLD.g, GOLD.b, 44); line = GOLD; }
        if (answered && right) { fill = nk_rgba(JADE.r, JADE.g, JADE.b, 60); line = JADE; }
        else if (answered && i == q->picked) { fill = nk_rgba(SEAL.r, SEAL.g, SEAL.b, 90); line = ROSE; shake = sinf(fb_t * 50) * 8 * (1 - smooth(0, 0.5f, fb_t)); }
        else if (answered) tc = nk_fade(INK, 0.45f);
        x += shake;
        rr(x, y, w, h, 24, fill);
        rl(x, y, w, h, 24, line);
        int c = q->choice[i];
        if (q->d == 0) nk_txt(&kg, KG_ROMA(KANA[c].roma), x + w / 2, y + h / 2, 1, tc, 0.6f);
        else nk_txt(&kg, KG_MID(c, q->s), x + w / 2, y + h / 2, 1, tc, 1.0f);
        if (answered && (right || i == q->picked)) {
            if (q->d == 0) nk_txt(&kg, KG_CELL(c, q->s), x + 22, y + 30, 0, nk_fade(tc, 0.8f), 1.0f);
            else nk_font_txt(&fs, KANA[c].text, x + 22, y + 26, 0, nk_fade(tc, 0.8f), 1);
        }
    }
    if (!answered) {
        static const char *const L[3] = {"A", "B"};
        static const int S[3] = {STR_CHOOSE, STR_MENU};
        hints(L, S, 2);
    } else {
        static const char *const L[1] = {"A"};
        static const int S[1] = {STR_NEXT};
        hints(L, S, 1);
    }
}

static void draw_result(void)
{
    float a = smooth(0, 0.4f, scene_t);
    panel(240, 80, 800, 540);
    t(STR_RESULT, ST_H1, 640, 130, 1, nk_fade(INK, a));
    char buf[32];
    snprintf(buf, sizeof(buf), "%d/%d", q_score, ROUND);
    glow(640, 228, 160, nk_fade(q_score >= 7 ? GOLD : nk_rgba(120, 160, 255, 255), 0.35f * a));
    nk_font_txt(&fl, buf, 640, 226, 1, nk_fade(GOLD, a), 2.0f);
    if (new_best) t(STR_NEW_BEST, ST_BODY, 640, 300, 1, nk_fade(JADE, a));
    else {
        snprintf(buf, sizeof(buf), "%d/%d", sv.best[sv.script][sv.dir][sv.set], ROUND);
        float w = tw(STR_BEST, ST_BODY) + 12 + nk_font_w(&fm, buf);
        t(STR_BEST, ST_BODY, 640 - w / 2, 300, 0, nk_fade(MUTED, a));
        nk_font_txt(&fm, buf, 640 + w / 2, 300, 2, nk_fade(INK, a), 1);
    }
    int miss[ROUND], nm = 0;
    for (int i = 0; i < ROUND; i++) if (qs[i].picked != qs[i].answer) miss[nm++] = i;
    if (!nm) t(STR_PERFECT, ST_H1, 640, 420, 1, nk_fade(JADE, a));
    else {
        t(STR_TO_REVIEW, ST_BODY, 640, 360, 1, nk_fade(MUTED, a));
        float cw = (720 - (nm - 1) * 10.0f) / nm;
        if (cw > 100) cw = 100;
        float k = cw / 100.0f, total = nm * cw + (nm - 1) * 10, x = 640 - total / 2;
        for (int i = 0; i < nm; i++, x += cw + 10) {
            Q *q = &qs[miss[i]];
            rr(x, 392, cw, 120, 18 * k, nk_rgba(255, 255, 255, 16));
            rl(x, 392, cw, 120, 18 * k, nk_fade(ROSE, 0.7f));
            nk_txt(&kg, KG_CELL(q->k, q->s), x + cw / 2, 440, 1, nk_fade(INK, a), 1.3f * (k < 0.75f ? 0.75f : k));
            nk_font_txt(&fm, KANA[q->k].text, x + cw / 2, 490, 1, nk_fade(GOLD, a), k < 0.8f ? 0.8f : 1.0f);
        }
    }
    if (toast_t >= 0 && toast_t < 2.5f) t(STR_SAVED, ST_SMALL, 640, 584, 1, nk_fade(JADE, a * (1 - smooth(2.0f, 2.5f, toast_t))));
    static const char *const L[2] = {"A", "B"};
    static const int S[2] = {STR_AGAIN, STR_MENU};
    hints(L, S, 2);
}

static void cell_rect(int row, int col, float *x, float *y, float *w, float *h)
{
    *w = 68; *h = 84;
    *x = 640 - (ROW_COUNT * 72) / 2.0f + row * 72;
    *y = 112 + col * 88;
}

static void draw_chart(void)
{
    for (int s = 0; s < 2; s++) {
        float x = 440 + s * 200;
        int on = s == c_script;
        rr(x, 28, 190, 44, 22, on ? nk_rgba(GOLD.r, GOLD.g, GOLD.b, 50) : nk_rgba(255, 255, 255, 12));
        rl(x, 28, 190, 44, 22, on ? GOLD : LINE);
        t(s ? STR_KATAKANA : STR_HIRAGANA, ST_BODY, x + 95, 50, 1, on ? INK : MUTED);
    }
    const NkCol col[3] = {nk_rgba(255, 255, 255, 12), nk_rgba(GOLD.r, GOLD.g, GOLD.b, 60), nk_rgba(JADE.r, JADE.g, JADE.b, 70)};
    for (int k = 0; k < KANA_COUNT; k++) {
        float x, y, w, h;
        cell_rect(KANA[k].row, KANA[k].col, &x, &y, &w, &h);
        int m = mastery(k, c_script), sel = k == c_sel;
        rr(x, y, w, h, 14, col[m]);
        rl(x, y, w, h, 14, sel ? GOLD : LINE);
        if (sel) glow(x + w / 2, y + h / 2, 70, nk_fade(GOLD, 0.3f));
        nk_txt(&kg, KG_CELL(k, c_script), x + w / 2, y + 34, 1, m ? INK : nk_fade(INK, 0.7f), 1.0f);
        nk_font_txt(&fs, KANA[k].text, x + w / 2, y + 68, 1, nk_fade(MUTED, 0.9f), 1);
    }
    float py = 560;
    panel(80, py, 1120, 100);
    int k = c_sel;
    nk_txt(&kg, KG_MID(k, c_script), 150, py + 50, 1, INK, 1.0f);
    nk_txt(&kg, KG_MID(k, 1 - c_script), 230, py + 50, 1, nk_fade(MUTED, 0.8f), 0.7f);
    nk_font_txt(&fl, KANA[k].text, 300, py + 50, 0, GOLD, 1);
    char buf[48];
    int seen = sv.seen[k][c_script], right = sv.right[k][c_script];
    snprintf(buf, sizeof(buf), "%d/%d", right, seen);
    nk_font_txt(&fm, buf, 640, py + 50, 1, INK, 1);
    t(STR_ACCURACY, ST_SMALL, 760, py + 50, 0, MUTED);
    snprintf(buf, sizeof(buf), seen ? "%d%%" : "-", seen ? right * 100 / seen : 0);
    nk_font_txt(&fm, buf, 760 + tw(STR_ACCURACY, ST_SMALL) + 16, py + 50, 0, INK, 1);
    static const int lab[3] = {STR_UNSEEN, STR_LEARNING, STR_LEARNED};
    float lx = 1180;
    for (int i = 2; i >= 0; i--) {
        lx -= tw(lab[i], ST_SMALL);
        t(lab[i], ST_SMALL, lx, py + 50, 0, INK);
        lx -= 26;
        rr(lx, py + 42, 16, 16, 8, i ? col[i] : nk_rgba(255, 255, 255, 60));
        lx -= 18;
    }
    static const char *const L[2] = {"L/R", "B"};
    static const int S[2] = {STR_CHANGE, STR_BACK};
    hints(L, S, 2);
}

static int find_cell(int row, int col)
{
    for (int k = 0; k < KANA_COUNT; k++) if (KANA[k].row == row && KANA[k].col == col) return k;
    return -1;
}

static void update(float dt)
{
    const NkInput *in = nk_input();
    uint64_t d = in->down;
    static uint64_t prev_dirs;
    static float rep;
    uint64_t dirs = in->held & (NK_UP | NK_DOWN | NK_LEFT | NK_RIGHT);
    float sx = in->lx, sy = in->ly;
    if (sx < -0.5f) dirs |= NK_LEFT;
    if (sx > 0.5f) dirs |= NK_RIGHT;
    if (sy < -0.5f) dirs |= NK_UP;
    if (sy > 0.5f) dirs |= NK_DOWN;
    uint64_t nd = dirs & ~prev_dirs;
    if (dirs && dirs == prev_dirs) { rep += dt; if (rep > 0.38f) { nd |= dirs; rep = 0.27f; } } else rep = 0;
    prev_dirs = dirs;
    d = (d & ~(uint64_t)(NK_UP | NK_DOWN | NK_LEFT | NK_RIGHT)) | nd;
    int tap = in->tap;
    float tx = in->tap_x, ty = in->tap_y;
    if (toast_t >= 0) toast_t += dt;

    if (scene == SC_MENU) {
        if (d & NK_UP) { m_sel = (m_sel + 5) % 6; sfx_move(); }
        if (d & NK_DOWN) { m_sel = (m_sel + 1) % 6; sfx_move(); }
        int change = 0;
        if (m_sel < 3 && (d & (NK_LEFT | NK_RIGHT | NK_A))) change = (d & NK_LEFT) ? -1 : 1;
        if (tap) {
            for (int i = 0; i < 6; i++) {
                float x, y, w, h;
                menu_rect(i, &x, &y, &w, &h);
                if (inside(tx, ty, x, y, w, h)) {
                    m_sel = i;
                    if (i < 3) change = 1; else d |= NK_A;
                }
            }
        }
        if (change) {
            if (m_sel == 0) sv.script = (uint8_t)((sv.script + 3 + change) % 3);
            if (m_sel == 1) sv.dir = (uint8_t)((sv.dir + 3 + change) % 3);
            if (m_sel == 2) sv.set ^= 1;
            sfx_move();
        } else if (d & NK_A) {
            if (m_sel == 3) { sfx_ok(); start_round(); }
            else if (m_sel == 4) { c_script = sv.script == 1 ? 1 : 0; c_sel = 0; scene = SC_CHART; scene_t = 0; sfx_move(); }
            else if (m_sel == 5) quit = 1;
        }
        if (d & NK_PLUS) quit = 1;
    } else if (scene == SC_QUIZ) {
        Q *q = &qs[q_cur];
        q_t += dt;
        if (fb_t >= 0) fb_t += dt;
        if (q->picked < 0) {
            int col = c_sel % 2, row = c_sel / 2;
            if (d & (NK_LEFT | NK_RIGHT)) { col ^= 1; sfx_move(); }
            if (d & (NK_UP | NK_DOWN)) { row ^= 1; sfx_move(); }
            c_sel = row * 2 + col;
            if (d & NK_A) answer(c_sel);
            if (tap) {
                for (int i = 0; i < 4; i++) {
                    float x, y, w, h;
                    choice_rect(i, &x, &y, &w, &h);
                    if (inside(tx, ty, x, y, w, h)) { c_sel = i; answer(i); }
                }
            }
            if (d & NK_B) { scene = SC_MENU; scene_t = 0; save_now(); }
        } else {
            int ok = q->picked == q->answer;
            if ((d & NK_A) || tap || (ok && fb_t > 0.9f)) next_question();
        }
    } else if (scene == SC_RESULT) {
        scene_t += 0;
        if ((d & NK_A) || (tap && ty < 620)) start_round();
        else if (d & NK_B) { scene = SC_MENU; scene_t = 0; }
    } else if (scene == SC_CHART) {
        int r = KANA[c_sel].row, c = KANA[c_sel].col;
        int moved = 0;
        for (int step = 0; step < ROW_COUNT * 5 && (d & (NK_UP | NK_DOWN | NK_LEFT | NK_RIGHT)); step++) {
            if (d & NK_LEFT) r = (r + ROW_COUNT - 1) % ROW_COUNT;
            if (d & NK_RIGHT) r = (r + 1) % ROW_COUNT;
            if (d & NK_UP) c = (c + 4) % 5;
            if (d & NK_DOWN) c = (c + 1) % 5;
            int k = find_cell(r, c);
            if (k < 0 && (d & (NK_LEFT | NK_RIGHT))) { for (int cc = 0; cc < 5 && k < 0; cc++) k = find_cell(r, cc); }
            if (k >= 0) { c_sel = k; moved = 1; break; }
        }
        if (moved) sfx_move();
        if (d & (NK_L | NK_R | NK_ZL | NK_ZR | NK_Y | NK_X)) { c_script ^= 1; sfx_move(); }
        if (tap) {
            for (int s = 0; s < 2; s++) if (inside(tx, ty, 440 + s * 200, 28, 190, 44)) c_script = s;
            for (int k = 0; k < KANA_COUNT; k++) {
                float x, y, w, h;
                cell_rect(KANA[k].row, KANA[k].col, &x, &y, &w, &h);
                if (inside(tx, ty, x, y, w, h)) { c_sel = k; sfx_move(); }
            }
            if (ty > 670) { scene = SC_MENU; scene_t = 0; }
        }
        if (d & (NK_B | NK_PLUS)) { scene = SC_MENU; scene_t = 0; }
    }
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!nk_init()) return 1;
    nk_audio_init();
    nk_set_asset_scale(ASSET_SCALE);
    nk_atlas_load(&ui, "romfs:/ui.wga");
    nk_atlas_load(&kg, "romfs:/kana.wga");
    int lang = nk_pick_lang(LANG_CODES, LANG_COUNT, 1);
    char path[64];
    snprintf(path, sizeof(path), "romfs:/text_%s.wga", LANG_CODES[lang]);
    if (!nk_atlas_load(&text, path)) nk_atlas_load(&text, "romfs:/text_en.wga");
    fs = (NkFont){&ui, F_S_FIRST, F_S_COUNT, F_S_CPS};
    fm = (NkFont){&ui, F_M_FIRST, F_M_COUNT, F_M_CPS};
    fl = (NkFont){&ui, F_L_FIRST, F_L_COUNT, F_L_CPS};
    load_save();
    srand((unsigned)armGetSystemTick());
    while (!quit && nk_begin(BG)) {
        float dt = nk_frame_ms() / 1000.0f;
        if (dt > 0.05f) dt = 0.05f;
        T += dt; scene_t += dt;
        nk_view(nk_fb_w() / (float)W, 0, 0);
        update(dt);
        background();
        if (scene == SC_MENU) draw_menu();
        else if (scene == SC_QUIZ) draw_quiz();
        else if (scene == SC_RESULT) draw_result();
        else draw_chart();
        nk_end();
    }
    save_now();
    nk_atlas_free(&text);
    nk_atlas_free(&kg);
    nk_atlas_free(&ui);
    nk_audio_exit();
    nk_exit();
    return 0;
}
