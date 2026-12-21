// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace emuji_bios {

inline constexpr std::uint32_t kTrapCodeBase = 0xE0000u;
inline constexpr std::uint32_t kTrapCodeMask = 0xFFF00u;

enum class Trap : std::uint32_t {
    Boot = 1,
    Interrupt = 2,
    Exception = 3,
};

inline constexpr std::uint32_t kMipsNop = 0x00000000u;
inline constexpr std::uint32_t kMipsSpin = 0x1000ffffu;

constexpr std::uint32_t trapInstruction(Trap trap) {
    return 0x0000000cu | ((kTrapCodeBase | static_cast<std::uint32_t>(trap)) << 6);
}

std::optional<Trap> decodeTrapCode(std::uint32_t code_field);

struct StubRomLayout {
    static constexpr std::uint32_t kResetVector = 0x000;
    static constexpr std::uint32_t kIopParkVector = 0x180;
    static constexpr std::uint32_t kEeBootTlbRefill = 0x200;
    static constexpr std::uint32_t kEeBootCounter = 0x280;
    static constexpr std::uint32_t kEeBootDebug = 0x300;
    static constexpr std::uint32_t kEeBootCommon = 0x380;
    static constexpr std::uint32_t kEeBootInterrupt = 0x400;
    static constexpr std::uint32_t kEeHalt = 0x500;
    static constexpr std::uint32_t kIdentity = 0x1000;
    static constexpr std::uint32_t kRomBytes = 4u << 20;
};

inline constexpr char kStubRomIdentity[] =
    "Emuji BIOS stub ROM - NW-Emuji's own PS2 BIOS (HLE). Generated; contains no console firmware.";

std::vector<std::uint8_t> buildStubRom(std::size_t total_bytes = StubRomLayout::kRomBytes);

struct VectorWord {
    std::uint32_t address = 0;
    std::uint32_t word = 0;
};
std::vector<VectorWord> ramVectorTraps();

}
