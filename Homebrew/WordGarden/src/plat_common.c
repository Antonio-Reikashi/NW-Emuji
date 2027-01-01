/* Word Garden - platform-independent option parsing.
 * Copyright (C) 2026 Nihongo Wayfinder. GPL-3.0-or-later. */
#include "platform.h"
#include "gen_assets.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static int lang_from_code(const char *v)
{
    for (int i = 0; i < LANG_COUNT; i++)
        if (strncmp(v, LANG_CODES[i], 2) == 0) return i;
    return -1;
}

static void set_kv(Options *o, const char *k, const char *v)
{
    if (!strcmp(k, "lang")) o->lang = lang_from_code(v);
    else if (!strcmp(k, "showcase")) o->showcase = atoi(v);
    else if (!strcmp(k, "tour")) { o->tour = atoi(v); if (o->tour) o->showcase = 1; }
    else if (!strcmp(k, "screen")) { strncpy(o->screen, v, sizeof(o->screen) - 1); o->screen[sizeof(o->screen) - 1] = 0; }
    else if (!strcmp(k, "bed")) o->bed = atoi(v);
    else if (!strcmp(k, "focus")) o->focus = atoi(v);
    else if (!strcmp(k, "enter")) o->enter_cross = !strcmp(v, "cross") ? 1 : !strcmp(v, "circle") ? 0 : -1;
}

void opts_parse_cfg(Options *o, const char *text)
{
    char line[160];
    while (text && *text) {
        size_t n = strcspn(text, "\r\n");
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, text, n); line[n] = 0;
        text += n; while (*text == '\r' || *text == '\n') text++;
        char *hash = strchr(line, '#'); if (hash) *hash = 0;
        char *eq = strchr(line, '='); if (!eq) continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        while (*k == ' ') k++;
        char *ke = k + strlen(k); while (ke > k && ke[-1] == ' ') *--ke = 0;
        while (*v == ' ') v++;
        char *ve = v + strlen(v); while (ve > v && (ve[-1] == ' ' || ve[-1] == '\t')) *--ve = 0;
        set_kv(o, k, v);
    }
}
