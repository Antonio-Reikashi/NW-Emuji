// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "group.h"
#include "translator.h"

#include <atomic>
#include <array>
#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nwvk {

struct Device;

struct Digest {
    std::array<uint8_t, 32> bytes{};
    static Digest Of(const void* data, size_t bytes);
    bool operator==(const Digest&) const = default;
};

struct Program {
    Digest key;
    std::span<const uint8_t> bytes;
    std::shared_ptr<const std::vector<uint8_t>> storage;

    static std::shared_ptr<const Program> Pack(const Digest& key, const Function& fn, const Text& text, Place place);
    Place At() const;
    bool Unpack(Function& fn, Text& text) const;
};

class ProgramStore {
public:
    void Load(const void* data, size_t size);
    std::shared_ptr<const Program> Find(const Digest& key) const;
    std::vector<std::shared_ptr<const Program>> Group(uint32_t group) const;
    void Keep(const std::shared_ptr<const Program>& program);
    void Merge(const ProgramStore& other);
    VkResult Save(const VkPipelineCacheHeaderVersionOne& header, size_t* size, void* data) const;

private:
    struct Hash {
        size_t operator()(const Digest& d) const noexcept {
            size_t h;
            std::memcpy(&h, d.bytes.data(), sizeof(h));
            return h;
        }
    };
    void Insert(std::shared_ptr<const Program> program);

    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<const Program>> programs_;
    std::unordered_map<Digest, size_t, Hash> index_;
    size_t bytes_ = 0;
};

struct BinaryStore;

struct PipelineCache {
    Device* device = nullptr;
    ProgramStore programs;
    std::shared_ptr<BinaryStore> binary;
    std::atomic_uint64_t renderHits{}, computeHits{};

    void Load(id<MTLDevice> gpu, const VkPipelineCacheHeaderVersionOne& header, const void* data, size_t size);
    void Merge(const PipelineCache& other);
    VkResult Save(const VkPipelineCacheHeaderVersionOne& header, size_t* size, void* data) const;
    NSArray<id<MTLBinaryArchive>>* Readers() const;
    void Record(MTLRenderPipelineDescriptor* desc);
    void Record(MTLComputePipelineDescriptor* desc);
};

class PipelineUse {
public:
    PipelineUse(PipelineCache* cache, uint32_t count);
    ~PipelineUse();
    PipelineUse(const PipelineUse&) = delete;
    PipelineUse& operator=(const PipelineUse&) = delete;

private:
    BinaryStore* store;
    bool previous;
};

}
