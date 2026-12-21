// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_RETRO_PACK_H
#define NW_RETRO_PACK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum {
    NWRP_OK = 0,
    NWRP_ERR_OPEN = -1,
    NWRP_ERR_FORMAT = -2,
    NWRP_ERR_MEMBER = -3,
    NWRP_ERR_LIMIT = -4,
    NWRP_ERR_MEMORY = -5,
    NWRP_ERR_DAMAGED = -6,
    NWRP_ERR_WRITE = -7,
    NWRP_ERR_CANCELED = -8,
};

typedef struct {
    char member[256];
    uint64_t bytes;
    uint64_t packed;
    uint32_t crc32;
    int method;
    int ours;
    char sha256[65];
    char ext[16];
} nwrp_info;

int nwrp_inspect(const char *path, const char *extensions, nwrp_info *out);
int nwrp_load(const char *path, const char *extensions, size_t limit, uint8_t **data, size_t *size, nwrp_info *info);
enum { NWRP_DEFLATE = 8, NWRP_ZSTD = 93 };
int nwrp_pack(const char *path, const uint8_t *data, size_t size, const char *member, const char *ext, int method, int level);
typedef int (*nwrp_progress)(void *user, uint64_t done, uint64_t total);
int nwrp_pack_progress(const char *path, const uint8_t *data, size_t size, const char *member, const char *ext, int method, int level,
                       nwrp_progress progress, void *user);
void nwrp_sha256_hex(const uint8_t *data, size_t size, char out[65]);

#ifdef __cplusplus
}
#endif
#endif
