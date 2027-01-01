// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "z80.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace nwzx {

using Bytes = std::vector<u8>;

inline u16 get16(const u8 *p) { return u16(p[0] | p[1] << 8); }
inline u32 get24(const u8 *p) { return u32(p[0] | p[1] << 8 | p[2] << 16); }
inline u32 get32(const u8 *p) { return u32(p[0]) | u32(p[1]) << 8 | u32(p[2]) << 16 | u32(p[3]) << 24; }

u32 checksum(const u8 *data, size_t size);
bool expand(const u8 *data, size_t size, Bytes &out, size_t limit);

struct Saver {
    static constexpr bool loading = false;
    Bytes &out;
    bool ok = true;
    void bytes(u8 *p, size_t n) { out.insert(out.end(), p, p + n); }
    template <class T> void operator()(T &v) {
        u64 x = u64(v);
        for (size_t n = 0; n < sizeof(T); n++) out.push_back(u8(x >> (n * 8)));
    }
};

struct Loader {
    static constexpr bool loading = true;
    const u8 *data;
    size_t size;
    size_t at = 0;
    bool ok = true;
    void bytes(u8 *p, size_t n) {
        if (!ok || size - at < n) {
            ok = false;
            return;
        }
        memcpy(p, data + at, n);
        at += n;
    }
    template <class T> void operator()(T &v) {
        if (!ok || size - at < sizeof(T)) {
            ok = false;
            return;
        }
        u64 x = 0;
        for (size_t n = 0; n < sizeof(T); n++) x |= u64(data[at++]) << (n * 8);
        if constexpr (std::is_same_v<T, bool>) v = x != 0;
        else v = T(x);
    }
};

}
