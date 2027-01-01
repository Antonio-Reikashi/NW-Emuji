// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { NWComputerOK = 0, NWComputerMissing = 1, NWComputerDamaged = 2, NWComputerOtherGame = 3, NWComputerOtherVersion = 4, NWComputerUnsupported = 5, NWComputerNeedsROM = 6 };

typedef struct NWComputerSetup {
    const char *system;
    const char *identity;
    const char *media;
    const char *support;
    const char *writable;
    const char *model;
    bool fastLoad;
    bool ntsc;
} NWComputerSetup;

typedef struct NWComputerHost NWComputerHost;
typedef void (*NWComputerSound)(void *context, int16_t left, int16_t right);

typedef struct NWComputerKeyEntry {
    const char *id;
    const char *label;
    const char *shifted;
    int row;
    int width4;
    bool sticky;
} NWComputerKeyEntry;

bool NWComputerAvailable(const char *system);
bool NWComputerTakes(const char *system, const char *extension);
bool NWComputerKeyAt(const char *system, unsigned index, NWComputerKeyEntry *entry);
bool NWComputerModelAt(const char *system, unsigned index, const char **identifier, const char **title);
const char *NWComputerLastError(const char *system);
NWComputerHost *NWComputerHostCreate(const NWComputerSetup *setup, int *error);
void NWComputerHostDestroy(NWComputerHost *);
void NWComputerHostFrame(NWComputerHost *, bool draw, NWComputerSound sound, void *context);
unsigned NWComputerHostWidth(NWComputerHost *);
unsigned NWComputerHostHeight(NWComputerHost *);
const uint32_t *NWComputerHostPixels(NWComputerHost *);
double NWComputerHostRate(NWComputerHost *);
double NWComputerHostAspect(NWComputerHost *);
void NWComputerHostJoystick(NWComputerHost *, unsigned port, uint32_t mask);
void NWComputerHostKey(NWComputerHost *, const char *key, bool down);
void NWComputerHostMouse(NWComputerHost *, int dx, int dy, uint32_t buttons);
void NWComputerHostRelease(NWComputerHost *);
void NWComputerHostReset(NWComputerHost *, bool cold);
int NWComputerHostInsert(NWComputerHost *, unsigned drive, const char *path);
bool NWComputerHostBusy(NWComputerHost *);
int NWComputerHostStateSave(NWComputerHost *, const char *path);
int NWComputerHostStateLoad(NWComputerHost *, const char *path);
int NWComputerHostStateCheck(NWComputerHost *, const char *path);

#ifdef __cplusplus
}
#endif
