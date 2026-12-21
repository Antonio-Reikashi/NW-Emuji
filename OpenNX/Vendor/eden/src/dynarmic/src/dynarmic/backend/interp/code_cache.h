// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include <boost/icl/interval_set.hpp>

#include "common/common_types.h"
#include "common/container/unordered_map.h"
#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/interface/A64/config.h"

namespace Dynarmic::Backend::Interp {

constexpr u32 quiesce_request = 0x00800000;
constexpr u32 sample_request = 0x00400000;
constexpr u32 look_request = 0x00200000;
constexpr u32 internal_requests = quiesce_request | sample_request | look_request;

class CodeCache {
public:
    static std::shared_ptr<CodeCache> Acquire(const A64::UserConfig& conf, std::size_t state_and_temps_size);

    CodeCache(std::size_t frame_size, std::size_t capacity, bool shareable);
    ~CodeCache();
    CodeCache(const CodeCache&) = delete;
    CodeCache& operator=(const CodeCache&) = delete;

    struct Participant {
        std::atomic<u64> word{0};
        u64 epoch = 0;
        State* state = nullptr;
    };

    struct ConstantChunk {
        u32 segment = ~0u;
        u64 generation = 0;
        u32 cursor = 0;
        u32 end = 0;
    };

    struct Prepared {
        IR::LocationDescriptor location{0};
        u64 counts = 0;
        const Op* ops = nullptr;
        std::size_t num_ops = 0;
        std::size_t ops_bytes = 0;
        const std::size_t* link_ops = nullptr;
        std::size_t num_link_ops = 0;
        const std::pair<u64, u64>* ranges = nullptr;
        std::size_t num_ranges = 0;
    };

    std::size_t FrameSize() const { return frame_size; }
    u8* MapFrame();
    void UnmapFrame(u8* frame);

    void Register(Participant& p);
    void Unregister(Participant& p);

    bool Online(Participant& p);
    void Offline(Participant& p);
    bool Quiesce(Participant& p) {
        const u64 g = epoch.load(std::memory_order_acquire);
        if (g == p.epoch) [[likely]] {
            return false;
        }
        p.epoch = g;
        p.word.store(g << 1 | 1, std::memory_order_release);
        return true;
    }

    Block* Lookup(u64 location) const;

    u64 InvalidationCount() const { return invalidations.load(std::memory_order_acquire); }

    bool Reserve(Participant& p, ConstantChunk& chunk, std::size_t size);

    Block* Publish(const Prepared& block, const ConstantChunk& chunk, u64 invalidation_count, bool* mine);

    void Link(LinkData* link, Block* target);

    void InvalidateRanges(const boost::icl::interval_set<u64>& ranges);
    void InvalidateAll();

    Off ConstantsBase() const { return static_cast<Off>(frame_size); }

    struct alignas(64) Stats {
        std::atomic<u64> published{0};
        std::atomic<u64> duplicates{0};
        std::atomic<u64> retranslated{0};
        std::atomic<u64> segments_retired{0};
        std::atomic<u64> segments_freed{0};
        std::atomic<u64> waits{0};
        std::atomic<u64> invalidated_blocks{0};
        std::atomic<std::size_t> live_bytes{0};
        std::atomic<std::size_t> peak_bytes{0};
    } stats;

    std::size_t SegmentCount() const { return segments.size(); }
    std::size_t SegmentBlockBytes() const { return segment_block_size; }
    std::size_t SegmentConstantBytes() const { return segment_constant_size; }
    bool Shared() const { return shareable; }

private:
    enum class SegmentState : u8 { Free, Live, Retired };
    struct BlockRecord {
        Block* block;
        u32 first_range;
        u32 num_ranges;
    };
    struct PageRef {
        Block* block;
        u64 start;
        u64 end;
    };
    struct Segment {
        SegmentState state = SegmentState::Free;
        u64 generation = 0;
        u64 order = 0;
        u64 retire_epoch = 0;
        u32 constants_used = 0;
        std::size_t blocks_used = 0;
        std::vector<LinkData*> links;
        std::vector<BlockRecord> blocks;
        std::vector<std::pair<u64, u64>> ranges;
    };

    struct Entry {
        std::atomic<u64> key;
        std::atomic<Block*> block;
    };
    struct Table {
        explicit Table(std::size_t capacity);
        std::size_t mask;
        std::size_t used = 0;
        std::size_t live = 0;
        std::unique_ptr<Entry[]> entries;
    };

    void TableInsert(u64 location, Block* block);
    void TableRemove(u64 location, Block* block);
    void RehashTable(std::size_t capacity);
    void IndexRanges(Block* block, const std::pair<u64, u64>* ranges, std::size_t n);
    void UnindexBlock(const Segment& seg, const BlockRecord& rec);
    bool InvalidatedSince(u64 count, const std::pair<u64, u64>* ranges, std::size_t n) const;
    void InvalidateBlock(Block* block);
    void UnlinkInvalid();
    void UnlinkInto(const u8* begin, const u8* end);
    bool OpenSegment();
    void RetireSegment(std::size_t index);
    void TryReclaim();
    bool LaggingParticipants(u64 target, bool request);
    u8* SegmentBlocks(std::size_t index) const { return blocks_base + index * segment_block_size; }
    u8* SegmentConstants(std::size_t index) const { return constants_base + index * segment_constant_size; }
    void ReleaseSegmentMemory(std::size_t index);
    void ReuseSegmentMemory(std::size_t index);
    void TrackFootprint();

    std::size_t frame_size;
    std::size_t capacity;
    bool shareable;
    std::size_t page_size;

    u8* blocks_base = nullptr;
    std::size_t blocks_size = 0;
    u8* constants_base = nullptr;
    std::size_t constants_size = 0;
    int constants_fd = -1;
    u8* private_frame = nullptr;
    std::size_t segment_block_size = 0;
    std::size_t segment_constant_size = 0;

    mutable std::mutex mutex;
    std::vector<Segment> segments;
    std::size_t active = ~std::size_t(0);
    u64 next_order = 0;
    std::vector<Participant*> participants;

    alignas(64) std::atomic<u64> epoch{1};
    std::atomic<Table*> table{nullptr};
    alignas(64) std::atomic<u64> invalidations{0};

    std::vector<std::pair<u64, std::unique_ptr<Table>>> retired_tables;
    std::unique_ptr<Table> current_table;

    ::Common::unordered_map<u64, std::vector<PageRef>> pages;
    static constexpr std::size_t history_size = 64;
    struct Invalidation {
        u64 count = 0;
        bool all = true;
        std::vector<std::pair<u64, u64>> ranges;
    };
    std::array<Invalidation, history_size> history{};
    bool frame_mapped = false;
};

}
