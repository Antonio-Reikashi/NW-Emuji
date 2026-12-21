// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifndef NX_PACKAGE_TITLES
#error "nup_compressed.h is only part of builds with NX_PACKAGE_TITLES"
#endif

#include <array>
#include <functional>
#include <string>

#include "common/common_types.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace FileSys::Nup {

bool HasCompressedSignature(const VirtualFile& file);

VirtualFile OpenCompressed(VirtualFile file, std::string* error = nullptr);

enum class PackStatus : int {
    Ok = 0,
    Canceled = -1,
    NoSpace = -2,
    WriteFailed = -3,
    ReadFailed = -4,
    Unsupported = -5,
    VerifyFailed = -6,
    NoMemory = -7,
};

struct PackOptions {
    int level = 3;
    int threads = 2;
    u32 block_size = 128 * 1024;
};

struct PackResult {
    u64 input_bytes = 0;
    u64 output_bytes = 0;
    std::array<u8, 32> digest{};
    u32 blocks = 0;
};

using PackProgress = std::function<bool(u64 done, u64 total)>;

PackStatus Compress(const std::string& source, const std::string& destination,
                    const PackOptions& options, const PackProgress& progress, PackResult* result);

PackStatus VerifyCompressed(const std::string& path, const PackResult* expected,
                            const PackProgress& progress);

PackStatus EstimateCompressed(const std::string& source, const PackOptions& options, u32 stride,
                              u64* estimated_bytes);

}
