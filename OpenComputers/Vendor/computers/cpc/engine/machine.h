// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../common/NWComputer.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FB_W 768
#define FB_H 272
#define ROM_SIZE 0x4000
#define MAX_TRACKS 84
#define MAX_SECTORS 29
#define RAW_MAX 65536
#define AUDIO_MAX 8192
#define FIR_TAPS 64
#define FIR_PHASES 48
#define MAX_MEDIA 32
#define PATH_MAX_LEN 1024
#define MEDIA_LIMIT (32u * 1024 * 1024)

enum { MODEL_464, MODEL_664, MODEL_6128 };
enum { MEDIA_NONE, MEDIA_DISK, MEDIA_TAPE, MEDIA_SNAPSHOT, MEDIA_LIST, MEDIA_CARTRIDGE };

typedef struct {
    union { uint16_t af; struct { uint8_t f, a; }; };
    union { uint16_t bc; struct { uint8_t c, b; }; };
    union { uint16_t de; struct { uint8_t e, d; }; };
    union { uint16_t hl; struct { uint8_t l, h; }; };
    union { uint16_t ix; struct { uint8_t ixl, ixh; }; };
    union { uint16_t iy; struct { uint8_t iyl, iyh; }; };
    union { uint16_t wz; struct { uint8_t wzl, wzh; }; };
    uint16_t af2, bc2, de2, hl2, sp, pc;
    uint8_t i, r, im;
    bool iff1, iff2, halted, eiDelay;
} CPU;

typedef struct {
    uint8_t type, sel, reg[32];
    uint8_t c0, c9, c4, hsCount, vsCount, adjust;
    uint16_t ma, maRow;
    bool hs, vs, hde, vde, inAdjust;
    uint8_t deDelay;
} CRTC;

typedef struct {
    uint8_t pen, ink[17], config, mode, ram, rom;
    uint8_t intCount, hsSinceVs, hsTicks;
    bool irq;
} GateArray;

typedef struct {
    int32_t x, y;
    int32_t sinceSync;
} Beam;

typedef struct {
    uint8_t a, b, c, control;
} PPI;

typedef struct {
    uint8_t sel, reg[16];
    uint64_t time;
    uint16_t tone[3], envCount;
    uint8_t noise, half, envStep;
    uint8_t out[3];
    uint32_t lfsr;
    bool envHold;
    uint8_t envAttack;
    int16_t hist[FIR_TAPS][2];
    uint8_t histPos;
    uint16_t phase;
    int32_t dcIn[2], dcOut[2];
} PSG;

typedef struct {
    uint8_t c, h, r, n, st1, st2;
    uint32_t offset, size;
} Sector;

typedef struct {
    uint8_t count, gap, filler;
    uint8_t *data;
    uint32_t size;
    Sector s[MAX_SECTORS];
} Track;

typedef struct {
    Track t[MAX_TRACKS][2];
    uint8_t tracks, sides;
    bool present, modified, dirty;
    uint32_t revision;
    uint64_t id;
    char path[PATH_MAX_LEN];
} Disk;

enum { FDC_COMMAND, FDC_SEARCH, FDC_READ, FDC_WRITE, FDC_FORMAT, FDC_FINISH, FDC_RESULT };

typedef struct {
    uint8_t cmd[9], cmdLen, cmdNeed;
    uint8_t res[7], resLen, resPos;
    uint8_t phase, op;
    uint8_t st0, st1, st2;
    uint8_t srt;
    bool motor;
    uint8_t cyl[4];
    uint8_t seekTarget[4];
    bool seeking[4], seekDone[4], seekFail[4];
    uint64_t seekTime[4];
    uint64_t when;
    uint64_t activity;
    uint32_t index, length;
    uint8_t c, h, r, n, eot;
    int8_t sector;
    uint8_t trackCount;
    uint8_t weak;
    uint8_t scanHit;
    uint8_t fmt[4 * MAX_SECTORS];
} FDC;

typedef struct {
    bool valid;
    uint8_t drive, cyl, head;
    uint32_t revision;
    uint32_t length;
    uint32_t idPos[MAX_SECTORS], dataPos[MAX_SECTORS];
    uint8_t copies[MAX_SECTORS];
    uint8_t bytes[RAW_MAX];
} RawTrack;

typedef struct {
    uint8_t *data;
    uint32_t size;
    uint64_t id;
    char path[PATH_MAX_LEN];
    uint64_t time;
    bool motor, ended, level;
    uint32_t block, next;
    uint8_t stage, type;
    int64_t remain;
    uint32_t pulses, pulseLen;
    uint32_t dataPos, dataLen;
    uint8_t bit, half, lastBits;
    uint32_t zero, one, sync1, sync2, pause;
    uint32_t loopStart, loopCount;
    uint32_t callPos, callIndex, callCount;
    uint32_t symPos, symIndex, symRep, symPulse;
} Tape;

typedef struct {
    uint8_t text[96];
    uint8_t length, pos, stage;
    uint16_t wait;
} Typist;

typedef struct {
    uint8_t type;
    uint64_t id;
    char path[PATH_MAX_LEN];
} Media;

typedef struct Machine {
    CPU cpu;
    CRTC crtc;
    GateArray ga;
    Beam beam;
    PPI ppi;
    PSG psg;
    FDC fdc;
    Disk disk[2];
    Tape tape;
    Typist typist;
    uint64_t now;
    uint8_t *rmap[4], *wmap[4];
    uint8_t ram[8][0x4000];
    uint8_t romLow[ROM_SIZE], romBasic[ROM_SIZE], romDos[ROM_SIZE];
    bool hasDos;
    uint8_t keys[10], keysHit[10], keysUp[10], typed[10];
    uint8_t joy[2];
    uint8_t model;
    bool green, ntsc, fast;
    bool draw, frameDone;
    uint8_t front;
    uint32_t *fb[2];
    uint32_t palette[33];
    int16_t audio[AUDIO_MAX][2];
    uint32_t audioCount;
    int16_t fir[FIR_PHASES][FIR_TAPS];
    int32_t volume[16];
    RawTrack raw;
    uint64_t gameId;
    Media media[MAX_MEDIA];
    unsigned mediaCount;
    char support[PATH_MAX_LEN], writable[PATH_MAX_LEN];
} Machine;

static _Thread_local char lastErrorText[256];

static int fail(int code, const char *text) {
    snprintf(lastErrorText, sizeof lastErrorText, "%s", text ? text : "");
    return code;
}

static uint32_t rd16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd24(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16; }
static uint32_t rd32(const uint8_t *p) { return rd24(p) | (uint32_t)p[3] << 24; }

static uint64_t hashBytes(const uint8_t *p, size_t n, uint64_t h) {
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}
#define HASH_START 0xcbf29ce484222325ull

static int readFile(const char *path, uint32_t limit, uint8_t **data, uint32_t *size) {
    *data = NULL;
    *size = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NWC_MISSING;
    long n = -1;
    if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NWC_MISSING; }
    if ((unsigned long)n > limit) { fclose(f); return NWC_UNSUPPORTED; }
    uint8_t *p = malloc((size_t)n + 1);
    if (!p) { fclose(f); return NWC_DAMAGED; }
    size_t got = fread(p, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(p); return NWC_DAMAGED; }
    p[n] = 0;
    *data = p;
    *size = (uint32_t)n;
    return NWC_OK;
}
