// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bus.h"

enum { KEY_WAIT = 1, KEY_ENTER = 2, KEY_RETURN = 13 };

typedef struct {
    char name[8], ext[3];
    bool hidden, readOnly, header, runnable;
    uint8_t type, user;
    uint32_t bytes;
} Entry;

static unsigned catalogueRead(const Disk *d, Entry *out, unsigned max, bool *boot) {
    const uint8_t *p;
    static const struct { uint8_t first, track; } layout[4] = { { 0xc1, 0 }, { 0x41, 2 }, { 0x01, 1 }, { 0, 0 } };
    unsigned first = 0, track = 0, perTrack = 9;
    *boot = false;
    for (int i = 0; i < 4; i++) {
        if (!layout[i].first) return 0;
        const Sector *s = diskFind(d, layout[i].track, 0, layout[i].first, &p);
        if (!s || s->size < 512 || s->n != 2) continue;
        first = layout[i].first;
        track = layout[i].track;
        if (first == 1) perTrack = 8;
        break;
    }
    if (first == 0x41) {
        const Sector *s = diskFind(d, 0, 0, 0x41, &p);
        if (s && s->size >= 512) {
            unsigned same = 0;
            for (int i = 1; i < 512; i++) same += p[i] == p[0];
            *boot = same < 505;
        }
    }
    unsigned count = 0;
    for (unsigned k = 0; k < 4; k++) {
        const Sector *s = diskFind(d, track, 0, (uint8_t)(first + k), &p);
        if (!s || s->size < 512) continue;
        for (unsigned i = 0; i < 16; i++) {
            const uint8_t *e = p + i * 32;
            if (e[0] > 15) continue;
            bool good = (e[1] & 127) > 32, blank = false;
            for (int j = 1; j < 12; j++) {
                uint8_t ch = e[j] & 127;
                if (ch < 32 || ch == 127 || strchr("<>.,;:=?*[]", ch) || (ch >= 'a' && ch <= 'z')) good = false;
                if (j == 9) blank = false;
                if (ch == 32) blank = true;
                else if (blank) good = false;
            }
            if (!good) continue;
            Entry *x = NULL;
            char full[11];
            for (int j = 0; j < 11; j++) full[j] = (char)(e[j + 1] & 127);
            for (unsigned j = 0; j < count; j++)
                if (!memcmp(out[j].name, full, 8) && !memcmp(out[j].ext, full + 8, 3) && out[j].user == e[0]) x = &out[j];
            if (!x) {
                if (count >= max) continue;
                x = &out[count++];
                memset(x, 0, sizeof *x);
                memcpy(x->name, full, 8);
                memcpy(x->ext, full + 8, 3);
                x->user = e[0];
                x->type = 0xff;
            }
            x->readOnly |= e[9] >> 7;
            x->hidden |= e[10] >> 7;
            x->bytes += e[15] * 128u;
            if (e[12] || !e[15]) continue;
            unsigned block = e[16], sector = block * 2, t = track + sector / perTrack;
            const uint8_t *q;
            const Sector *b = diskFind(d, t, 0, (uint8_t)(first + sector % perTrack), &q);
            if (!b || b->size < 128) continue;
            unsigned sum = 0;
            for (int j = 0; j < 67; j++) sum += q[j];
            if (sum && sum == rd16(q + 67)) {
                x->header = true;
                x->type = q[18];
                uint32_t entry = rd16(q + 26);
                x->runnable = (q[18] & 0x0e) == 0 || ((q[18] & 0x0e) == 2 && entry);
            } else {
                unsigned digits = 0;
                while (digits < 5 && q[digits] >= '0' && q[digits] <= '9') digits++;
                x->type = digits && q[digits] == ' ' ? 0x16 : 0xff;
                x->runnable = x->type == 0x16;
            }
        }
    }
    return count;
}

static int entryScore(const Entry *e, unsigned position) {
    int s = 1000 - (int)position;
    bool basic = e->header ? (e->type & 0x0e) == 0 : e->type == 0x16;
    if (e->user) s -= 20000;
    if (e->hidden) s -= 6000;
    if (!e->bytes) s -= 9000;
    if (!memcmp(e->ext, "BAS", 3)) s += 3000;
    else if (!memcmp(e->ext, "   ", 3)) s += 2500;
    else if (!memcmp(e->ext, "BIN", 3)) s += 1500;
    else s -= 5000;
    if (e->runnable) s += 4000;
    if (basic) s += 700;
    static const char *const good[] = { "DISC    ", "DISK    ", "DISQUE  ", "MENU    ", "GAME    ", "START   ", "LOADER  ", "LOAD    ", "RUN     ", "INTRO   " };
    for (unsigned i = 0; i < sizeof good / sizeof *good; i++) if (!memcmp(e->name, good[i], 8)) s += 1500 - (int)i * 60;
    if (e->name[0] == '-' || e->name[0] == '!') s += 900;
    return s;
}

static bool autostartChoose(const Disk *d, char *out, size_t size) {
    Entry list[64];
    bool boot;
    unsigned n = catalogueRead(d, list, 64, &boot);
    int best = -100000, pick = -1;
    for (unsigned i = 0; i < n; i++) {
        int s = entryScore(&list[i], i);
        if (s > best) {
            best = s;
            pick = (int)i;
        }
    }
    if (boot && (pick < 0 || best < 2000)) {
        snprintf(out, size, "|CPM");
        return true;
    }
    if (pick < 0) return false;
    const Entry *e = &list[pick];
    int nl = 8, el = 3;
    while (nl && e->name[nl - 1] == ' ') nl--;
    while (el && e->ext[el - 1] == ' ') el--;
    snprintf(out, size, "RUN\"%.*s.%.*s", nl, e->name, el, e->ext);
    if (e->user) {
        char t[40];
        snprintf(t, sizeof t, "%s", out);
        snprintf(out, size, "|USER,%d\r%s", e->user, t);
    }
    return true;
}

static void typistStart(Machine *m, uint8_t media) {
    Typist *t = &m->typist;
    memset(t, 0, sizeof *t);
    char text[96] = "";
    if (media == MEDIA_DISK) {
        if (!autostartChoose(&m->disk[0], text, sizeof text - 2)) return;
        strcat(text, "\r");
    } else if (media == MEDIA_TAPE) {
        snprintf(text, sizeof text, "%sRUN\"\r\x01\x02", m->hasDos ? "|TAPE\r" : "");
    } else {
        return;
    }
    t->length = (uint8_t)strlen(text);
    memcpy(t->text, text, t->length);
    t->wait = 150;
}

static bool typistKey(char ch, uint8_t *row, uint8_t *bit, bool *shift) {
    static const char plain[80] =
        "\0\0\0\0\0\0\0\0" "\0\0\0\0\0\0\0\0" "\0[\r]\0\0\\\0" "^-@P;:/." "09OILKM,"
        "87UYHJN " "65RTGFBV" "43EWSDCX" "12\0Q\0A\0Z" "\0\0\0\0\0\0\0\0";
    static const char shifted[80] =
        "\0\0\0\0\0\0\0\0" "\0\0\0\0\0\0\0\0" "\0{\0}\0\0`\0" "\0=|\0+*?>" "_)\0\0\0\0\0<"
        "('\0\0\0\0\0\0" "&%\0\0\0\0\0\0" "$#\0\0\0\0\0\0" "!\"\0\0\0\0\0\0" "\0\0\0\0\0\0\0\0";
    if (ch == KEY_ENTER) {
        *row = 0; *bit = 6; *shift = false;
        return true;
    }
    for (int i = 0; i < 80; i++)
        if (ch && (plain[i] == ch || shifted[i] == ch)) {
            *row = (uint8_t)(i / 8);
            *bit = (uint8_t)(i % 8);
            *shift = plain[i] != ch;
            return true;
        }
    return false;
}

static void typistFrame(Machine *m) {
    Typist *t = &m->typist;
    if (t->pos >= t->length) return;
    if (t->wait) {
        t->wait--;
        return;
    }
    memset(m->typed, 0, sizeof m->typed);
    uint8_t ch = t->text[t->pos], row, bit;
    bool shift;
    if (ch == KEY_WAIT) {
        t->pos++;
        t->wait = 60;
        return;
    }
    if (t->stage == 0 && typistKey((char)ch, &row, &bit, &shift)) {
        m->typed[row] |= 1 << bit;
        if (shift) m->typed[2] |= 32;
        t->stage = 1;
        t->wait = 2;
        return;
    }
    t->stage = 0;
    t->pos++;
    t->wait = ch == '\r' ? 25 : 2;
}

static bool typistBusy(const Machine *m) { return m->typist.pos < m->typist.length; }
