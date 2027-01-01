// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/savestate/restore_hints.h"

namespace Core::SaveState {

namespace {
std::optional<RestoreHints> g_hints;
}

std::optional<u64> CodeOffset(FileSys::ProgramAddressSpaceType type, u64 code_address) {
    using Type = FileSys::ProgramAddressSpaceType;
    const u64 lowest = type == Type::Is39Bit   ? 0x8000'0000
                       : type == Type::Is36Bit ? 0x800'0000
                                               : 0x20'0000;
    if (code_address < lowest || ((code_address - lowest) & ~u64{0xfff000}) != 0) {
        return std::nullopt;
    }
    return code_address - lowest;
}

const RestoreHints* GetRestoreHints() {
    return g_hints ? &*g_hints : nullptr;
}

void SetRestoreHints(std::optional<RestoreHints> hints) {
    g_hints = std::move(hints);
}

}
