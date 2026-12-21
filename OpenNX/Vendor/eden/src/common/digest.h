// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <memory>
#include <span>

#include "common/common_types.h"

namespace Common::Digest {

using Sha256Hash = std::array<u8, 32>;
using Sha1Hash = std::array<u8, 20>;
using Md5Hash = std::array<u8, 16>;

Sha256Hash Sha256(std::span<const u8> data);
Sha1Hash Sha1(std::span<const u8> data);
Md5Hash Md5(std::span<const u8> data);

class Sha256Stream {
public:
    Sha256Stream();
    ~Sha256Stream();
    Sha256Stream(const Sha256Stream&) = delete;
    Sha256Stream& operator=(const Sha256Stream&) = delete;

    void Update(std::span<const u8> data);
    Sha256Hash Finish();

private:
    struct State;
    std::unique_ptr<State> state;
};

}
