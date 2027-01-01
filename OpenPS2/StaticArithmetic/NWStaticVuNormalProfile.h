// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace NWStaticVuNormalProfile
{
enum class Mode : std::uint8_t { Precise, NormalJITHybrid };
enum class Binary : std::uint8_t { Add, Subtract, Multiply };

struct Policy
{
    Mode mode = Mode::Precise;
    std::uint8_t vuIndex = 1;
    std::uint8_t clampMode = 1;
    bool exactRequiredByGameDB = false;
    bool overflowGamefix = false;
    bool addSubGamefix = false;
    std::uint64_t expectedFPCR = 0;
    bool prevalidated = false;
};

struct Result
{
    std::uint32_t bits[4]{};
    std::uint16_t macFlagSZ = 0;
    std::uint8_t statusCauseSZ = 0;
    std::uint16_t stickyOR = 0;
};

struct Accumulate
{
    Result product;
    Result result;
};

bool EnabledInThisBuild();
bool TryBinary(const Policy& policy, Binary op, const std::uint32_t fs[4],
    const std::uint32_t ft[4], std::uint8_t activeMask, Result& output);
bool TryAccumulate(const Policy& policy, const std::uint32_t acc[4],
    const std::uint32_t fs[4], const std::uint32_t ft[4], bool subtract,
    std::uint8_t activeMask, Accumulate& output);
}
