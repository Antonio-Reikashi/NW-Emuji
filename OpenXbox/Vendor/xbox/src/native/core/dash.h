/* Copyright (C) 2026-present PortareOS */
/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef NATIVE_CORE_DASH_H
#define NATIVE_CORE_DASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The bundled open system font, gzip-compressed, and its licence text. */
const uint8_t *nc_dash_font_gz(size_t *size);
const uint8_t *nc_dash_font_license(size_t *size);

/* The open system font as C:\Xbox.xtf (book: C:\XBox Book.xtf) has it; NULL
 * if it can't be unpacked. */
const uint8_t *nc_dash_font(bool book, size_t *size);
/* Whether the host file is that font, byte for byte. */
bool nc_dash_font_is_ours(const char *path, bool book);

bool nc_dash_install(const char *hdd);

#endif
