// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxk.h"

typedef struct { float x, y, w, h; int kind, val; } Hit;
#define MAX_HITS 96
static Hit hits[2][MAX_HITS];
static int nhits[2], hit_cur;

static int sound_on = 1;
static unsigned int st_answers, st_right, st_rounds, st_best, st_days;
static int st_last_day = -1;
static int rv_active, rv_idx, rv_score, rv_new_best;
static int rv_words[10], rv_ok[10];

typedef struct {
    char magic[4];
    unsigned char version, lang_pref, bed, focus, sound, pad[3];
    unsigned char stage[WORD_COUNT];
    unsigned int answers, right, rounds, best, days;
    int last_day;
    unsigned int sum;
} Save;

static void sw_hit(float x, float y, float w, float h, int kind, int val)
{
    if (nhits[hit_cur] >= MAX_HITS) return;
    Hit *t = &hits[hit_cur][nhits[hit_cur]++];
    t->x = x; t->y = y; t->w = w; t->h = h; t->kind = kind; t->val = val;
}

static int glyph_button(int g)
{
    if (g == SPR_BTN_CIRCLE) return BTN_OK;
    if (g == SPR_BTN_CROSS) return BTN_BACK;
    if (g == SPR_BTN_TRIANGLE) return BTN_TRI;
    if (g == SPR_BTN_SQUARE) return BTN_SQR;
    if (g == SPR_BTN_START) return BTN_START;
    if (g == SPR_BTN_SELECT) return BTN_SELECT;
    if (g == SPR_BTN_L) return BTN_L;
    if (g == SPR_BTN_R) return BTN_R;
    return 0;
}

static int in_rect(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }

static void sw_touch(void)
{
    float x, y, dx, dy;
    if (plat_swipe(&dx, &dy)) {
        if (scene == SC_GARDEN && ov == OV_NONE && fabsf(dx) > 90 && fabsf(dx) > fabsf(dy) * 1.4f) bed += dx < 0 ? 1 : -1;
        return;
    }
    if (!plat_tap(&x, &y)) return;
    int prev = hit_cur;
    for (int i = nhits[prev] - 1; i >= 0; i--) {
        Hit *h = &hits[prev][i];
        if (!in_rect(x, y, h->x, h->y, h->w, h->h)) continue;
        switch (h->kind) {
        case HK_BTN: pressed |= (unsigned)h->val; break;
        case HK_GLYPH: pressed |= (unsigned)glyph_button(h->val); break;
        case HK_MSEL: m_sel = h->val; pressed |= BTN_OK; break;
        case HK_HSEL: if (h_sel == h->val) pressed |= BTN_OK; else h_sel = h->val; break;
        }
        return;
    }
    if (scene == SC_TITLE || scene == SC_PROG) { pressed |= scene == SC_PROG ? BTN_BACK : BTN_OK; return; }
    if (ov == OV_CARD || ov == OV_BLOOM || ov == OV_RESULT || (ov == OV_QUIZ && q_answered)) { pressed |= BTN_OK; return; }
    if (ov == OV_QUIZ) {
        for (int i = 0; i < 4; i++) {
            float cy = 34 + 252 + i * 50;
            if (in_rect(x, y, 256, cy - 23, 448, 46)) { q_sel = i; pressed |= BTN_OK; }
        }
        return;
    }
    if (ov == OV_CONFIRM) {
        for (int i = 0; i < 2; i++) {
            float bx = 480 + (i ? 20 : -150);
            if (in_rect(x, y, bx, 182 + 136 - 22, 130, 44)) { c_sel = i; pressed |= BTN_OK; }
        }
        return;
    }
    if (scene == SC_GARDEN && ov == OV_NONE && fabsf(bedx - bed) < 0.2f) {
        for (int row = 1; row >= 0; row--)
            for (int c = 0; c < 5; c++) {
                int k = row * 5 + c;
                float px, py, sc;
                slot_pos(k, &px, &py, &sc);
                if (!in_rect(x, y, px - 62, py - 140, 124, 220)) continue;
                if (focus == k) pressed |= BTN_OK; else focus = k;
                return;
            }
    }
}

static void game_save(void)
{
    if (!save_enabled) return;
    Save s;
    memset(&s, 0, sizeof(s));
    memcpy(s.magic, "WGN1", 4);
    s.version = 1;
    s.lang_pref = (unsigned char)(lang_pref < 0 ? 0xFF : lang_pref);
    s.bed = (unsigned char)(((bed % THEME_COUNT) + THEME_COUNT) % THEME_COUNT);
    s.focus = (unsigned char)focus;
    s.sound = (unsigned char)sound_on;
    memcpy(s.stage, stage, WORD_COUNT);
    s.answers = st_answers; s.right = st_right; s.rounds = st_rounds; s.best = st_best; s.days = st_days;
    s.last_day = st_last_day;
    s.sum = nk_hash(&s, offsetof(Save, sum));
    nk_save_write("WordGarden", "garden.sav", &s, sizeof(s));
}

static void game_load(void)
{
    Save s;
    if (!nk_save_read("WordGarden", "garden.sav", &s, sizeof(s))) return;
    if (memcmp(s.magic, "WGN1", 4) || s.sum != nk_hash(&s, offsetof(Save, sum))) return;
    for (int i = 0; i < WORD_COUNT; i++) stage[i] = s.stage[i] > 3 ? 3 : s.stage[i];
    lang_pref = s.lang_pref == 0xFF || s.lang_pref >= LANG_COUNT ? -1 : s.lang_pref;
    bed = s.bed % THEME_COUNT;
    focus = s.focus % 10;
    sound_on = s.sound ? 1 : 0;
    st_answers = s.answers; st_right = s.right; st_rounds = s.rounds; st_best = s.best; st_days = s.days;
    st_last_day = s.last_day;
}

static void review_ask(void)
{
    start_quiz(rv_words[rv_idx]);
    q_type = rand() % 3;
}

static void review_start(void)
{
    int pool[WORD_COUNT], n = 0;
    for (int i = 0; i < WORD_COUNT; i++) if (stage[i] >= 3) pool[n++] = i;
    if (n < 4) { toast(STR_REVIEW_NEED); return; }
    for (int i = n - 1; i > 0; i--) { int j = rand() % (i + 1), t = pool[i]; pool[i] = pool[j]; pool[j] = t; }
    for (int i = 0; i < 10; i++) rv_words[i] = pool[i % n];
    rv_idx = 0; rv_score = 0; rv_active = 1;
    review_ask();
}

static void review_next(void)
{
    rv_ok[rv_idx] = q_ok;
    if (q_ok) rv_score++;
    rv_idx++;
    if (rv_idx < 10) {
        ov = OV_NONE;
        review_ask();
        ov_a = 1;
        return;
    }
    rv_active = 0;
    st_rounds++;
    rv_new_best = (unsigned)rv_score > st_best;
    if (rv_new_best) st_best = (unsigned)rv_score;
    game_save();
    ov = OV_NONE;
    open_ov(OV_RESULT);
    burst(480, 220, GOLD, rv_score >= 7 ? 30 : 8, 20, 1.0f);
}

static const int MENU_HD[8] = {STR_RESUME, STR_HERBARIUM, STR_PROGRESS, STR_QUICK_REVIEW, STR_LANGUAGE, STR_SOUND, STR_RESTART, STR_QUIT};

static int sw_update(float dt)
{
    (void)dt;
    int ok = pressed & BTN_OK, back = pressed & BTN_BACK;
    if (scene == SC_PROG) {
        if (ov == OV_NONE && (ok || back || (pressed & (BTN_SQR | BTN_START)))) set_scene(SC_GARDEN);
        return 1;
    }
    if (ov == OV_RESULT) {
        if (!ov_closing && (ok || back) && ov_t > 0.5f) close_ov(0);
        return 1;
    }
    if (ov == OV_MENU) {
        if (ov_closing) return 1;
        if (pressed & BTN_UP) m_sel = (m_sel + 7) % 8;
        if (pressed & BTN_DOWN) m_sel = (m_sel + 1) % 8;
        if (m_sel == 4 && (pressed & (BTN_LEFT | BTN_RIGHT | BTN_OK))) {
            int d = (pressed & BTN_LEFT) ? -1 : 1;
            lang_pref += d;
            if (lang_pref < -1) lang_pref = LANG_COUNT - 1;
            if (lang_pref >= LANG_COUNT) lang_pref = -1;
            opt.lang = -1;
            load_lang(effective_lang());
            game_save();
        } else if (m_sel == 5 && (pressed & (BTN_LEFT | BTN_RIGHT | BTN_OK))) {
            sound_on ^= 1;
            plat_set_sound(sound_on);
            game_save();
        } else if (ok) {
            if (m_sel == 0) close_ov(0);
            else if (m_sel == 1) { ov = OV_NONE; h_sel = focus_word(); set_scene(SC_HERB); }
            else if (m_sel == 2) { ov = OV_NONE; set_scene(SC_PROG); }
            else if (m_sel == 3) { ov = OV_NONE; set_scene(SC_GARDEN); review_start(); }
            else if (m_sel == 6) { c_sel = 1; ov = OV_NONE; open_ov(OV_CONFIRM); ov_a = 1; }
            else if (m_sel == 7) { game_save(); plat_request_quit(); }
        }
        if (back || (pressed & BTN_START)) close_ov(0);
        return 1;
    }
    if (ov == OV_QUIZ && rv_active && !ov_closing) {
        if (q_answered && (ok || back)) { review_next(); return 1; }
        if (!q_answered && back) { rv_active = 0; close_ov(0); return 1; }
        return 0;
    }
    if (ov == OV_NONE && (scene == SC_GARDEN || scene == SC_HERB)) {
        if (pressed & BTN_SQR) { set_scene(SC_PROG); return 1; }
        if (scene == SC_GARDEN && (pressed & BTN_SELECT)) { review_start(); return 1; }
    }
    return 0;
}

static void draw_menu_hd(float a)
{
    dim(a);
    float pw = 400, ph = 84 + 8 * 44, px = 480 - pw / 2, py = 44 + 12 * (1 - ease_out(a));
    panel(px, py, pw, ph, 22, a);
    spr(SPR_SEAL_GARDEN, px + 38, py + 38, 0.45f, 0.45f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(STR_MENU, UI_H1), px + 64, py + 38, 0, CA(INK, a), 1, 30);
    for (int i = 0; i < 8; i++) {
        float cy = py + 92 + i * 44;
        int sel = i == m_sel;
        if (sel) {
            rrect(px + 20, cy - 19, pw - 40, 38, 19, C4(GOLD.r, GOLD.g, GOLD.b, (int)(40 * a)));
            rrect_line(px + 20, cy - 19, pw - 40, 38, 19, CA(GOLD, a));
        }
        sw_hit(px + 20, cy - 21, pw - 40, 42, HK_MSEL, i);
        txt_mid(&A_LANG, UI(MENU_HD[i], UI_BODY), px + 42, cy, 0, CA(sel ? INK : MUTED, a), 1, 22);
        float vx = px + pw - 42;
        if (i == 4 || i == 5) {
            float vw;
            if (i == 4 && lang_pref >= 0) {
                txt_mid(&A_JP, JP_LANGNAME(lang_pref), vx - 14, cy, 2, CA(GOLD, a), 1, 22);
                vw = txt_w(&A_JP, JP_LANGNAME(lang_pref));
            } else {
                int s = i == 4 ? STR_AUTO : (sound_on ? STR_ON : STR_OFF);
                txt_mid(&A_LANG, UI(s, UI_BODY), vx - 14, cy, 2, CA(GOLD, a), 1, 22);
                vw = txt_w(&A_LANG, UI(s, UI_BODY));
            }
            if (sel) {
                txt_mid(&A_JP, JP_CHEV_R, vx + 4, cy, 2, CA(GOLD, a), 1, 22);
                txt_mid(&A_JP, JP_CHEV_L, vx - 24 - vw, cy, 2, CA(GOLD, a), 1, 22);
            }
        }
    }
    Hint h[2] = {{ok_glyph(), STR_CHOOSE}, {back_glyph(), STR_BACK}};
    hints(h, 2, px + pw - 22, py + ph + 28, a);
}

static void draw_herb_hd(void)
{
    bg_draw(1, WHITE);
    rect(0, 0, 960, 544, C4(6, 8, 14, 120));
    ambient_front(0.5f);
    float a = smooth(0, 0.3f, scene_t);
    spr(SPR_SEAL_HERBARIUM, 44, 38, 0.5f, 0.5f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(STR_HERBARIUM, UI_H1), 72, 38, 0, CA(INK, a), 1, 30);
    int n = bloom_count();
    float lw = txt_w(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL));
    txt_mid(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL), 934, 39, 2, CA(MUTED, a), 1, 16);
    num_draw(n, WORD_COUNT, NUM_BODY, 934 - lw - 8, 38, 2, CA(INK, a), 22);
    for (int t = 0; t < THEME_COUNT; t++) {
        float y0 = 72 + t * 74;
        spr(THEME_SEAL[t], 40, y0 + 26, 0.36f, 0.36f, 0, CA(WHITE, a), 0);
        txt_fit(&A_JP, JP_THEMEKANA(t), 40, y0 + 56, 1, CA(MUTED, 0.8f * a), 12, 64);
        for (int i = 0; i < 10; i++) {
            int w = t * 10 + i, sel = w == h_sel, st = stage[w];
            float x = 74 + i * 61, y = y0;
            Col fc = word_col(w);
            sw_hit(x, y, 56, 68, HK_HSEL, w);
            rrect(x, y, 56, 68, 12, st >= 3 ? C4(fc.r / 5 + 10, fc.g / 5 + 12, fc.b / 5 + 18, (int)(200 * a)) : C4(255, 255, 255, (int)(12 * a)));
            if (sel) {
                spr(SPR_GLOW, x + 28, y + 34, 1.4f, 1.4f, 0, C4(GOLD.r, GOLD.g, GOLD.b, (int)(70 * a)), 1);
                rrect_line(x, y, 56, 68, 12, CA(GOLD, a));
            } else rrect_line(x, y, 56, 68, 12, C4(255, 255, 255, (int)(24 * a)));
            if (st >= 3) {
                spr(SPR_GLOW, x + 28, y + 24, 0.7f, 0.7f, 0, C4(fc.r, fc.g, fc.b, (int)(60 * a)), 1);
                spr(SPR_FLOWER0 + WORDS[w].shape, x + 28, y + 24, 0.34f, 0.34f, (float)((w * 37) % 72), CA(fc, a), 0);
                spr(SPR_CENTER, x + 28, y + 24, 0.32f, 0.32f, 0, CA(WHITE, a), 0);
            } else {
                spr(SPR_FLOWER0 + WORDS[w].shape, x + 28, y + 24, 0.30f, 0.30f, (float)((w * 37) % 72), C4(70, 82, 104, (int)(150 * a)), 0);
                stage_dots(x + 28, y + 24, st, a * 0.9f);
            }
            txt_mid(&A_JP, JP_KANJI(w, KANJI_CELL), x + 28, y + 52, 1, st >= 3 ? CA(INK, a) : CA(MUTED, 0.6f * a), 0.9f, 22);
        }
    }
    int w = h_sel, st = stage[w];
    Col fc = word_col(w);
    float px = 700, py = 72, pw = 240, ph = 432;
    panel(px, py, pw, ph, 18, a);
    float cx = px + pw / 2;
    if (st >= 3) {
        spr(SPR_GLOW, cx, py + 92, 3.2f, 3.2f, 0, C4(fc.r, fc.g, fc.b, (int)(90 * a)), 1);
        spr(SPR_FLOWER0 + WORDS[w].shape, cx, py + 92, 1.2f, 1.2f, T * 5, CA(fc, a), 0);
        spr(SPR_CENTER, cx, py + 92, WORDS[w].shape == 2 ? 0.7f : 1.0f, WORDS[w].shape == 2 ? 0.7f : 1.0f, 0, CA(WHITE, a), 0);
    } else {
        spr(SPR_FLOWER0 + WORDS[w].shape, cx, py + 92, 1.1f, 1.1f, 0, C4(70, 82, 104, (int)(120 * a)), 0);
    }
    txt_mid(&A_JP, JP_KANA(w, KANA_BIG), cx, py + 184, 1, CA(WHITE, 0.75f * a), 1, 30);
    float kw = txt_w(&A_JP, JP_KANJI(w, KANJI_HUGE)), ks = kw * 0.62f > 200 ? 200 / kw : 0.62f;
    txt_mid(&A_JP, JP_KANJI(w, KANJI_HUGE), cx, py + 248, 1, CA(INK, a), ks, 112);
    if (st >= 1) txt_fit(&A_LANG, TXT_MEAN(w, MEAN_BIG), cx, py + 312, 1, CA(GOLD, a), 36, pw - 30);
    txt_mid(&A_LANG, UI(st >= 3 ? STR_ST3 : STR_LOCKED, UI_SMALL), cx, py + 356, 1, CA(st >= 3 ? JADE : MUTED, a), 1, 16);
    int t = WORDS[w].theme;
    float nw = txt_w(&A_LANG, UI(theme_str(t), UI_SMALL));
    spr(THEME_SEAL[t], cx - nw / 2 - 14, py + 394, 0.3f, 0.3f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(theme_str(t), UI_SMALL), cx - nw / 2 + 2, py + 394, 0, CA(MUTED, a), 1, 16);
    Hint h[3] = {{ok_glyph(), STR_GARDEN}, {SPR_BTN_SQUARE, STR_PROGRESS}, {back_glyph(), STR_BACK}};
    hints(h, 3, 940, 526, a);
}

static void pct_draw(int v, float x, float cy, Col c)
{
    float w = num_w(v, -1, NUM_H1) + txt_w(&A_JP, JP_NUM(NUM_H1, 11));
    num_draw(v, -1, NUM_H1, x - w, cy, 0, c, 30);
    txt_mid(&A_JP, JP_NUM(NUM_H1, 11), x - txt_w(&A_JP, JP_NUM(NUM_H1, 11)), cy, 0, CA(c, 0.7f), 1, 30);
}

static void draw_progress(void)
{
    bg_draw(1, WHITE);
    rect(0, 0, 960, 544, C4(6, 8, 14, 140));
    ambient_front(0.4f);
    float a = smooth(0, 0.3f, scene_t);
    spr(SPR_SEAL_GARDEN, 44, 38, 0.5f, 0.5f, 0, CA(WHITE, a), 0);
    txt_mid(&A_LANG, UI(STR_PROGRESS, UI_H1), 72, 38, 0, CA(INK, a), 1, 30);
    static const Col SC[4] = {{120, 110, 100, 255}, {96, 168, 112, 255}, {214, 170, 120, 255}, {246, 184, 200, 255}};
    for (int t = 0; t < THEME_COUNT; t++) {
        float y = 104 + t * 66;
        int cnt[4] = {0, 0, 0, 0};
        for (int i = 0; i < 10; i++) cnt[stage[t * 10 + i]]++;
        rrect(30, y - 28, 570, 56, 16, C4(255, 255, 255, (int)(10 * a)));
        spr(THEME_SEAL[t], 58, y, 0.38f, 0.38f, 0, CA(WHITE, a), 0);
        txt_fit(&A_LANG, UI(theme_str(t), UI_BODY), 88, y, 0, CA(INK, a), 22, 140);
        float bx = 240, bw = 270, x = bx;
        for (int s = 3; s >= 0; s--) {
            float w = bw * cnt[s] / 10.0f;
            if (w > 0.5f) rrect(x, y - 7, w, 14, 7, CA(SC[s], a));
            x += w;
        }
        rrect_line(bx - 1, y - 8, bw + 2, 16, 8, C4(255, 255, 255, (int)(30 * a)));
        num_draw(cnt[3], 10, NUM_BODY, 586, y, 2, CA(cnt[3] == 10 ? GOLD : INK, a), 22);
    }
    for (int s = 0; s < 4; s++) {
        float lx = 60 + s * 136;
        rrect(lx, 498, 14, 14, 7, CA(SC[s], a));
        txt_mid(&A_LANG, UI(STR_ST0 + s, UI_SMALL), lx + 22, 505, 0, CA(MUTED, a), 1, 16);
    }
    float px = 624, py = 76, pw = 306, ph = 410;
    panel(px, py, pw, ph, 18, a);
    float cx = px + pw / 2;
    int n = bloom_count();
    spr(SPR_GLOW, cx, py + 70, 2.4f, 2.4f, 0, C4(246, 184, 200, (int)(80 * a)), 1);
    spr(SPR_FLOWER0, cx, py + 70, 0.8f, 0.8f, T * 6, C4(246, 184, 200, (int)(255 * a)), 0);
    spr(SPR_CENTER, cx, py + 70, 0.8f, 0.8f, 0, CA(WHITE, a), 0);
    num_draw(n, WORD_COUNT, NUM_H1, cx, py + 140, 1, CA(INK, a), 30);
    txt_mid(&A_LANG, UI(STR_IN_BLOOM, UI_SMALL), cx, py + 172, 1, CA(MUTED, a), 1, 16);
    float lx = px + 26, rx = px + pw - 26, y = py + 214;
    txt_mid(&A_LANG, UI(STR_ACCURACY, UI_BODY), lx, y, 0, CA(MUTED, a), 1, 22);
    if (st_answers) pct_draw((int)(st_right * 100u / st_answers), rx, y, CA(JADE, a));
    else txt_mid(&A_JP, JP_NUM(NUM_H1, 10), rx, y, 2, CA(MUTED, a), 1, 30);
    y += 44;
    txt_mid(&A_LANG, UI(STR_ANSWERS, UI_BODY), lx, y, 0, CA(MUTED, a), 1, 22);
    num_draw((int)st_answers, -1, NUM_BODY, rx, y, 2, CA(INK, a), 22);
    y += 44;
    txt_mid(&A_LANG, UI(STR_ROUNDS, UI_BODY), lx, y, 0, CA(MUTED, a), 1, 22);
    num_draw((int)st_rounds, -1, NUM_BODY, rx, y, 2, CA(INK, a), 22);
    y += 44;
    txt_mid(&A_LANG, UI(STR_BEST, UI_BODY), lx, y, 0, CA(MUTED, a), 1, 22);
    num_draw((int)st_best, 10, NUM_BODY, rx, y, 2, CA(GOLD, a), 22);
    y += 44;
    txt_mid(&A_LANG, UI(STR_DAYS, UI_BODY), lx, y, 0, CA(MUTED, a), 1, 22);
    num_draw((int)st_days, -1, NUM_BODY, rx, y, 2, CA(INK, a), 22);
    Hint h[1] = {{back_glyph(), STR_BACK}};
    hints(h, 1, 930, 526, a);
}

static void draw_result(float a)
{
    dim(a);
    float pw = 480, ph = 300, px = 480 - pw / 2, py = 120 + 12 * (1 - ease_out(a));
    panel(px, py, pw, ph, 22, a);
    txt_mid(&A_LANG, UI(STR_REVIEW_DONE, UI_H1), 480, py + 42, 1, CA(INK, a), 1, 30);
    spr(SPR_GLOW, 480, py + 116, 3.6f, 2.0f, 0, C4(GOLD.r, GOLD.g, GOLD.b, (int)(60 * a)), 1);
    num_draw(rv_score, 10, NUM_H1, 480, py + 112, 1, CA(GOLD, a), 30);
    for (int i = 0; i < 10; i++) {
        float x = 480 + (i - 4.5f) * 36, y = py + 182;
        Col c = rv_ok[i] ? word_col(rv_words[i]) : C4(70, 82, 104, 255);
        spr(SPR_FLOWER0 + WORDS[rv_words[i]].shape, x, y, 0.26f, 0.26f, T * 8 + i * 30, CA(c, a), 0);
        if (rv_ok[i]) spr(SPR_CENTER, x, y, 0.26f, 0.26f, 0, CA(WHITE, a), 0);
    }
    if (rv_new_best) txt_mid(&A_LANG, UI(STR_NEW_BEST, UI_BODY), 480, py + 234, 1, CA(JADE, a), 1, 22);
    else {
        float bw = txt_w(&A_LANG, UI(STR_BEST, UI_BODY)) + 12 + num_w((int)st_best, 10, NUM_BODY);
        txt_mid(&A_LANG, UI(STR_BEST, UI_BODY), 480 - bw / 2, py + 234, 0, CA(MUTED, a), 1, 22);
        num_draw((int)st_best, 10, NUM_BODY, 480 + bw / 2, py + 234, 2, CA(INK, a), 22);
    }
    Hint h[1] = {{ok_glyph(), STR_CONT}};
    hints(h, 1, px + pw - 24, py + ph - 28, a);
}

static int sw_draw_scene(void)
{
    if (scene == SC_HERB) { draw_herb_hd(); return 1; }
    if (scene == SC_PROG) { draw_progress(); return 1; }
    if (scene == SC_GARDEN && ov == OV_NONE) {
        draw_garden();
        Hint h[2] = {{SPR_BTN_SQUARE, STR_PROGRESS}, {SPR_BTN_SELECT, STR_QUICK_REVIEW}};
        hints(h, 2, 926, 72, 1);
        return 1;
    }
    return 0;
}

static int sw_draw_overlay(float a)
{
    if (ov == OV_MENU) { draw_menu_hd(a); return 1; }
    if (ov == OV_RESULT) { draw_result(a); return 1; }
    if (ov == OV_QUIZ && rv_active) {
        draw_quiz(a);
        float w = txt_w(&A_LANG, UI(STR_QUICK_REVIEW, UI_SMALL)) + 16 + num_w(rv_idx + 1, 10, NUM_BODY);
        rrect(480 - w / 2 - 16, 6, w + 32, 26, 13, C4(8, 10, 20, (int)(170 * a)));
        txt_mid(&A_LANG, UI(STR_QUICK_REVIEW, UI_SMALL), 480 - w / 2, 19, 0, CA(GOLD, a), 1, 16);
        num_draw(rv_idx + 1, 10, NUM_BODY, 480 + w / 2, 19, 2, CA(INK, a), 22);
        return 1;
    }
    return 0;
}

typedef struct { int scene, ov, closing, focus, bed, q_sel, q_answered, m_sel, c_sel, h_sel; float pop; } Snap;

static Snap snap(void)
{
    Snap s = {scene, ov, ov_closing, focus, bed, q_sel, q_answered, m_sel, c_sel, h_sel, ov == OV_GROW ? pop[g_word] : 0};
    return s;
}

static void react(const Snap *b, const Snap *a)
{
    if (!b->q_answered && a->q_answered && a->ov == OV_QUIZ) {
        st_answers++;
        if (q_ok) st_right++;
        plat_sound(q_ok ? SND_OK : SND_BAD);
        if (!q_ok) game_save();
        return;
    }
    if (a->ov != b->ov) {
        if (a->ov == OV_GROW) plat_sound(SND_WATER);
        else if (a->ov == OV_BLOOM || a->ov == OV_RESULT) plat_sound(SND_BLOOM);
        else if (a->ov != OV_NONE && a->ov != OV_QUIZ) plat_sound(SND_OPEN);
        return;
    }
    if (a->closing && !b->closing) { plat_sound(SND_BACK); return; }
    if (a->ov == OV_GROW && a->pop > 0.95f && b->pop <= 0.95f) { plat_sound(SND_GROW); return; }
    if (a->scene != b->scene) { plat_sound(a->scene == SC_GARDEN ? SND_BACK : SND_OPEN); return; }
    if (a->bed != b->bed) { plat_sound(SND_SWISH); return; }
    if (a->focus != b->focus || a->q_sel != b->q_sel || a->m_sel != b->m_sel || a->c_sel != b->c_sel || a->h_sel != b->h_sel)
        plat_sound(SND_MOVE);
}

int main(int argc, char **argv)
{
    memset(&opt, 0, sizeof(opt));
    opt.lang = -1; opt.enter_cross = -1;
    if (!plat_init(argc, argv, &opt)) return 1;
    {
        char path[300];
        snprintf(path, sizeof(path), "%s/wordgarden.cfg", plat_save_dir());
        char *cfg = read_text_file(path);
        if (cfg) { opts_parse_cfg(&opt, cfg); free(cfg); }
    }
    GS = plat_scale();
    char path[300];
    snprintf(path, sizeof(path), "%s/sprites.wga", plat_asset_dir()); atlas_load(&A_SPR, path);
    snprintf(path, sizeof(path), "%s/bg.wga", plat_asset_dir()); atlas_load(&A_BG, path);
    snprintf(path, sizeof(path), "%s/text_jp.wga", plat_asset_dir()); atlas_load(&A_JP, path);
    srand((unsigned)(nk_now() * 1000.0));
    ambient_init();
    game_load();
    plat_set_sound(sound_on);
    long day = plat_day();
    if (day > 0 && day != st_last_day) { st_days++; st_last_day = (int)day; game_save(); }
    load_lang(effective_lang());
    for (int i = 0; i < WORD_COUNT; i++) growv[i] = stage[i];
    if (opt.showcase) showcase_garden();
    if (opt.bed) { bed = opt.bed; bedx = (float)bed; }
    if (opt.focus) focus = opt.focus % 10;
    if (opt.tour) { showcase_garden(); tour_step = 0; tour_t = 0; set_scene(SC_TITLE); }
    if (!strcmp(opt.screen, "progress")) set_scene(SC_PROG);
    else apply_screen(opt.screen);
    if (opt.screen[0]) { scene_t = 5; ov_a = ov != OV_NONE ? 1 : 0; ov_t = 2; }

    while (!plat_want_quit() && plat_frame_begin()) {
        float dt = plat_frame_dt();
        if (dt > 0.05f) dt = 0.05f;
        Snap before = snap();
        game_update(dt);
        Snap after = snap();
        react(&before, &after);
        hit_cur ^= 1;
        nhits[hit_cur] = 0;
        game_draw();
        plat_frame_end();
    }
    game_save();
    atlas_free(&A_LANG); atlas_free(&A_JP); atlas_free(&A_BG); atlas_free(&A_SPR);
    plat_shutdown();
    return 0;
}
