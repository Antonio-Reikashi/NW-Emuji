// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstring>

#include "dynarmic/backend/interp/interp.h"

namespace Dynarmic::Backend::Interp {
namespace {

template<std::size_t esize>
inline u64 Replicate64(u64 element) {
    if constexpr (esize == 8) {
        return (element & 0xff) * 0x0101010101010101ull;
    } else if constexpr (esize == 16) {
        return (element & 0xffff) * 0x0001000100010001ull;
    } else if constexpr (esize == 32) {
        return (element & 0xffffffff) * 0x0000000100000001ull;
    } else {
        return element;
    }
}

template<std::size_t esize, bool lower, Handler kNext = nullptr>
IH_EXTERN(H_BroadcastElement) {
    (void)s;
    u64 element = 0;
    std::memcpy(&element, reinterpret_cast<const u8*>(&v[op->a]) + op->e * (esize / 8), esize / 8);
    const u64 r = Replicate64<esize>(element);
    SetQ64(v, op->d, r, lower ? 0 : r);
    NEXT();
}

}
}
