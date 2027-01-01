// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "autostart.h"
#include "snapshot.h"
#include "state.h"

#define FAST_FRAMES 16

static const char *const extensions[] = { "dsk", "cdt", "tzx", "sna", "m3u", NULL };
static const NWComputerModel models[] = {
    { "auto", "Auto" }, { "6128", "CPC 6128" }, { "664", "CPC 664" }, { "464", "CPC 464" },
    { "auto-green", "Auto (GT65)" }, { "6128-green", "CPC 6128 (GT65)" }, { "664-green", "CPC 664 (GT65)" }, { "464-green", "CPC 464 (GT65)" }
};

static const NWComputerKey keyList[] = {
    { "esc", "ESC", NULL, 0, 4, false }, { "1", "1", "!", 0, 4, false }, { "2", "2", "\"", 0, 4, false }, { "3", "3", "#", 0, 4, false },
    { "4", "4", "$", 0, 4, false }, { "5", "5", "%", 0, 4, false }, { "6", "6", "&", 0, 4, false }, { "7", "7", "'", 0, 4, false },
    { "8", "8", "(", 0, 4, false }, { "9", "9", ")", 0, 4, false }, { "0", "0", "_", 0, 4, false }, { "minus", "-", "=", 0, 4, false },
    { "caret", "^", "\xc2\xa3", 0, 4, false }, { "clr", "CLR", NULL, 0, 4, false }, { "del", "DEL", NULL, 0, 4, false },
    { "f7", "F7", NULL, 0, 4, false }, { "f8", "F8", NULL, 0, 4, false }, { "f9", "F9", NULL, 0, 4, false },
    { "tab", "TAB", NULL, 1, 6, false }, { "q", "Q", NULL, 1, 4, false }, { "w", "W", NULL, 1, 4, false }, { "e", "E", NULL, 1, 4, false },
    { "r", "R", NULL, 1, 4, false }, { "t", "T", NULL, 1, 4, false }, { "y", "Y", NULL, 1, 4, false }, { "u", "U", NULL, 1, 4, false },
    { "i", "I", NULL, 1, 4, false }, { "o", "O", NULL, 1, 4, false }, { "p", "P", NULL, 1, 4, false }, { "at", "@", "|", 1, 4, false },
    { "lbracket", "[", "{", 1, 4, false }, { "return", "RETURN", NULL, 1, 6, false },
    { "f4", "F4", NULL, 1, 4, false }, { "f5", "F5", NULL, 1, 4, false }, { "f6", "F6", NULL, 1, 4, false },
    { "caps", "CAPS", NULL, 2, 7, false }, { "a", "A", NULL, 2, 4, false }, { "s", "S", NULL, 2, 4, false }, { "d", "D", NULL, 2, 4, false },
    { "f", "F", NULL, 2, 4, false }, { "g", "G", NULL, 2, 4, false }, { "h", "H", NULL, 2, 4, false }, { "j", "J", NULL, 2, 4, false },
    { "k", "K", NULL, 2, 4, false }, { "l", "L", NULL, 2, 4, false }, { "colon", ":", "*", 2, 4, false }, { "semicolon", ";", "+", 2, 4, false },
    { "rbracket", "]", "}", 2, 4, false },
    { "f1", "F1", NULL, 2, 4, false }, { "f2", "F2", NULL, 2, 4, false }, { "f3", "F3", NULL, 2, 4, false },
    { "shift", "SHIFT", NULL, 3, 8, true }, { "z", "Z", NULL, 3, 4, false }, { "x", "X", NULL, 3, 4, false }, { "c", "C", NULL, 3, 4, false },
    { "v", "V", NULL, 3, 4, false }, { "b", "B", NULL, 3, 4, false }, { "n", "N", NULL, 3, 4, false }, { "m", "M", NULL, 3, 4, false },
    { "comma", ",", "<", 3, 4, false }, { "period", ".", ">", 3, 4, false }, { "slash", "/", "?", 3, 4, false },
    { "backslash", "\\", "`", 3, 4, false }, { "rshift", "SHIFT", NULL, 3, 8, true },
    { "f0", "F0", NULL, 3, 4, false }, { "up", "\xe2\x86\x91", NULL, 3, 4, false }, { "fdot", "F.", NULL, 3, 4, false },
    { "ctrl", "CTRL", NULL, 4, 8, true }, { "copy", "COPY", NULL, 4, 6, false }, { "space", " ", NULL, 4, 32, false },
    { "enter", "ENTER", NULL, 4, 10, false },
    { "left", "\xe2\x86\x90", NULL, 4, 4, false }, { "down", "\xe2\x86\x93", NULL, 4, 4, false }, { "right", "\xe2\x86\x92", NULL, 4, 4, false }
};
#define KEY_COUNT (sizeof keyList / sizeof *keyList)

static const char *const matrix[80] = {
    "up", "right", "down", "f9", "f6", "f3", "enter", "fdot", "left", "copy", "f7", "f8", "f5", "f1", "f2", "f0",
    "clr", "lbracket", "return", "rbracket", "f4", "shift", "backslash", "ctrl", "caret", "minus", "at", "p", "semicolon", "colon", "slash", "period",
    "0", "9", "o", "i", "l", "k", "m", "comma", "8", "7", "u", "y", "h", "j", "n", "space",
    "6", "5", "r", "t", "g", "f", "b", "v", "4", "3", "e", "w", "s", "d", "c", "x",
    "1", "2", "esc", "q", "tab", "a", "caps", "z", NULL, NULL, NULL, NULL, NULL, NULL, NULL, "del"
};

static bool hasExtension(const char *path, const char *ext) {
    size_t n = strlen(path), k = strlen(ext);
    if (n < k + 1 || path[n - k - 1] != '.') return false;
    for (size_t i = 0; i < k; i++) if ((path[n - k + i] | 32) != ext[i]) return false;
    return true;
}

static uint8_t sniff(const uint8_t *p, size_t n, const char *path) {
    if (n >= 8 && (!memcmp(p, "MV - CPC", 8) || !memcmp(p, "EXTENDED", 8))) return MEDIA_DISK;
    if (n >= 8 && !memcmp(p, "MV - SNA", 8)) return MEDIA_SNAPSHOT;
    if (n >= 8 && !memcmp(p, "ZXTape!\x1a", 8)) return MEDIA_TAPE;
    if (n >= 12 && !memcmp(p, "RIFF", 4) && (!memcmp(p + 8, "AMS!", 4) || !memcmp(p + 8, "Ams!", 4))) return MEDIA_CARTRIDGE;
    if (path && hasExtension(path, "m3u")) return MEDIA_LIST;
    return MEDIA_NONE;
}

static bool containsWord(const uint8_t *p, size_t n, const char *word) {
    size_t k = strlen(word);
    for (size_t i = 0; i + k <= n; i++) {
        size_t j = 0;
        while (j < k && (p[i + j] | 32) == word[j]) j++;
        if (j == k && (i + k == n || p[i + k] == '\r' || p[i + k] == '\n' || p[i + k] == ' ' || p[i + k] == '#')) return true;
    }
    return false;
}

static int cpcProbe(const uint8_t *head, size_t n, uint64_t fileSize, const char *extension) {
    if (!head || !n) return 0;
    const char *ext = extension ? extension : "";
    if (*ext == '.') ext++;
    char dotted[24];
    snprintf(dotted, sizeof dotted, ".%.20s", ext);
    switch (sniff(head, n, dotted)) {
    case MEDIA_SNAPSHOT: return fileSize < 256 ? 0 : n > 0x6d && head[0x10] >= 2 && head[0x6d] > 3 ? 0 : 98;
    case MEDIA_TAPE: return hasExtension(dotted, "cdt") ? 95 : hasExtension(dotted, "tzx") ? 25 : 40;
    case MEDIA_DISK: {
        bool ibm = false;
        if (n >= 256 + 0x20 && !memcmp(head + 256, "Track-Info", 10))
            for (size_t i = 0; i < head[256 + 0x15] && 256 + 0x18 + i * 8 + 3 < n; i++) {
                uint8_t r = head[256 + 0x18 + i * 8 + 2];
                if (r >= 0xc1 && r <= 0xca) return 95;
                if (r >= 0x41 && r <= 0x4a) return 92;
                if (r >= 1 && r <= 10) ibm = true;
            }
        return ibm ? 45 : 60;
    }
    case MEDIA_LIST:
        if (containsWord(head, n, ".cdt")) return 80;
        if (containsWord(head, n, ".sna")) return 40;
        return containsWord(head, n, ".dsk") ? 60 : 0;
    default: return 0;
    }
}

static int loadRoms(Machine *m, uint8_t model, bool needDos) {
    static const char *const names[3] = { "cpc464.rom", "cpc664.rom", "cpc6128.rom" };
    char path[PATH_MAX_LEN + 32];
    uint8_t *p;
    uint32_t n;
    snprintf(path, sizeof path, "%s/%s", m->support, names[model]);
    int e = readFile(path, 1u << 20, &p, &n);
    if (e == NWC_MISSING) return fail(NWC_NEEDS_ROM, names[model]);
    if (e || n != 0x8000) {
        free(p);
        return fail(NWC_DAMAGED, names[model]);
    }
    memcpy(m->romLow, p, ROM_SIZE);
    memcpy(m->romBasic, p + ROM_SIZE, ROM_SIZE);
    free(p);
    m->hasDos = false;
    m->model = model;
    if (!needDos && model == MODEL_464) return NWC_OK;
    snprintf(path, sizeof path, "%s/amsdos.rom", m->support);
    e = readFile(path, 1u << 20, &p, &n);
    if (e == NWC_MISSING) return needDos ? fail(NWC_NEEDS_ROM, "amsdos.rom") : NWC_OK;
    if (e || n != ROM_SIZE) {
        free(p);
        return fail(NWC_DAMAGED, "amsdos.rom");
    }
    memcpy(m->romDos, p, ROM_SIZE);
    free(p);
    m->hasDos = true;
    return NWC_OK;
}

static Media *mediaAdd(Machine *m, const char *path, uint8_t type, uint64_t id) {
    for (unsigned i = 0; i < m->mediaCount; i++) if (m->media[i].id == id && m->media[i].type == type) return &m->media[i];
    if (m->mediaCount >= MAX_MEDIA) return NULL;
    Media *k = &m->media[m->mediaCount++];
    k->type = type;
    k->id = id;
    snprintf(k->path, sizeof k->path, "%s", path);
    return k;
}

static int listRead(Machine *m, const char *path, char *text) {
    const char *slash = strrchr(path, '/');
    int folder = slash ? (int)(slash - path) + 1 : 0;
    char *save = NULL;
    for (char *line = strtok_r(text, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        if ((unsigned char)line[0] == 0xef && (unsigned char)line[1] == 0xbb) line += 3;
        while (*line == ' ' || *line == '\t') line++;
        size_t n = strlen(line);
        while (n && (line[n - 1] == ' ' || line[n - 1] == '\t')) line[--n] = 0;
        if (!n || *line == '#') continue;
        if (*line == '/' || !strncmp(line, "../", 3) || strstr(line, "/../")) return NWC_DAMAGED;
        char full[PATH_MAX_LEN];
        if (snprintf(full, sizeof full, "%.*s%s", folder, path, line) >= (int)sizeof full) return NWC_DAMAGED;
        uint8_t *p;
        uint32_t size;
        int e = readFile(full, MEDIA_LIMIT, &p, &size);
        if (e) return e;
        uint8_t type = sniff(p, size, NULL);
        uint64_t id = hashBytes(p, size, HASH_START);
        free(p);
        if (type != MEDIA_DISK && type != MEDIA_TAPE) return NWC_UNSUPPORTED;
        if (!mediaAdd(m, full, type, id)) break;
    }
    return m->mediaCount ? NWC_OK : NWC_DAMAGED;
}

static void cpcDestroy(void *core) {
    Machine *m = core;
    if (!m) return;
    for (int i = 0; i < 2; i++) {
        diskFlush(m, &m->disk[i]);
        diskFree(&m->disk[i]);
        free(m->fb[i]);
    }
    free(m->tape.data);
    free(m);
}

static int cpcPrepare(Machine *m, const NWComputerConfig *config) {
    uint8_t type = MEDIA_NONE, *p = NULL;
    uint32_t n = 0;
    int e;
    const char *media = config->media && *config->media ? config->media : NULL;
    if (media) {
        if (strlen(media) >= PATH_MAX_LEN) return fail(NWC_MISSING, "path");
        e = readFile(media, MEDIA_LIMIT, &p, &n);
        if (e) return fail(e, "media");
        type = sniff(p, n, media);
        m->gameId = hashBytes(p, n, HASH_START);
        if (type == MEDIA_NONE || type == MEDIA_CARTRIDGE) {
            free(p);
            return fail(NWC_UNSUPPORTED, "media");
        }
    }
    int snapshotModel = MODEL_6128;
    if (type == MEDIA_LIST) {
        e = listRead(m, media, (char *)p);
        for (unsigned i = 0; i < m->mediaCount; i++) m->gameId = (m->gameId ^ m->media[i].id) * 0x100000001b3ull;
        type = m->mediaCount ? m->media[0].type : MEDIA_NONE;
    } else if (type == MEDIA_SNAPSHOT) {
        e = snapshotCheck(p, n, &snapshotModel);
        if (!e) mediaAdd(m, media, type, m->gameId);
    } else {
        e = NWC_OK;
        if (type) mediaAdd(m, media, type, m->gameId);
    }
    if (e) {
        free(p);
        return fail(e, "media");
    }

    const char *model = config->model ? config->model : "";
    bool needDos = type == MEDIA_DISK;
    int chosen = -1;
    if (strstr(model, "464")) chosen = MODEL_464;
    else if (strstr(model, "664")) chosen = MODEL_664;
    else if (strstr(model, "6128")) chosen = MODEL_6128;
    m->green = strstr(model, "green") != NULL;
    m->crtc.type = 0;
    const char *crtc = strstr(model, "crtc");
    if (crtc && crtc[4] >= '0' && crtc[4] <= '4') m->crtc.type = (uint8_t)(crtc[4] - '0');
    if (type == MEDIA_SNAPSHOT) {
        e = loadRoms(m, (uint8_t)snapshotModel, false);
    } else if (chosen >= 0) {
        e = loadRoms(m, (uint8_t)chosen, needDos);
    } else {
        e = NWC_NEEDS_ROM;
        if (type == MEDIA_TAPE) e = loadRoms(m, MODEL_464, false);
        if (e) e = loadRoms(m, MODEL_6128, needDos);
    }
    if (e) {
        free(p);
        return e;
    }
    paletteBuild(m);
    psgTables(m);
    if (type == MEDIA_DISK) e = diskOpen(m, &m->disk[0], m->media[0].path, true);
    if (type == MEDIA_TAPE) e = tapeOpen(&m->tape, m->media[0].path, 0);
    if (e) {
        free(p);
        return fail(e, "media");
    }
    machineReset(m, true);
    if (type == MEDIA_SNAPSHOT) e = snapshotApply(m, p, n);
    else typistStart(m, type);
    free(p);
    return e ? fail(e, "media") : NWC_OK;
}

static void *cpcCreate(const NWComputerConfig *config, int *error) {
    int e = NWC_OK;
    fail(NWC_OK, "");
    Machine *m = config && config->support ? calloc(1, sizeof *m) : NULL;
    if (!m) {
        e = fail(NWC_DAMAGED, "config");
    } else {
        for (int i = 0; i < 2; i++) {
            m->fb[i] = malloc(FB_W * FB_H * 4);
            if (!m->fb[i]) e = fail(NWC_DAMAGED, "memory");
            else for (int k = 0; k < FB_W * FB_H; k++) m->fb[i][k] = 0xff000000u;
        }
        m->tape.ended = true;
        m->fast = config->fastLoad;
        m->ntsc = config->ntsc;
        if (snprintf(m->support, sizeof m->support, "%s", config->support) >= (int)sizeof m->support ||
            snprintf(m->writable, sizeof m->writable, "%s", config->writable ? config->writable : "") >= (int)sizeof m->writable)
            e = fail(NWC_MISSING, "path");
        if (!e) e = cpcPrepare(m, config);
        if (e) {
            char keep[sizeof lastErrorText];
            memcpy(keep, lastErrorText, sizeof keep);
            for (int i = 0; i < 2; i++) m->disk[i].dirty = false;
            cpcDestroy(m);
            memcpy(lastErrorText, keep, sizeof keep);
            m = NULL;
        }
    }
    if (error) *error = e;
    return m;
}

static bool cpcBusy(void *core) {
    const Machine *m = core;
    return fdcBusy(m) || tapeBusy(m);
}

static void frameOnce(Machine *m, bool draw) {
    m->draw = draw;
    m->frameDone = false;
    while (!m->frameDone) zStep(m);
    psgSync(m);
    tapeSync(m);
    fdcSync(m);
    typistFrame(m);
    for (int i = 0; i < 10; i++) {
        m->keysHit[i] = m->keysUp[i];
        m->keysUp[i] = 0;
    }
    for (int i = 0; i < 2; i++)
        if (m->disk[i].dirty && !fdcBusy(m)) {
            if (!diskFlush(m, &m->disk[i])) m->disk[i].dirty = false;
        }
}

static void cpcFrame(void *core, bool draw) {
    Machine *m = core;
    for (int i = 1; m->fast && i < FAST_FRAMES && (cpcBusy(m) || typistBusy(m)); i++) {
        frameOnce(m, false);
        m->audioCount = 0;
    }
    frameOnce(m, draw);
}

static const uint32_t *cpcPixels(void *core, unsigned *width, unsigned *height, unsigned *stride) {
    Machine *m = core;
    if (width) *width = FB_W;
    if (height) *height = FB_H;
    if (stride) *stride = FB_W;
    return m->fb[m->front];
}

static double cpcAspect(void *core) {
    (void)core;
    return 1.302;
}

static double cpcRate(void *core) {
    return 1000000.0 / (((Machine *)core)->ntsc ? 262 * 64 : 312 * 64);
}

static size_t cpcAudio(void *core, int16_t *stereo, size_t max) {
    Machine *m = core;
    size_t n = m->audioCount < max ? m->audioCount : max;
    memcpy(stereo, m->audio, n * 4);
    memmove(m->audio, m->audio + n, (m->audioCount - n) * 4);
    m->audioCount -= (uint32_t)n;
    return n;
}

static void cpcJoystick(void *core, unsigned port, uint32_t mask) {
    Machine *m = core;
    if (port > 1) return;
    uint8_t v = mask & 15;
    if (mask & NWC_FIRE1) v |= 32;
    if (mask & NWC_FIRE2) v |= 16;
    if (mask & NWC_FIRE3) v |= 64;
    m->joy[port] = v;
}

static void cpcKey(void *core, const char *id, bool down) {
    Machine *m = core;
    if (!id) return;
    if (!strcmp(id, "rshift")) id = "shift";
    for (int i = 0; i < 80; i++) {
        if (!matrix[i] || strcmp(matrix[i], id)) continue;
        uint8_t bit = 1 << (i & 7);
        if (down) {
            m->keys[i / 8] |= bit;
            m->keysHit[i / 8] |= bit;
            m->keysUp[i / 8] |= bit;
        } else {
            m->keys[i / 8] &= ~bit;
        }
        return;
    }
}

static void cpcMouse(void *core, int dx, int dy, uint32_t buttons) {
    (void)core;
    (void)dx;
    (void)dy;
    (void)buttons;
}

static void cpcReset(void *core, bool cold) {
    Machine *m = core;
    uint8_t type = m->mediaCount ? m->media[0].type : MEDIA_NONE;
    machineReset(m, cold);
    if (m->tape.data) tapeRewind(&m->tape, m->now);
    if (type == MEDIA_DISK && !m->disk[0].present) type = MEDIA_NONE;
    if (type == MEDIA_TAPE && !m->tape.data) type = MEDIA_NONE;
    uint8_t *p;
    uint32_t n;
    if (type == MEDIA_SNAPSHOT && !readFile(m->media[0].path, MEDIA_LIMIT, &p, &n)) {
        snapshotApply(m, p, n);
        free(p);
    }
    typistStart(m, type);
}

static unsigned cpcMediaCount(void *core) {
    return ((Machine *)core)->mediaCount;
}

static int cpcInsert(void *core, unsigned drive, const char *path) {
    Machine *m = core;
    if (drive > 1) return fail(NWC_UNSUPPORTED, "drive");
    if (!path || !*path) {
        diskFlush(m, &m->disk[drive]);
        uint32_t revision = m->disk[drive].revision + 1;
        diskFree(&m->disk[drive]);
        m->disk[drive].revision = revision;
        return NWC_OK;
    }
    if (*path == '#') {
        unsigned long i = strtoul(path + 1, NULL, 10);
        if (i >= m->mediaCount) return fail(NWC_MISSING, "media");
        path = m->media[i].path;
    }
    if (strlen(path) >= PATH_MAX_LEN) return fail(NWC_MISSING, "path");
    uint8_t *p;
    uint32_t n;
    int e = readFile(path, MEDIA_LIMIT, &p, &n);
    if (e) return fail(e, "media");
    uint8_t type = sniff(p, n, NULL);
    uint64_t id = hashBytes(p, n, HASH_START);
    free(p);
    if (type == MEDIA_TAPE) {
        tapeSync(m);
        e = tapeOpen(&m->tape, path, m->now);
    } else if (type == MEDIA_DISK) {
        if (!m->hasDos) return fail(NWC_NEEDS_ROM, "amsdos.rom");
        fdcSync(m);
        diskFlush(m, &m->disk[drive]);
        e = diskOpen(m, &m->disk[drive], path, true);
    } else {
        e = NWC_UNSUPPORTED;
    }
    if (e) return fail(e, "media");
    mediaAdd(m, path, type, id);
    return NWC_OK;
}

static size_t cpcStateSize(void *core) { return stateWrite(core, NULL, 0); }

static int cpcStateSave(void *core, uint8_t *data, size_t capacity, size_t *written) {
    if (written) *written = 0;
    if (!data) return fail(NWC_DAMAGED, "state buffer");
    size_t n = stateWrite(core, data, capacity);
    if (!n) return fail(NWC_DAMAGED, "state buffer");
    if (written) *written = n;
    return NWC_OK;
}

static int cpcStateLoad(void *core, const uint8_t *data, size_t size) {
    return data ? stateRead(core, data, size) : fail(NWC_DAMAGED, "state");
}

static const char *cpcLastError(void) { return lastErrorText; }

static const NWComputerCore core = {
    .system = "cpc", .extensions = extensions, .models = models, .modelCount = sizeof models / sizeof *models,
    .keys = keyList, .keyCount = KEY_COUNT, .stateVersion = STATE_VERSION,
    .probe = cpcProbe, .create = cpcCreate, .destroy = cpcDestroy, .frame = cpcFrame, .pixels = cpcPixels,
    .aspect = cpcAspect, .rate = cpcRate, .audio = cpcAudio, .joystick = cpcJoystick, .key = cpcKey, .mouse = cpcMouse,
    .reset = cpcReset, .mediaCount = cpcMediaCount, .insert = cpcInsert, .busy = cpcBusy,
    .stateSize = cpcStateSize, .stateSave = cpcStateSave, .stateLoad = cpcStateLoad, .lastError = cpcLastError
};

__attribute__((visibility("default"))) const NWComputerCore *NWComputerCPC(void) { return &core; }
