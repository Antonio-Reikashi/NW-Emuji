// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
namespace NWVU1RegisterMetadata {
inline constexpr std::array<bool,32> kKnownLowerOP_T3_00_OPCODE = {{
    false,false,false,false,false,false,false,false,false,false,false,false,true,true,true,true,
    true,false,false,false,false,false,false,false,false,true,true,true,true,true,true,true,
}};
inline constexpr std::array<bool,32> kKnownLowerOP_T3_01_OPCODE = {{
    false,false,false,false,false,false,false,false,false,false,false,false,true,true,true,true,
    true,false,false,false,false,false,false,false,false,false,true,false,true,true,true,true,
}};
inline constexpr std::array<bool,32> kKnownLowerOP_T3_10_OPCODE = {{
    false,false,false,false,false,false,false,false,false,false,false,false,false,true,true,true,
    true,false,false,false,false,false,false,false,false,false,false,false,true,true,true,true,
}};
inline constexpr std::array<bool,32> kKnownLowerOP_T3_11_OPCODE = {{
    false,false,false,false,false,false,false,false,false,false,false,false,false,true,true,true,
    true,false,false,false,false,false,false,false,false,false,false,false,true,false,true,false,
}};
inline constexpr std::array<bool,64> kKnownLowerOP_OPCODE = {{
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    true,true,true,false,true,true,false,false,false,false,false,false,false,false,false,false,
}};
inline constexpr std::array<bool,128> kKnown_LOWER_OPCODE = {{
    true,true,false,false,true,true,false,false,true,true,false,false,false,false,false,false,
    true,true,true,true,true,true,true,true,true,false,true,true,true,false,false,false,
    true,true,false,false,true,true,false,false,true,true,false,false,true,true,true,true,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
}};
inline constexpr std::array<bool,32> kKnown_UPPER_FD_00_TABLE = {{
    true,true,true,true,true,true,true,true,true,true,true,true,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
}};
inline constexpr std::array<bool,32> kKnown_UPPER_FD_01_TABLE = {{
    true,true,true,true,true,true,true,true,true,true,true,true,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
}};
inline constexpr std::array<bool,32> kKnown_UPPER_FD_10_TABLE = {{
    true,true,true,true,true,true,true,true,true,true,true,true,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
}};
inline constexpr std::array<bool,32> kKnown_UPPER_FD_11_TABLE = {{
    true,true,true,true,true,true,true,true,true,true,false,true,false,false,false,false,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
}};
inline constexpr std::array<bool,64> kKnown_UPPER_OPCODE = {{
    true,true,true,true,true,true,true,true,true,true,true,true,true,true,true,true,
    true,true,true,true,true,true,true,true,true,true,true,true,true,true,true,true,
    true,true,true,true,true,true,true,true,true,true,true,true,true,true,true,true,
    false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,false,
}};
inline bool KnownUpper(std::uint32_t word) {
    const auto op=word&63u, fd=(word>>6)&31u;
    switch(op) {
    case 60:return kKnown_UPPER_FD_00_TABLE[fd];
    case 61:return kKnown_UPPER_FD_01_TABLE[fd];
    case 62:return kKnown_UPPER_FD_10_TABLE[fd];
    case 63:return kKnown_UPPER_FD_11_TABLE[fd];
    default:return kKnown_UPPER_OPCODE[op];
    }
}
inline bool KnownLower(std::uint32_t word) {
    const auto main=word>>25;
    if(main!=64u)return kKnown_LOWER_OPCODE[main];
    const auto op=word&63u, fd=(word>>6)&31u;
    switch(op) {
    case 60:return kKnownLowerOP_T3_00_OPCODE[fd];
    case 61:return kKnownLowerOP_T3_01_OPCODE[fd];
    case 62:return kKnownLowerOP_T3_10_OPCODE[fd];
    case 63:return kKnownLowerOP_T3_11_OPCODE[fd];
    default:return kKnownLowerOP_OPCODE[op];
    }
}
}
