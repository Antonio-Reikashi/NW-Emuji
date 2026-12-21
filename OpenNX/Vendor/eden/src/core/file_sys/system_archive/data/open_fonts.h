// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <span>

#include "common/common_types.h"

extern "C" {
extern const unsigned char nx_open_font_japanese[];
extern const std::size_t nx_open_font_japanese_size;
extern const unsigned char nx_open_font_korean[];
extern const std::size_t nx_open_font_korean_size;
}

namespace FileSys::SystemArchive::SharedFontData {

inline std::span<const u8> OpenFontJapanese() {
    return {nx_open_font_japanese, nx_open_font_japanese_size};
}

inline std::span<const u8> OpenFontKorean() {
    return {nx_open_font_korean, nx_open_font_korean_size};
}

}
