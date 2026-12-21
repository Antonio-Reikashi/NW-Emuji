// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <map>
#include <set>
#include "nx_core/nw_shader_inventory.h"

namespace NX::ShaderInventory {

inline std::atomic<bool> reserve_compute{false};

struct IoSummary {
    size_t libraries{}, shaders{}, matched{}, groups{}, compressed{};
    uint64_t stored_bytes{};
};

namespace detail {
using ChunkId = std::array<uint8_t, 12>;
using ChunkMap = std::map<ChunkId, uint64_t>;

inline uint64_t BigEndian(Bytes b) {
    uint64_t result{};
    for (auto v : b) result = (result << 8) | v;
    return result;
}

inline bool ReadLibrary(Bytes data, const ChunkMap& chunks, const std::set<ShaderId>& required,
                        std::set<ShaderId>& matched, std::set<ChunkId>& seen, IoSummary& out) {
    if (Read<uint32_t>(data, 0) != 1) return false;
    size_t cursor = 4;
    auto array = [&](size_t stride, Bytes& range) {
        if (cursor > data.size() || data.size() - cursor < 4) return false;
        const size_t count = Read<uint32_t>(data, cursor);
        cursor += 4;
        if (count > (data.size() - cursor) / stride) return false;
        range = data.subspan(cursor, count * stride);
        cursor += range.size();
        return true;
    };
    Bytes maps, hashes, ids, entries, shaders, groups, indices;
    if (!array(20, maps) || !array(20, hashes) || !array(12, ids) || !array(8, entries) ||
        !array(8, shaders) || !array(16, groups) || !array(4, indices) || cursor != data.size() ||
        ids.size()/12 != groups.size()/16 || hashes.size()/20 != shaders.size()/8 ||
        maps.size()/20 != entries.size()/8) return false;
    ++out.libraries;
    out.shaders += shaders.size()/8;
    for (size_t i = 0; i < shaders.size()/8; ++i) {
        const auto entry = Read<uint64_t>(shaders, i*8);
        if ((entry & 15) != 5) continue;
        const auto hash = Read<ShaderId>(hashes, i*20);
        if (!required.contains(hash) || matched.contains(hash)) continue;
        const size_t group = (entry >> 4) & 0x3fffffff;
        if (group >= groups.size()/16) return false;
        const auto id = Read<ChunkId>(ids, group*12);
        const size_t base = group*16;
        const size_t start = Read<uint32_t>(groups, base);
        const size_t count = Read<uint32_t>(groups, base+4);
        const size_t raw = Read<uint32_t>(groups, base+8);
        const size_t stored = Read<uint32_t>(groups, base+12);
        const auto found = chunks.find(id);
        if (found == chunks.end() || found->second != stored || !stored || stored > raw ||
            (entry >> 34) >= raw || start > indices.size()/4 || !count ||
            count > indices.size()/4 - start || count > 1024) return false;
        bool included = false;
        for (size_t j = 0; j < count; ++j) {
            if (Read<uint32_t>(indices, (start+j)*4) == i) {
                included = true;
                break;
            }
        }
        if (!included) return false;
        matched.insert(hash);
        if (seen.insert(id).second) {
            out.stored_bytes += stored;
            out.compressed += stored < raw;
        }
    }
    return true;
}
}

template <class Reader>
std::optional<IoSummary> MatchLibraries(const Summary& pso, size_t toc_size, size_t data_size,
                                       Reader read) {
    if (pso.ids.empty() || toc_size < 144) return {};
    std::vector<uint8_t> header(144);
    if (!read(false, 0, header) || !Match(header, 0, "-==--==--==--==-") || header[16] != 8 ||
        Read<uint32_t>(header, 20) != 144 || Read<uint32_t>(header, 32) != 12 ||
        Read<uint32_t>(header, 52) != 1 || (header[80] & 2)) return {};
    const size_t n = Read<uint32_t>(header,24);
    const size_t blocks = Read<uint32_t>(header,28);
    const size_t block_size = Read<uint32_t>(header,44);
    const size_t seeds = Read<uint32_t>(header,84);
    const size_t overflow = Read<uint32_t>(header,96);
    if (!n || n > 180000 || seeds > n || overflow > n || !blocks || !block_size ||
        block_size > 1024*1024) return {};
    const size_t base = header.size() + 22*n + 4*(seeds+overflow);
    if (base > toc_size || blocks > (toc_size - base)/12) return {};
    std::vector<uint8_t> table(22*n);
    if (!read(false, header.size(), table)) return {};
    detail::ChunkMap chunks;
    std::vector<std::pair<uint64_t,uint64_t>> libraries;
    for (size_t i = 0; i < n; ++i) {
        const auto id = Read<detail::ChunkId>(table, i*12);
        if (id.back() != 8 && id.back() != 9) continue;
        const auto pos = n*12 + i*10;
        const auto len = detail::BigEndian(Bytes{table}.subspan(pos+5,5));
        if (id.back() == 9) {
            chunks.emplace(id, len);
        } else {
            if (libraries.size() >= 8) return {};
            libraries.emplace_back(detail::BigEndian(Bytes{table}.subspan(pos,5)),len);
        }
    }
    IoSummary out{};
    std::set<ShaderId> required(pso.ids.begin(), pso.ids.end()), matched;
    std::set<detail::ChunkId> seen;
    size_t budget = 8*1024*1024;
    for (auto [off,len] : libraries) {
        if (!len || len > budget || off % block_size) return {};
        const auto first = off / block_size;
        const auto count = (len + block_size - 1)/block_size;
        if (first >= blocks || count > blocks-first || count > 1024) return {};
        budget -= len;
        std::vector<uint8_t> records(count*12), data;
        if (!read(false, base+12*first, records)) return {};
        data.reserve(len);
        for (size_t i = 0; i < count; ++i) {
            const size_t pos = 12*i;
            const auto offset = Read<uint64_t>(records,pos) & 0xffffffffffULL;
            const auto size = Read<uint32_t>(records,pos+5) & 0xffffffu;
            const auto decoded = Read<uint32_t>(records,pos+8) & 0xffffffu;
            if (records[pos+11] || size != decoded || !size || size > block_size ||
                offset > data_size || size > data_size-offset ||
                (i+1<count && size!=block_size)) return {};
            std::vector<uint8_t> bytes(std::min<size_t>(size,len-data.size()));
            if (!read(true, offset, bytes)) return {};
            data.insert(data.end(), bytes.begin(), bytes.end());
        }
        if (data.size()!=len || !detail::ReadLibrary(data, chunks, required, matched, seen, out))
            return {};
    }
    if (!out.libraries) return {};
    out.matched = matched.size();
    out.groups = seen.size();
    return out;
}
}
