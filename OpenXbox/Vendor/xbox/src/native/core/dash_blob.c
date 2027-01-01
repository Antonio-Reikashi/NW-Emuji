/* Copyright (C) 2026-present PortareOS */
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "native/core/dash.h"

#ifdef __APPLE__
#define BLOB_SECTION ".section __TEXT,__const\n"
#define BLOB_END ".text\n"
#define BLOB_LABEL(n) ".private_extern _" #n "\n_" #n ":\n"
#else
#define BLOB_SECTION ".pushsection .rodata\n"
#define BLOB_END ".popsection\n"
#define BLOB_LABEL(n) ".hidden " #n "\n" #n ":\n"
#endif

/* The open system font (native/dash/fonts), gzip-compressed, and its licence. */
__asm__(BLOB_SECTION
        ".balign 16\n"
        BLOB_LABEL(nc_dash_font_start)
        ".incbin \"" NC_DASH_FONT "\"\n"
        BLOB_LABEL(nc_dash_font_end)
        BLOB_LABEL(nc_dash_font_license_start)
        ".incbin \"" NC_DASH_FONT_LICENSE "\"\n"
        BLOB_LABEL(nc_dash_font_license_end)
        BLOB_END);

extern const uint8_t nc_dash_font_start[], nc_dash_font_end[];
extern const uint8_t nc_dash_font_license_start[], nc_dash_font_license_end[];

const uint8_t *nc_dash_font_gz(size_t *size)
{
    *size = (size_t)(nc_dash_font_end - nc_dash_font_start);
    return nc_dash_font_start;
}

const uint8_t *nc_dash_font_license(size_t *size)
{
    *size = (size_t)(nc_dash_font_license_end - nc_dash_font_license_start);
    return nc_dash_font_license_start;
}
