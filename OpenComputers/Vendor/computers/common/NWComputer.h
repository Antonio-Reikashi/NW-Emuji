// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { NWC_OK = 0, NWC_MISSING = 1, NWC_DAMAGED = 2, NWC_OTHER_GAME = 3, NWC_OTHER_VERSION = 4, NWC_UNSUPPORTED = 5, NWC_NEEDS_ROM = 6 };
enum { NWC_UP = 1, NWC_DOWN = 2, NWC_LEFT = 4, NWC_RIGHT = 8, NWC_FIRE1 = 16, NWC_FIRE2 = 32, NWC_FIRE3 = 64, NWC_FIRE4 = 128 };

typedef struct NWComputerKey {
    const char *id;
    const char *label;
    const char *shifted;
    uint8_t row;
    uint8_t width4;
    bool sticky;
} NWComputerKey;

typedef struct NWComputerModel {
    const char *id;
    const char *title;
} NWComputerModel;

typedef struct NWComputerConfig {
    const char *media;
    const char *support;
    const char *writable;
    const char *model;
    bool fastLoad;
    bool ntsc;
} NWComputerConfig;

typedef struct NWComputerCore {
    const char *system;
    const char *const *extensions;
    const NWComputerModel *models;
    unsigned modelCount;
    const NWComputerKey *keys;
    unsigned keyCount;
    uint32_t stateVersion;
    int (*probe)(const uint8_t *head, size_t headSize, uint64_t fileSize, const char *extension);
    void *(*create)(const NWComputerConfig *config, int *error);
    void (*destroy)(void *);
    void (*frame)(void *, bool draw);
    const uint32_t *(*pixels)(void *, unsigned *width, unsigned *height, unsigned *stride);
    double (*aspect)(void *);
    double (*rate)(void *);
    size_t (*audio)(void *, int16_t *stereo, size_t maxFrames);
    void (*joystick)(void *, unsigned port, uint32_t mask);
    void (*key)(void *, const char *id, bool down);
    void (*mouse)(void *, int dx, int dy, uint32_t buttons);
    void (*reset)(void *, bool cold);
    unsigned (*mediaCount)(void *);
    int (*insert)(void *, unsigned drive, const char *path);
    bool (*busy)(void *);
    size_t (*stateSize)(void *);
    int (*stateSave)(void *, uint8_t *data, size_t capacity, size_t *written);
    int (*stateLoad)(void *, const uint8_t *data, size_t size);
    const char *(*lastError)(void);
} NWComputerCore;

const NWComputerCore *NWComputerC64(void);
const NWComputerCore *NWComputerAmiga(void);
const NWComputerCore *NWComputerCPC(void);
const NWComputerCore *NWComputerZX(void);

#ifdef __cplusplus
}
#endif
