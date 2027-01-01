// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emuji_bios/stub_rom.hpp"

#include <algorithm>
#include <cstring>

namespace emuji_bios {
namespace {

void put32(std::vector<std::uint8_t>& rom, std::uint32_t offset, std::uint32_t word) {
    for (unsigned b = 0; b < 4; ++b) rom[offset + b] = static_cast<std::uint8_t>(word >> (8 * b));
}

void putPair(std::vector<std::uint8_t>& rom, std::uint32_t offset, std::uint32_t word) {
    put32(rom, offset, word);
    put32(rom, offset + 4, kMipsNop);
}

}

std::optional<Trap> decodeTrapCode(std::uint32_t code_field) {
    code_field &= 0xFFFFFu;
    if ((code_field & kTrapCodeMask) != kTrapCodeBase) return std::nullopt;
    switch (code_field & 0xFFu) {
    case static_cast<std::uint32_t>(Trap::Boot): return Trap::Boot;
    case static_cast<std::uint32_t>(Trap::Interrupt): return Trap::Interrupt;
    case static_cast<std::uint32_t>(Trap::Exception): return Trap::Exception;
    default: return std::nullopt;
    }
}

std::vector<std::uint8_t> buildStubRom(std::size_t total_bytes) {
    std::vector<std::uint8_t> rom(std::max<std::size_t>(total_bytes, StubRomLayout::kRomBytes), 0);
    using L = StubRomLayout;
    putPair(rom, L::kResetVector, trapInstruction(Trap::Boot));
    putPair(rom, L::kIopParkVector, kMipsSpin);
    putPair(rom, L::kEeBootTlbRefill, trapInstruction(Trap::Exception));
    putPair(rom, L::kEeBootCounter, trapInstruction(Trap::Exception));
    putPair(rom, L::kEeBootDebug, trapInstruction(Trap::Exception));
    putPair(rom, L::kEeBootCommon, trapInstruction(Trap::Exception));
    putPair(rom, L::kEeBootInterrupt, trapInstruction(Trap::Interrupt));
    putPair(rom, L::kEeHalt, kMipsSpin);
    std::memcpy(rom.data() + L::kIdentity, kStubRomIdentity, sizeof(kStubRomIdentity));
    return rom;
}

std::vector<VectorWord> ramVectorTraps() {
    const std::uint32_t trap_exception = trapInstruction(Trap::Exception);
    return {
        {0x80000000u, trap_exception}, {0x80000004u, kMipsNop},
        {0x80000080u, trap_exception}, {0x80000084u, kMipsNop},
        {0x80000100u, trap_exception}, {0x80000104u, kMipsNop},
        {0x80000180u, trap_exception}, {0x80000184u, kMipsNop},
        {0x80000200u, trapInstruction(Trap::Interrupt)}, {0x80000204u, kMipsNop},
    };
}

}
