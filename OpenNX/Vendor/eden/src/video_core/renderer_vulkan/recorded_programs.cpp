// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/recorded_programs.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <type_traits>

#include "common/cityhash.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/zstd_compression.h"

#ifndef NW_SHADER_TRANSLATOR
#define NW_SHADER_TRANSLATOR ""
#endif

namespace Vulkan {
namespace {

constexpr std::array<char, 8> Magic{'n', 'w', 'p', 'r', 'o', 'g', 's', '1'};
constexpr bool Enabled = sizeof(NW_SHADER_TRANSLATOR) > 1;
constexpr u32 MaxCode = 16U << 20;
constexpr u64 MaxFile = 256ULL << 20;
constexpr size_t MaxFiles = 3;

struct Head {
    std::array<char, 8> magic;
    u128 identity;
    u128 check;
    u64 bytes;
    u32 records;
    u32 codes;
};
static_assert(std::is_trivially_copyable_v<Head>);

u128 HashOf(std::span<const u8> bytes) {
    return Common::CityHash128(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

class Writer {
public:
    explicit Writer(std::vector<u8>& out_) : out{out_} {}

    void Bytes(const void* data, size_t size) {
        const auto* from = static_cast<const u8*>(data);
        out.insert(out.end(), from, from + size);
    }
    template <typename T>
    void Put(const T& value) {
        static_assert(std::is_trivially_copyable_v<T>);
        Bytes(&value, sizeof(value));
    }
    template <typename List>
    void PutList(const List& list) {
        static_assert(std::is_trivially_copyable_v<typename List::value_type>);
        Put(static_cast<u32>(list.size()));
        Bytes(list.data(), list.size() * sizeof(typename List::value_type));
    }

private:
    std::vector<u8>& out;
};

class Reader {
public:
    explicit Reader(std::span<const u8> in_) : in{in_} {}

    [[nodiscard]] bool Bytes(void* data, size_t size) {
        if (size > in.size()) {
            return false;
        }
        std::memcpy(data, in.data(), size);
        in = in.subspan(size);
        return true;
    }
    template <typename T>
    [[nodiscard]] bool Get(T& value) {
        static_assert(std::is_trivially_copyable_v<T>);
        return Bytes(&value, sizeof(value));
    }
    template <typename List>
    [[nodiscard]] bool GetList(List& list, size_t limit) {
        using Value = typename List::value_type;
        u32 size;
        if (!Get(size) || size > limit || size * sizeof(Value) > in.size()) {
            return false;
        }
        list.resize(size);
        return Bytes(list.data(), size * sizeof(Value));
    }
    [[nodiscard]] std::optional<std::span<const u8>> Take(size_t size) {
        if (size > in.size()) {
            return std::nullopt;
        }
        const auto out = in.first(size);
        in = in.subspan(size);
        return out;
    }
    [[nodiscard]] bool Done() const noexcept {
        return in.empty();
    }

private:
    std::span<const u8> in;
};

using Info = Shader::Info;
static_assert(std::is_trivially_copyable_v<Shader::VaryingState> &&
              std::is_trivially_copyable_v<Shader::IR::Type>);
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif
constexpr size_t FirstEnd = offsetof(Info, legacy_stores_mapping);
constexpr size_t SecondBegin = offsetof(Info, loads_indexed_attributes);
constexpr size_t SecondEnd = offsetof(Info, constant_buffer_descriptors);
static_assert(SecondBegin - FirstEnd == sizeof(Info::legacy_stores_mapping));
static_assert(offsetof(Info, storage_buffers_descriptors) - SecondEnd ==
              sizeof(Info::constant_buffer_descriptors));
static_assert(sizeof(Info) - SecondEnd ==
              sizeof(Info::constant_buffer_descriptors) + sizeof(Info::storage_buffers_descriptors) +
                  sizeof(Info::texture_buffer_descriptors) + sizeof(Info::image_buffer_descriptors) +
                  sizeof(Info::texture_descriptors) + sizeof(Info::image_descriptors));
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
constexpr size_t MaxDescriptors = 4096;

void PutInfo(Writer& out, const Info& info) {
    const auto* plain = reinterpret_cast<const u8*>(&info);
    out.Bytes(plain, FirstEnd);
    out.Bytes(plain + SecondBegin, SecondEnd - SecondBegin);
    out.Put(static_cast<u32>(info.legacy_stores_mapping.size()));
    for (const auto& [from, to] : info.legacy_stores_mapping) {
        out.Put(from);
        out.Put(to);
    }
    out.PutList(info.constant_buffer_descriptors);
    out.PutList(info.storage_buffers_descriptors);
    out.PutList(info.texture_buffer_descriptors);
    out.PutList(info.image_buffer_descriptors);
    out.PutList(info.texture_descriptors);
    out.PutList(info.image_descriptors);
}

bool GetInfo(Reader& in, Info& info) {
    auto* plain = reinterpret_cast<u8*>(&info);
    u32 legacy;
    if (!in.Bytes(plain, FirstEnd) || !in.Bytes(plain + SecondBegin, SecondEnd - SecondBegin) ||
        !in.Get(legacy)) {
        return false;
    }
    for (u32 i = 0; i < legacy; ++i) {
        Shader::IR::Attribute from;
        Shader::IR::Attribute to;
        if (!in.Get(from) || !in.Get(to)) {
            return false;
        }
        info.legacy_stores_mapping.emplace(from, to);
    }
    return in.GetList(info.constant_buffer_descriptors, Info::MAX_CBUFS) &&
           in.GetList(info.storage_buffers_descriptors, Info::MAX_SSBOS) &&
           in.GetList(info.texture_buffer_descriptors, MaxDescriptors) &&
           in.GetList(info.image_buffer_descriptors, MaxDescriptors) &&
           in.GetList(info.texture_descriptors, MaxDescriptors) &&
           in.GetList(info.image_descriptors, MaxDescriptors);
}

struct CodeRef {
    u32 index;
    u32 words;
    u128 key;
};

}

RecordedPrograms::RecordedPrograms(std::filesystem::path filename_, std::span<const u8> identity_)
    : filename{std::move(filename_)} {
    std::vector<u8> all;
    Writer out{all};
    out.Bytes(NW_SHADER_TRANSLATOR, sizeof(NW_SHADER_TRANSLATOR));
    out.Put(sizeof(Info));
    out.Bytes(identity_.data(), identity_.size());
    identity = HashOf(all);
    if (Enabled) {
        Load();
    }
}

u128 RecordedPrograms::Key(std::span<const u8> record) {
    return HashOf(record);
}

void RecordedPrograms::Load() {
    std::ifstream file(filename, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return;
    }
    const auto size = static_cast<u64>(file.tellg());
    Head head;
    if (size < sizeof(head) || size > MaxFile) {
        return;
    }
    file.seekg(0);
    file.read(reinterpret_cast<char*>(&head), sizeof(head));
    if (!file || head.magic != Magic || head.identity != identity ||
        head.bytes != size - sizeof(head)) {
        return;
    }
    std::vector<u8> body(head.bytes);
    file.read(reinterpret_cast<char*>(body.data()), static_cast<std::streamsize>(body.size()));
    if (!file || HashOf(body) != head.check) {
        LOG_WARNING(Render_Vulkan, "Recorded programs are damaged and will be made again");
        return;
    }
    Reader in{body};
    const auto read = [&in](auto& into, u32 count, auto&& make) {
        into.reserve(count);
        for (u32 i = 0; i < count; ++i) {
            u128 key;
            u32 length;
            if (!in.Get(key) || !in.Get(length)) {
                return false;
            }
            const auto bytes = in.Take(length);
            if (!bytes) {
                return false;
            }
            into.emplace(key, make(std::vector<u8>(bytes->begin(), bytes->end())));
        }
        return true;
    };
    if (!read(codes, head.codes,
              [](std::vector<u8> bytes) {
                  return std::make_shared<const std::vector<u8>>(std::move(bytes));
              }) ||
        !read(records, head.records,
              [](std::vector<u8> bytes) { return Record{std::move(bytes)}; }) ||
        !in.Done()) {
        codes.clear();
        records.clear();
        return;
    }
    std::error_code error;
    std::filesystem::last_write_time(filename, std::filesystem::file_time_type::clock::now(), error);
}

void RecordedPrograms::RemoveOldFiles() const {
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
    std::error_code error;
    for (std::filesystem::directory_iterator it{filename.parent_path(), error}, end; !error && it != end;
         it.increment(error)) {
        const auto name = it->path().filename().string();
        if (it->path() == filename || !name.starts_with("programs-") || !name.ends_with(".bin")) {
            continue;
        }
        std::error_code unreadable;
        const auto time = it->last_write_time(unreadable);
        files.emplace_back(unreadable ? std::filesystem::file_time_type::min() : time, it->path());
    }
    std::filesystem::remove(filename.parent_path() / "programs.bin", error);
    std::ranges::sort(files, std::ranges::greater{}, [](const auto& file) { return file.first; });
    for (size_t i = MaxFiles - 1; i < files.size(); ++i) {
        std::filesystem::remove(files[i].second, error);
    }
}

std::optional<RecordedPrograms::Stages> RecordedPrograms::Find(const u128& key) const {
    const std::vector<u8>* bytes{};
    {
        std::scoped_lock lock{mutex};
        const auto it = records.find(key);
        if (it == records.end()) {
            return std::nullopt;
        }
        it->second.used = true;
        bytes = &it->second.bytes;
    }
    Stages stages;
    for (Reader in{*bytes}; !in.Done();) {
        CodeRef ref;
        Stage stage;
        if (!in.Get(ref) || ref.words == 0 || ref.words > MaxCode / sizeof(u32) ||
            !GetInfo(in, stage.info)) {
            return std::nullopt;
        }
        Packed packed;
        {
            std::scoped_lock lock{mutex};
            const auto it = codes.find(ref.key);
            if (it == codes.end()) {
                return std::nullopt;
            }
            packed = it->second;
        }
        stage.index = ref.index;
        stage.code.resize(ref.words);
        const std::span<u8> code{reinterpret_cast<u8*>(stage.code.data()),
                                 stage.code.size() * sizeof(u32)};
        if (Common::Compression::DecompressDataZSTD(*packed, code) != code.size()) {
            return std::nullopt;
        }
        stages.push_back(std::move(stage));
    }
    if (stages.empty()) {
        return std::nullopt;
    }
    return stages;
}

void RecordedPrograms::Keep(const u128& key, const Stages& stages) {
    if (!Enabled || stages.empty()) {
        return;
    }
    Record record{.bytes = {}, .used = true};
    Writer out{record.bytes};
    std::vector<std::pair<u128, Packed>> fresh;
    for (const Stage& stage : stages) {
        const std::span<const u8> code{reinterpret_cast<const u8*>(stage.code.data()),
                                       stage.code.size() * sizeof(u32)};
        if (code.empty() || code.size() > MaxCode) {
            return;
        }
        const CodeRef ref{stage.index, static_cast<u32>(stage.code.size()), HashOf(code)};
        out.Put(ref);
        PutInfo(out, stage.info);
        {
            std::scoped_lock lock{mutex};
            if (codes.contains(ref.key)) {
                continue;
            }
        }
        fresh.emplace_back(ref.key, std::make_shared<const std::vector<u8>>(
                                        Common::Compression::CompressDataZSTDDefault(
                                            code.data(), code.size())));
    }
    std::scoped_lock lock{mutex};
    for (auto& [code_key, packed] : fresh) {
        codes.emplace(code_key, std::move(packed));
    }
    changed |= records.emplace(key, std::move(record)).second;
}

void RecordedPrograms::Save() {
    std::vector<u8> body;
    Head head{.magic = Magic, .identity = identity};
    {
        std::scoped_lock lock{mutex};
        if (!changed) {
            return;
        }
        changed = false;
        std::unordered_map<u128, Packed, KeyHash> kept;
        for (const auto& [key, record] : records) {
            if (!record.used) {
                continue;
            }
            for (Reader in{record.bytes}; !in.Done();) {
                CodeRef ref;
                Info info;
                if (!in.Get(ref) || !GetInfo(in, info)) {
                    break;
                }
                kept.emplace(ref.key, codes.at(ref.key));
            }
            ++head.records;
        }
        Writer out{body};
        for (const auto& [key, packed] : kept) {
            out.Put(key);
            out.PutList(*packed);
        }
        for (const auto& [key, record] : records) {
            if (record.used) {
                out.Put(key);
                out.PutList(record.bytes);
            }
        }
        head.codes = static_cast<u32>(kept.size());
    }
    if (body.size() > MaxFile - sizeof(head)) {
        return;
    }
    head.bytes = body.size();
    head.check = HashOf(body);

    auto temporary = filename;
    temporary += ".tmp";
    std::error_code error;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(&head), sizeof(head));
        file.write(reinterpret_cast<const char*>(body.data()),
                   static_cast<std::streamsize>(body.size()));
        file.flush();
        if (!file) {
            file.close();
            std::filesystem::remove(temporary, error);
            return;
        }
    }
    std::filesystem::rename(temporary, filename, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        return;
    }
    RemoveOldFiles();
    LOG_INFO(Render_Vulkan, "Recorded programs saved: {} pipelines, {} programs, {} KB", head.records,
             head.codes, body.size() / 1024);
}

}
