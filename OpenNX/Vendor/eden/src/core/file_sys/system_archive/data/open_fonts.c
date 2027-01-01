// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

// Font data served by the shared font service. The fonts themselves are licensed under the
// SIL Open Font License 1.1; see dist/fonts/README.md for their origin and licence text.

#include <stddef.h>

const unsigned char nx_open_font_japanese[] = {
#embed "../../../../../dist/fonts/NotoSansJP-Regular.otf"
};
const size_t nx_open_font_japanese_size = sizeof(nx_open_font_japanese);

const unsigned char nx_open_font_korean[] = {
#embed "../../../../../dist/fonts/NotoSansKR-Regular.otf"
};
const size_t nx_open_font_korean_size = sizeof(nx_open_font_korean);
