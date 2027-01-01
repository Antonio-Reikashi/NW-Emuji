// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct NWPS1Chd NWPS1Chd;
typedef struct {
    uint32_t number;
    int audio;
    uint64_t firstSector;
    uint32_t sectors;
    uint32_t pregap;
} NWPS1ChdTrack;
NWPS1Chd *NWPS1ChdOpen(const char *path);
NWPS1Chd *NWPS1ChdOpenAt(const char *path, uint64_t offset, uint64_t size);
void NWPS1ChdClose(NWPS1Chd *disc);
uint32_t NWPS1ChdSectorBytes(const NWPS1Chd *disc);
uint64_t NWPS1ChdSectors(const NWPS1Chd *disc);
uint32_t NWPS1ChdTrackCount(const NWPS1Chd *disc);
int NWPS1ChdTrackAt(const NWPS1Chd *disc, uint32_t index, NWPS1ChdTrack *track);
int NWPS1ChdRead(NWPS1Chd *disc, uint64_t first, uint32_t count, uint8_t *to);
int NWPS1ChdNote(const char *path, char *to, uint32_t capacity);
int NWPS1ChdNoteAt(const char *path, uint64_t offset, uint64_t size, char *to, uint32_t capacity);
int NWPS1SetDisc(const char *path, uint32_t number, uint64_t *offset, uint64_t *size);
int NWPS1WriteSet(const char *const *discs, uint32_t count, const char *comment, const char *destination);
int64_t NWPS1DiscBytes(const char *folder);
#ifdef __cplusplus
}
#endif
