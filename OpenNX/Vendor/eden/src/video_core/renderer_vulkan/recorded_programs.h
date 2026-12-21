// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"
#include "shader_recompiler/shader_info.h"

namespace Vulkan {

class RecordedPrograms {
public:
    struct Stage {
        u32 index{};
        Shader::Info info;
        std::vector<u32> code;
    };
    using Stages = std::vector<Stage>;

    struct KeyHash {
        size_t operator()(const u128& key) const noexcept {
            return static_cast<size_t>(key[0]);
        }
    };

    RecordedPrograms(std::filesystem::path filename, std::span<const u8> identity);

    [[nodiscard]] static u128 Key(std::span<const u8> record);

    [[nodiscard]] std::optional<Stages> Find(const u128& key) const;

    void Keep(const u128& key, const Stages& stages);

    void Save();

private:
    struct Record {
        std::vector<u8> bytes;
        mutable bool used{};
    };
    using Packed = std::shared_ptr<const std::vector<u8>>;

    void Load();
    void RemoveOldFiles() const;

    std::filesystem::path filename;
    u128 identity;
    mutable std::mutex mutex;
    std::unordered_map<u128, Record, KeyHash> records;
    std::unordered_map<u128, Packed, KeyHash> codes;
    bool changed{};
};

}
