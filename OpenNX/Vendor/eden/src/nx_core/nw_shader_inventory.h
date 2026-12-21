// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace NX::ShaderInventory {
using Bytes = std::span<const uint8_t>;

using ShaderId = std::array<uint8_t, 20>;

struct Summary {
    uint32_t compute{}, graphics{}, ray_tracing{};
    std::vector<ShaderId> ids;
};

template <typename T>
inline T Read(Bytes bytes, size_t at) {
    T value{};
    if (at <= bytes.size() && sizeof(T) <= bytes.size() - at) {
        std::memcpy(&value, bytes.data() + at, sizeof(T));
    }
    return value;
}

inline bool Match(Bytes bytes, size_t at, std::string_view text) {
    return at <= bytes.size() && text.size() <= bytes.size() - at &&
           std::memcmp(bytes.data() + at, text.data(), text.size()) == 0;
}

inline std::optional<Summary> Inspect(Bytes data) {
    if (data.size() < 90 || !Match(data, 0, "HCACEPIP") || Read<uint32_t>(data, 8) != 29 ||
        !Match(data, data.size() - 8, "KRAM-FOE")) {
        return {};
    }
    const size_t toc = Read<uint64_t>(data, 33);
    if (toc < 49 || toc > data.size() - 41 || !Match(data, toc, "2RATSCOT") ||
        data[toc + 8] != 1 || std::memcmp(data.data() + 17, data.data() + toc + 9, 16)) {
        return {};
    }
    const size_t count = Read<uint32_t>(data, toc + 29);
    const size_t end = data.size() - 8;
    size_t pos = toc + 33;
    if (!count || count > (end - pos) / 114) {
        return {};
    }
    Summary result{};
    for (size_t i = 0; i < count; ++i) {
        if (pos > end || end - pos < 114) return {};
        const auto offset = Read<uint64_t>(data, pos + 4);
        const auto length = Read<uint64_t>(data, pos + 12);
        const auto hashes = Read<uint32_t>(data, pos + 72);
        if (!hashes || hashes > 16 || Read<uint32_t>(data, pos) != Read<uint32_t>(data, pos + 68) ||
            offset < 49 || offset > toc || length < 24 || length > toc - offset ||
            end - pos < 94u + 20u * hashes) return {};
        switch (Read<uint32_t>(data, offset)) {
        case 0:
            if (hashes != 1 || length != 24 ||
                std::memcmp(data.data() + offset + 4, data.data() + pos + 76, 20)) return {};
            if (result.ids.size() < 4096) {
                result.ids.push_back(Read<ShaderId>(data, offset + 4));
            }
            ++result.compute;
            break;
        case 1: ++result.graphics; break;
        case 2: ++result.ray_tracing; break;
        default: return {};
        }
        pos += 94 + hashes * 20;
    }
    if (pos != end) return {};
    return result;
}

template <class Reader>
std::optional<Summary> Scan(size_t length, Reader read) {
    constexpr size_t footer_size = 221;
    if (length < footer_size) return {};
    std::vector<uint8_t> footer(footer_size);
    if (!read(length - footer_size, footer) || footer[16] != 0 ||
        Read<uint32_t>(footer, 17) != 0x5a6f12e1 || Read<uint32_t>(footer, 21) != 11) return {};
    const auto index_at = Read<uint64_t>(footer, 25);
    const auto index_size = Read<uint64_t>(footer, 33);
    if (!index_size || index_size > 4 * 1024 * 1024 || index_at > length - footer_size ||
        index_size > length - footer_size - index_at) return {};
    std::vector<uint8_t> index(index_size);
    if (!read(index_at, index)) return {};
    const auto mount = Read<uint32_t>(index, 0);
    if (!mount || mount > 1024 || index.size() < mount + 100u) return {};
    const size_t base = 4 + mount + 12;
    if (Read<uint32_t>(index, base) != 1 || Read<uint32_t>(index, base + 40) != 1) return {};
    const auto dir_at = Read<uint64_t>(index, base + 44);
    const auto dir_size = Read<uint64_t>(index, base + 52);
    const size_t entries = base + 84;
    const auto entry_size = Read<uint32_t>(index, base + 80);
    if (entries > index.size() || entry_size > index.size() - entries ||
        !dir_size || dir_size > 4 * 1024 * 1024 || dir_at > length - footer_size ||
        dir_size > length - footer_size - dir_at) return {};
    std::vector<uint8_t> directory(dir_size);
    if (!read(dir_at, directory)) return {};
    const std::string_view names(reinterpret_cast<const char*>(directory.data()), directory.size());
    constexpr std::string_view suffix{".stable.upipelinecache"};
    const auto match = names.find(suffix);
    if (match == names.npos) return {};
    const auto terminator = match + suffix.size();
    if (directory.size() - terminator < 5 || directory[terminator]) return {};
    const size_t offset = Read<uint32_t>(directory, terminator + 1);
    if (offset > entry_size || entry_size - offset < 12 ||
        Read<uint32_t>(index, entries + offset) != 0xe0000000) return {};
    const size_t start = Read<uint32_t>(index, entries + offset + 4);
    const size_t size = Read<uint32_t>(index, entries + offset + 8);
    if (size < 90 || size > 8 * 1024 * 1024 || start > index_at ||
        index_at - start < 53 || size > index_at - start - 53) return {};
    std::vector<uint8_t> record(53 + size);
    if (!read(start, record) || Read<uint64_t>(record, 8) != size ||
        Read<uint64_t>(record, 16) != size || Read<uint32_t>(record, 24) || record[48])
        return {};
    return Inspect(Bytes{record}.subspan(53));
}
}
