// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWComputerHost.h"
#include "NWComputer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <zlib.h>

enum { HEADER = 128, CONTAINER = 1, HELD = 24, KEY = 24, SOUND = 1024 };
enum { AT_CONTAINER = 8, AT_ENGINE = 12, AT_LENGTH = 16, AT_CRC = 24, AT_SYSTEM = 32, AT_IDENTITY = 48, AT_HEADER_CRC = 124 };
static const char magic[8] = { 'N', 'W', 'C', 'S', 'T', 'A', 'T', 'E' };
static const uint64_t largest = 256ull << 20;

_Static_assert(NWComputerOK == (int)NWC_OK && NWComputerMissing == (int)NWC_MISSING && NWComputerDamaged == (int)NWC_DAMAGED && NWComputerOtherGame == (int)NWC_OTHER_GAME &&
               NWComputerOtherVersion == (int)NWC_OTHER_VERSION && NWComputerUnsupported == (int)NWC_UNSUPPORTED && NWComputerNeedsROM == (int)NWC_NEEDS_ROM, "codes");

struct NWComputerHost {
    const NWComputerCore *core;
    void *machine;
    char system[16];
    char identity[65];
    char held[HELD][KEY];
    uint32_t *packed;
    size_t capacity;
    unsigned width, height;
    const uint32_t *shown;
    int16_t sound[SOUND * 2];
};

static const NWComputerCore *NWComputerFind(const char *system) {
    if (!system) return NULL;
#if NW_COMPUTER_C64
    if (!strcmp(system, "c64")) return NWComputerC64();
#endif
#if NW_COMPUTER_AMIGA
    if (!strcmp(system, "amiga")) return NWComputerAmiga();
#endif
#if NW_COMPUTER_CPC
    if (!strcmp(system, "cpc")) return NWComputerCPC();
#endif
#if NW_COMPUTER_ZX
    if (!strcmp(system, "zx")) return NWComputerZX();
#endif
    return NULL;
}

bool NWComputerAvailable(const char *system) { return NWComputerFind(system) != NULL; }

bool NWComputerTakes(const char *system, const char *extension) {
    const NWComputerCore *core = NWComputerFind(system);
    if (!core || !extension) return false;
    if (!core->extensions) return true;
    for (const char *const *known = core->extensions; *known; known++)
        if (!strcasecmp(*known, extension)) return true;
    return false;
}

bool NWComputerKeyAt(const char *system, unsigned index, NWComputerKeyEntry *entry) {
    const NWComputerCore *core = NWComputerFind(system);
    if (!core || !core->keys || index >= core->keyCount || !core->keys[index].id || !core->keys[index].label) return false;
    const NWComputerKey *key = core->keys + index;
    *entry = (NWComputerKeyEntry){ key->id, key->label, key->shifted, key->row, key->width4, key->sticky };
    return true;
}

bool NWComputerModelAt(const char *system, unsigned index, const char **identifier, const char **title) {
    const NWComputerCore *core = NWComputerFind(system);
    if (!core || !core->models || index >= core->modelCount || !core->models[index].id || !core->models[index].title) return false;
    *identifier = core->models[index].id;
    *title = core->models[index].title;
    return true;
}

const char *NWComputerLastError(const char *system) {
    const NWComputerCore *core = NWComputerFind(system);
    const char *text = core && core->lastError ? core->lastError() : NULL;
    return text ? text : "";
}

NWComputerHost *NWComputerHostCreate(const NWComputerSetup *setup, int *error) {
    int ignored;
    if (!error) error = &ignored;
    *error = NWC_UNSUPPORTED;
    const NWComputerCore *core = setup ? NWComputerFind(setup->system) : NULL;
    if (!core || !core->create) return NULL;
    NWComputerHost *host = calloc(1, sizeof(*host));
    if (!host) return NULL;
    host->core = core;
    snprintf(host->system, sizeof(host->system), "%s", setup->system);
    snprintf(host->identity, sizeof(host->identity), "%s", setup->identity ? setup->identity : "");
    const NWComputerConfig config = { setup->media, setup->support, setup->writable, setup->model, setup->fastLoad, setup->ntsc };
    *error = NWC_OK;
    host->machine = core->create(&config, error);
    if (!host->machine) {
        if (*error == NWC_OK) *error = NWC_UNSUPPORTED;
        free(host);
        return NULL;
    }
    *error = NWC_OK;
    return host;
}

void NWComputerHostDestroy(NWComputerHost *host) {
    if (!host) return;
    host->core->destroy(host->machine);
    free(host->packed);
    free(host);
}

static void refresh(NWComputerHost *host) {
    unsigned width = 0, height = 0, stride = 0;
    const uint32_t *pixels = host->core->pixels(host->machine, &width, &height, &stride);
    if (!pixels || !width || !height || width > 4096 || height > 4096 || stride < width) return;
    if (stride == width) {
        host->shown = pixels;
    } else {
        const size_t needed = (size_t)width * height;
        if (needed > host->capacity) {
            uint32_t *larger = realloc(host->packed, needed * sizeof(uint32_t));
            if (!larger) return;
            host->packed = larger;
            host->capacity = needed;
        }
        for (unsigned y = 0; y < height; y++)
            memcpy(host->packed + (size_t)y * width, pixels + (size_t)y * stride, width * sizeof(uint32_t));
        host->shown = host->packed;
    }
    host->width = width;
    host->height = height;
}

void NWComputerHostFrame(NWComputerHost *host, bool draw, NWComputerSound sound, void *context) {
    host->core->frame(host->machine, draw);
    for (unsigned round = 0; round < 64; round++) {
        const size_t count = host->core->audio(host->machine, host->sound, SOUND);
        for (size_t i = 0; sound && i < count && i < SOUND; i++) sound(context, host->sound[i * 2], host->sound[i * 2 + 1]);
        if (count < SOUND) break;
    }
    if (draw || !host->shown) refresh(host);
}

static void shown(NWComputerHost *host) { if (!host->shown) refresh(host); }
unsigned NWComputerHostWidth(NWComputerHost *host) { shown(host); return host->width; }
unsigned NWComputerHostHeight(NWComputerHost *host) { shown(host); return host->height; }
const uint32_t *NWComputerHostPixels(NWComputerHost *host) { shown(host); return host->shown; }

double NWComputerHostRate(NWComputerHost *host) {
    const double rate = host->core->rate(host->machine);
    return rate > 40 && rate < 100 ? rate : 50;
}

double NWComputerHostAspect(NWComputerHost *host) {
    const double aspect = host->core->aspect ? host->core->aspect(host->machine) : 0;
    return aspect > 0.5 && aspect < 3 ? aspect : 4.0 / 3;
}

void NWComputerHostJoystick(NWComputerHost *host, unsigned port, uint32_t mask) { host->core->joystick(host->machine, port, mask); }
void NWComputerHostMouse(NWComputerHost *host, int dx, int dy, uint32_t buttons) { if (host->core->mouse) host->core->mouse(host->machine, dx, dy, buttons); }

void NWComputerHostKey(NWComputerHost *host, const char *key, bool down) {
    if (!key || !*key || strlen(key) >= KEY) return;
    int found = -1, empty = -1;
    for (int i = 0; i < HELD; i++) {
        if (!host->held[i][0]) { if (empty < 0) empty = i; }
        else if (!strcmp(host->held[i], key)) found = i;
    }
    if (down == (found >= 0) || (down && empty < 0)) return;
    if (down) snprintf(host->held[empty], KEY, "%s", key);
    else host->held[found][0] = 0;
    host->core->key(host->machine, key, down);
}

void NWComputerHostRelease(NWComputerHost *host) {
    for (int i = 0; i < HELD; i++) {
        if (!host->held[i][0]) continue;
        host->core->key(host->machine, host->held[i], false);
        host->held[i][0] = 0;
    }
    for (unsigned port = 0; port < 2; port++) host->core->joystick(host->machine, port, 0);
    if (host->core->mouse) host->core->mouse(host->machine, 0, 0, 0);
}

void NWComputerHostReset(NWComputerHost *host, bool cold) { NWComputerHostRelease(host); host->core->reset(host->machine, cold); }
int NWComputerHostInsert(NWComputerHost *host, unsigned drive, const char *path) { return host->core->insert(host->machine, drive, path); }
bool NWComputerHostBusy(NWComputerHost *host) { return host->core->busy && host->core->busy(host->machine); }

static void put32(uint8_t *at, uint32_t value) { for (int i = 0; i < 4; i++) at[i] = (uint8_t)(value >> (8 * i)); }
static void put64(uint8_t *at, uint64_t value) { for (int i = 0; i < 8; i++) at[i] = (uint8_t)(value >> (8 * i)); }
static uint32_t get32(const uint8_t *at) { uint32_t v = 0; for (int i = 3; i >= 0; i--) v = v << 8 | at[i]; return v; }
static uint64_t get64(const uint8_t *at) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | at[i]; return v; }
static uint32_t sum(const uint8_t *data, size_t size) {
    uLong crc = crc32(0, NULL, 0);
    while (size) {
        const uInt part = size > (1u << 30) ? 1u << 30 : (uInt)size;
        crc = crc32(crc, data, part);
        data += part;
        size -= part;
    }
    return (uint32_t)crc;
}

int NWComputerHostStateSave(NWComputerHost *host, const char *path) {
    const size_t capacity = host->core->stateSize(host->machine);
    if (!capacity || capacity > largest) return -1;
    uint8_t *data = malloc(HEADER + capacity);
    if (!data) return -1;
    size_t written = 0;
    if (host->core->stateSave(host->machine, data + HEADER, capacity, &written) != NWC_OK || !written || written > capacity) {
        free(data);
        return -1;
    }
    memset(data, 0, HEADER);
    memcpy(data, magic, sizeof(magic));
    put32(data + AT_CONTAINER, CONTAINER);
    put32(data + AT_ENGINE, host->core->stateVersion);
    put64(data + AT_LENGTH, written);
    put32(data + AT_CRC, sum(data + HEADER, written));
    memcpy(data + AT_SYSTEM, host->system, sizeof(host->system));
    memcpy(data + AT_IDENTITY, host->identity, sizeof(host->identity) - 1);
    put32(data + AT_HEADER_CRC, sum(data, AT_HEADER_CRC));
    FILE *file = fopen(path, "wb");
    bool good = file && fwrite(data, 1, HEADER + written, file) == HEADER + written && !fflush(file) && !fsync(fileno(file));
    if (file && fclose(file)) good = false;
    free(data);
    if (!good) remove(path);
    return good ? 0 : -1;
}

static int inspect(NWComputerHost *host, const char *path, uint8_t **payload, size_t *size) {
    uint8_t header[HEADER];
    FILE *file = fopen(path, "rb");
    if (!file) return NWC_MISSING;
    int result = NWC_DAMAGED;
    uint8_t *data = NULL;
    if (fread(header, 1, HEADER, file) != HEADER || memcmp(header, magic, sizeof(magic))) goto done;
    if (get32(header + AT_CONTAINER) > CONTAINER) { result = NWC_OTHER_VERSION; goto done; }
    if (get32(header + AT_HEADER_CRC) != sum(header, AT_HEADER_CRC)) goto done;
    if (memcmp(header + AT_SYSTEM, host->system, sizeof(host->system)) || memcmp(header + AT_IDENTITY, host->identity, sizeof(host->identity) - 1)) {
        result = NWC_OTHER_GAME;
        goto done;
    }
    if (get32(header + AT_ENGINE) > host->core->stateVersion) { result = NWC_OTHER_VERSION; goto done; }
    const uint64_t length = get64(header + AT_LENGTH);
    if (!length || length > largest) goto done;
    data = malloc((size_t)length);
    if (!data) goto done;
    if (fread(data, 1, (size_t)length, file) != length || fgetc(file) != EOF || sum(data, (size_t)length) != get32(header + AT_CRC)) goto done;
    result = NWC_OK;
    if (payload) { *payload = data; *size = (size_t)length; data = NULL; }
done:
    free(data);
    fclose(file);
    return result;
}

int NWComputerHostStateCheck(NWComputerHost *host, const char *path) { return inspect(host, path, NULL, NULL); }

int NWComputerHostStateLoad(NWComputerHost *host, const char *path) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (inspect(host, path, &data, &size) != NWC_OK) return -1;
    NWComputerHostRelease(host);
    const int result = host->core->stateLoad(host->machine, data, size);
    free(data);
    host->shown = NULL;
    return result == NWC_OK ? 0 : -1;
}
