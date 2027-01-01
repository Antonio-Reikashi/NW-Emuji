// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NWC_OK = 0,
    NWC_CANCELED = -1,
    NWC_NO_SPACE = -2,
    NWC_WRITE_FAILED = -3,
    NWC_READ_FAILED = -4,
    NWC_UNSUPPORTED = -5,
    NWC_VERIFY_FAILED = -6,
    NWC_NO_MEMORY = -7,
} NWCStatus;

typedef int (*NWCProgress)(void *user, uint64_t done, uint64_t total);

typedef struct {
    uint64_t inputBytes;
    uint64_t outputBytes;
    uint8_t digest[32];
    uint32_t units;
} NWCResult;

typedef struct {
    int level;
    int threads;
    int qosClass;
    uint32_t blockBytes;
} NWCOptions;

typedef struct {
    uint32_t number;
    int audio;
    uint32_t sectors;
    uint32_t pregap;
} NWCCDTrack;

int NWCCompressCDCHD(const char *const *parts, uint32_t partCount, uint32_t sectorBytes, const NWCCDTrack *tracks,
                     uint32_t trackCount, const char *note, const char *destination, const NWCOptions *options,
                     NWCProgress progress, void *user, NWCResult *result);

int NWCCompressCHD(const char *source, const char *destination, const NWCOptions *options,
                   NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyCHD(const char *path, const NWCResult *expected, NWCProgress progress, void *user);

int NWCCompressZ3DS(const char *source, const char *destination, const char *magic, const NWCOptions *options,
                    NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyZ3DS(const char *path, const NWCResult *expected, NWCProgress progress, void *user);

int NWCCompressFolder(const char *folder, const char *destination, const NWCOptions *options,
                      NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyFolderPack(const char *path, const char *folder, const NWCResult *expected,
                        NWCProgress progress, void *user);

uint64_t NWCExpandedSize(const char *path);

int NWCExpandImage(const char *source, const char *destination, NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyExpanded(const char *path, const NWCResult *expected, int sha1, NWCProgress progress, void *user);

int NWCExpandFolderPack(const char *pack, const char *folder, NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyExpandedFolder(const char *pack, const char *folder, NWCProgress progress, void *user);

int NWCArchiveFolder(const char *folder, const char *root, const char *destination, const NWCOptions *options,
                     NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyArchive(const char *path, const char *folder, const char *root, const NWCResult *expected, NWCProgress progress, void *user);
int NWCArchiveInfo(const char *path, char *root, size_t capacity, char *executable, size_t executableCapacity, uint64_t *bytes);
int NWCExpandArchive(const char *path, const char *root, const char *folder, NWCProgress progress, void *user, NWCResult *result);
int NWCVerifyExpandedArchive(const char *path, const char *root, const char *folder, NWCProgress progress, void *user);
double NWCFolderRatio(const char *folder);

int NWCRvzState(const char *path, uint64_t *discBytes);
int NWCRepackRvz(const char *source, const char *destination, int compress, const NWCOptions *options, NWCProgress progress, void *user,
                 NWCResult *result);
int NWCVerifyRvz(const char *path, const NWCResult *expected, NWCProgress progress, void *user);

typedef struct NWCImage NWCImage;
NWCImage *NWCImageOpen(const char *path);
uint64_t NWCImageSize(const NWCImage *image);
int64_t NWCImageRead(NWCImage *image, uint64_t offset, void *buffer, size_t size);
void NWCImageClose(NWCImage *image);

int64_t NWCPackReadFile(const char *pack, const char *relativePath, void *buffer, size_t capacity);

int64_t NWCPackReadRange(const char *pack, const char *relativePath, uint64_t offset, void *buffer, size_t size);

typedef void (*NWCPackEntry)(void *user, const char *relativePath, uint64_t size);
int64_t NWCPackList(const char *pack, NWCPackEntry entry, void *user);

#ifdef __cplusplus
}
#endif
