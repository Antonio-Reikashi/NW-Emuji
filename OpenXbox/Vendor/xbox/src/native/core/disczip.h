// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NATIVE_CORE_DISCZIP_H
#define NATIVE_CORE_DISCZIP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NcZip NcZip;

NcZip *nc_zip_open(int fd, bool *is_zip);
bool nc_zip_read(NcZip *z, void *buf, size_t len, uint64_t off);
uint64_t nc_zip_size(const NcZip *z);
void nc_zip_close(NcZip *z);

long nc_lz4_block(const uint8_t *in, size_t n, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
