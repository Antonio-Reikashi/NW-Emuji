// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/code_cache.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <tuple>

#if defined(__APPLE__)
#    include <mach/mach.h>
#    include <mach/vm_map.h>
#elif defined(__linux__)
#    include <sys/syscall.h>
#endif

#include "common/assert.h"
#include "dynarmic/common/atomic.h"

namespace Dynarmic::Backend::Interp {

namespace {

constexpr std::size_t segment_count = 8;
constexpr std::size_t max_chunk_size = 64 * 1024;
constexpr std::size_t max_block_room = 256 * 1024;
constexpr std::size_t initial_table_capacity = std::size_t(1) << 16;
constexpr u64 empty_key = ~u64(0);
constexpr u64 guest_page_bits = 12;

std::size_t RoundUp(std::size_t x, std::size_t a) {
    return (x + a - 1) & ~(a - 1);
}

u64 Hash(u64 x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    return x;
}

u8* MapAnonymous(std::size_t size) {
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? nullptr : static_cast<u8*>(p);
}

u8* MapShareable(std::size_t size, int* fd) {
    *fd = -1;
#if defined(__APPLE__)
    return MapAnonymous(size);
#elif defined(__linux__) && defined(SYS_memfd_create)
    const int f = static_cast<int>(syscall(SYS_memfd_create, "interp-constants", 1u ));
    if (f < 0) {
        return nullptr;
    }
    if (ftruncate(f, static_cast<off_t>(size)) != 0) {
        close(f);
        return nullptr;
    }
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
    if (p == MAP_FAILED) {
        close(f);
        return nullptr;
    }
    *fd = f;
    return static_cast<u8*>(p);
#else
    (void)size;
    return nullptr;
#endif
}

bool MapView(u8* at, u8* source, std::size_t size, int fd) {
#if defined(__APPLE__)
    (void)fd;
    vm_address_t address = reinterpret_cast<vm_address_t>(at);
    vm_prot_t cur = VM_PROT_NONE;
    vm_prot_t max = VM_PROT_NONE;
    const kern_return_t kr = vm_remap(mach_task_self(), &address, size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
                                      reinterpret_cast<vm_address_t>(source), FALSE, &cur, &max, VM_INHERIT_NONE);
    return kr == KERN_SUCCESS && address == reinterpret_cast<vm_address_t>(at)
        && (cur & (VM_PROT_READ | VM_PROT_WRITE)) == (VM_PROT_READ | VM_PROT_WRITE);
#elif defined(__linux__)
    (void)source;
    if (fd < 0) {
        return false;
    }
    void* p = mmap(at, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    return p == at;
#else
    (void)at, (void)source, (void)size, (void)fd;
    return false;
#endif
}

void ReleasePages(u8* p, std::size_t size, bool shared) {
    if (size == 0) {
        return;
    }
#if defined(__APPLE__)
    (void)shared;
    madvise(p, size, MADV_FREE_REUSABLE);
#elif defined(__linux__)
    madvise(p, size, shared ? MADV_REMOVE : MADV_DONTNEED);
#else
    (void)shared;
    madvise(p, size, MADV_DONTNEED);
#endif
}

void ReusePages(u8* p, std::size_t size) {
#if defined(__APPLE__)
    if (size != 0) {
        madvise(p, size, MADV_FREE_REUSE);
    }
#else
    (void)p, (void)size;
#endif
}

auto LoweringKey(const A64::UserConfig& conf, std::size_t frame) {
    return std::make_tuple(
        conf.page_table, conf.fastmem_pointer, conf.optimizations, conf.unsafe_optimizations,
        conf.page_table_address_space_bits, conf.page_table_pointer_mask, conf.page_table_log2_stride,
        conf.page_table_marked_bit, conf.page_table_sign_extension, conf.cntfrq_el0, conf.ctr_el0, conf.dczid_el0,
        conf.fastmem_address_space_bits, conf.code_cache_size, conf.detect_misaligned_access_via_page_table,
        conf.hook_data_cache_operations, conf.hook_isb, conf.hook_hint_instructions, conf.silently_mirror_page_table,
        conf.absolute_offset_page_table, conf.only_detect_misalignment_via_page_table_on_page_boundary,
        conf.recompile_on_fastmem_failure, conf.silently_mirror_fastmem, conf.fastmem_exclusive_access,
        conf.recompile_on_exclusive_fastmem_failure, conf.define_unpredictable_behaviour, conf.wall_clock_cntpct,
        conf.check_halt_on_memory_access, conf.enable_cycle_counting, conf.page_table_exclusive_access,
        conf.native_copy_loops, conf.native_float_loops, conf.fused_pairs, conf.paced_counter_sleeps, frame);
}
using Key = decltype(LoweringKey(std::declval<const A64::UserConfig&>(), 0));

struct Registry {
    std::mutex mutex;
    std::vector<std::pair<Key, std::weak_ptr<CodeCache>>> caches;
};

Registry& GetRegistry() {
    static Registry registry;
    return registry;
}

}

std::shared_ptr<CodeCache> CodeCache::Acquire(const A64::UserConfig& conf, std::size_t state_and_temps_size) {
    const std::size_t capacity = std::max<std::size_t>(conf.code_cache_size, 1024 * 1024);
    const bool share = conf.share_interpreter_code_cache && (conf.page_table != nullptr || conf.fastmem_pointer.has_value());
    if (!share) {
        return std::make_shared<CodeCache>(state_and_temps_size, capacity, false);
    }
    const Key key = LoweringKey(conf, state_and_temps_size);
    Registry& registry = GetRegistry();
    std::lock_guard lock{registry.mutex};
    std::erase_if(registry.caches, [](const auto& e) { return e.second.expired(); });
    for (const auto& [k, weak] : registry.caches) {
        if (k == key) {
            if (auto cache = weak.lock()) {
                return cache;
            }
        }
    }
    auto cache = std::make_shared<CodeCache>(state_and_temps_size, capacity, true);
    if (cache->Shared()) {
        registry.caches.emplace_back(key, cache);
    }
    return cache;
}

CodeCache::Table::Table(std::size_t capacity_)
        : mask{capacity_ - 1}, entries{std::make_unique<Entry[]>(capacity_)} {
    for (std::size_t i = 0; i < capacity_; i++) {
        entries[i].key.store(empty_key, std::memory_order_relaxed);
        entries[i].block.store(nullptr, std::memory_order_relaxed);
    }
}

CodeCache::CodeCache(std::size_t frame_size_, std::size_t capacity_, bool shareable_)
        : capacity{capacity_}, shareable{shareable_} {
    page_size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    frame_size = RoundUp(frame_size_, page_size);

    const std::size_t constants_total = capacity / 5;
    segment_constant_size = RoundUp(constants_total / segment_count, page_size);
    segment_block_size = RoundUp((capacity - constants_total) / segment_count, page_size);
    constants_size = segment_constant_size * segment_count;
    blocks_size = segment_block_size * segment_count;
    ASSERT(frame_size + constants_size < (std::size_t(1) << 31));

    blocks_base = MapAnonymous(blocks_size);
    ASSERT(blocks_base != nullptr);
    if (shareable) {
        constants_base = MapShareable(constants_size, &constants_fd);
        shareable = constants_base != nullptr;
    }
    if (!shareable) {
        private_frame = MapAnonymous(frame_size + constants_size);
        ASSERT(private_frame != nullptr);
        constants_base = private_frame + frame_size;
    }

    segments.resize(segment_count);
    current_table = std::make_unique<Table>(initial_table_capacity);
    table.store(current_table.get(), std::memory_order_release);
    history[0].count = 0;

    std::lock_guard lock{mutex};
    OpenSegment();
}

CodeCache::~CodeCache() {
    ASSERT(participants.empty());
    munmap(blocks_base, blocks_size);
    if (private_frame) {
        munmap(private_frame, frame_size + constants_size);
    } else {
        munmap(constants_base, constants_size);
    }
    if (constants_fd >= 0) {
        close(constants_fd);
    }
}

u8* CodeCache::MapFrame() {
    std::lock_guard lock{mutex};
    if (!shareable) {
        ASSERT_MSG(!frame_mapped, "an unshared code cache serves one engine");
        frame_mapped = true;
        return private_frame;
    }
    u8* const base = MapAnonymous(frame_size + constants_size);
    ASSERT(base != nullptr);
    const bool ok = MapView(base + frame_size, constants_base, constants_size, constants_fd);
    ASSERT_MSG(ok, "cannot map the interpreter constants");
    return base;
}

void CodeCache::UnmapFrame(u8* frame) {
    if (frame != private_frame) {
        munmap(frame, frame_size + constants_size);
    }
}

void CodeCache::Register(Participant& p) {
    std::lock_guard lock{mutex};
    p.epoch = epoch.load(std::memory_order_relaxed);
    p.word.store(p.epoch << 1, std::memory_order_relaxed);
    participants.push_back(&p);
}

void CodeCache::Unregister(Participant& p) {
    std::lock_guard lock{mutex};
    std::erase(participants, &p);
    TryReclaim();
}

bool CodeCache::Online(Participant& p) {
    u64 g = epoch.load(std::memory_order_seq_cst);
    while (true) {
        p.word.store(g << 1 | 1, std::memory_order_seq_cst);
        const u64 again = epoch.load(std::memory_order_seq_cst);
        if (again == g) {
            break;
        }
        g = again;
    }
    const bool changed = g != p.epoch;
    p.epoch = g;
    return changed;
}

void CodeCache::Offline(Participant& p) {
    p.word.store(p.epoch << 1, std::memory_order_release);
}

Block* CodeCache::Lookup(u64 location) const {
    const Table* const t = table.load(std::memory_order_acquire);
    std::size_t i = Hash(location) & t->mask;
    while (true) {
        const u64 k = t->entries[i].key.load(std::memory_order_acquire);
        if (k == location) {
            return t->entries[i].block.load(std::memory_order_acquire);
        }
        if (k == empty_key) {
            return nullptr;
        }
        i = (i + 1) & t->mask;
    }
}

void CodeCache::TableInsert(u64 location, Block* block) {
    Table* t = current_table.get();
    if ((t->used + 1) * 2 > t->mask + 1) {
        RehashTable(t->live * 4 > t->mask + 1 ? (t->mask + 1) * 2 : t->mask + 1);
        t = current_table.get();
    }
    std::size_t i = Hash(location) & t->mask;
    while (true) {
        const u64 k = t->entries[i].key.load(std::memory_order_relaxed);
        if (k == location) {
            if (!t->entries[i].block.load(std::memory_order_relaxed)) {
                t->live++;
            }
            t->entries[i].block.store(block, std::memory_order_release);
            return;
        }
        if (k == empty_key) {
            t->entries[i].block.store(block, std::memory_order_relaxed);
            t->entries[i].key.store(location, std::memory_order_release);
            t->used++;
            t->live++;
            return;
        }
        i = (i + 1) & t->mask;
    }
}

void CodeCache::TableRemove(u64 location, Block* block) {
    Table* const t = current_table.get();
    std::size_t i = Hash(location) & t->mask;
    while (true) {
        const u64 k = t->entries[i].key.load(std::memory_order_relaxed);
        if (k == location) {
            if (t->entries[i].block.load(std::memory_order_relaxed) == block) {
                t->entries[i].block.store(nullptr, std::memory_order_release);
                t->live--;
            }
            return;
        }
        if (k == empty_key) {
            return;
        }
        i = (i + 1) & t->mask;
    }
}

void CodeCache::RehashTable(std::size_t new_capacity) {
    auto next = std::make_unique<Table>(new_capacity);
    const Table& old = *current_table;
    for (std::size_t i = 0; i <= old.mask; i++) {
        Block* const b = old.entries[i].block.load(std::memory_order_relaxed);
        if (!b) {
            continue;
        }
        const u64 location = old.entries[i].key.load(std::memory_order_relaxed);
        std::size_t j = Hash(location) & next->mask;
        while (next->entries[j].key.load(std::memory_order_relaxed) != empty_key) {
            j = (j + 1) & next->mask;
        }
        next->entries[j].block.store(b, std::memory_order_relaxed);
        next->entries[j].key.store(location, std::memory_order_relaxed);
        next->used++;
        next->live++;
    }
    table.store(next.get(), std::memory_order_release);
    const u64 tag = epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
    retired_tables.emplace_back(tag, std::move(current_table));
    current_table = std::move(next);
}

void CodeCache::IndexRanges(Block* block, const std::pair<u64, u64>* ranges, std::size_t n) {
    for (std::size_t r = 0; r < n; r++) {
        const auto [start, end] = ranges[r];
        if (end <= start) {
            continue;
        }
        for (u64 page = start >> guest_page_bits; page <= (end - 1) >> guest_page_bits; page++) {
            pages[page].push_back(PageRef{block, start, end});
        }
    }
}

void CodeCache::UnindexBlock(const Segment& seg, const BlockRecord& rec) {
    for (u32 r = rec.first_range; r < rec.first_range + rec.num_ranges; r++) {
        const auto [start, end] = seg.ranges[r];
        if (end <= start) {
            continue;
        }
        for (u64 page = start >> guest_page_bits; page <= (end - 1) >> guest_page_bits; page++) {
            const auto it = pages.find(page);
            if (it == pages.end()) {
                continue;
            }
            std::erase_if(it->second, [&](const PageRef& ref) { return ref.block == rec.block; });
            if (it->second.empty()) {
                pages.erase(it);
            }
        }
    }
}

void CodeCache::InvalidateBlock(Block* block) {
    if (!block->valid) {
        return;
    }
    __atomic_store_n(&block->valid, false, __ATOMIC_RELAXED);
    TableRemove(block->location.Value(), block);
    stats.invalidated_blocks.fetch_add(1, std::memory_order_relaxed);
}

void CodeCache::UnlinkInvalid() {
    for (Segment& seg : segments) {
        if (seg.state != SegmentState::Live) {
            continue;
        }
        for (LinkData* link : seg.links) {
            const Block* const target = reinterpret_cast<const Block*>(__atomic_load_n(&link->target, __ATOMIC_RELAXED));
            if (target && !target->valid) {
                __atomic_store_n(&link->target, u64(0), __ATOMIC_RELAXED);
            }
        }
    }
}

void CodeCache::UnlinkInto(const u8* begin, const u8* end) {
    const u64 lo = reinterpret_cast<u64>(begin);
    const u64 hi = reinterpret_cast<u64>(end);
    for (Segment& seg : segments) {
        if (seg.state != SegmentState::Live) {
            continue;
        }
        for (LinkData* link : seg.links) {
            const u64 target = __atomic_load_n(&link->target, __ATOMIC_RELAXED);
            if (target >= lo && target < hi) {
                __atomic_store_n(&link->target, u64(0), __ATOMIC_RELAXED);
            }
        }
    }
}

void CodeCache::ReleaseSegmentMemory(std::size_t index) {
    Segment& seg = segments[index];
    ReleasePages(SegmentBlocks(index), RoundUp(seg.blocks_used, page_size), false);
    ReleasePages(SegmentConstants(index), RoundUp(seg.constants_used, page_size), shareable);
}

void CodeCache::ReuseSegmentMemory(std::size_t index) {
    ReusePages(SegmentBlocks(index), segment_block_size);
    ReusePages(SegmentConstants(index), segment_constant_size);
}

void CodeCache::TrackFootprint() {
    std::size_t bytes = 0;
    for (const Segment& seg : segments) {
        if (seg.state != SegmentState::Free) {
            bytes += RoundUp(seg.blocks_used, page_size) + RoundUp(seg.constants_used, page_size);
        }
    }
    stats.live_bytes.store(bytes, std::memory_order_relaxed);
    if (bytes > stats.peak_bytes.load(std::memory_order_relaxed)) {
        stats.peak_bytes.store(bytes, std::memory_order_relaxed);
    }
}

bool CodeCache::LaggingParticipants(u64 target, bool request) {
    bool lagging = false;
    for (Participant* p : participants) {
        const u64 w = p->word.load(std::memory_order_acquire);
        if ((w & 1) && (w >> 1) < target) {
            lagging = true;
            if (request) {
                RequestHalt(p->state, quiesce_request);
            }
        }
    }
    return lagging;
}

void CodeCache::TryReclaim() {
    u64 oldest = ~u64(0);
    for (Participant* p : participants) {
        const u64 w = p->word.load(std::memory_order_acquire);
        if (w & 1) {
            oldest = std::min(oldest, w >> 1);
        }
    }
    for (std::size_t i = 0; i < segments.size(); i++) {
        Segment& seg = segments[i];
        if (seg.state != SegmentState::Retired || seg.retire_epoch > oldest) {
            continue;
        }
        ReleaseSegmentMemory(i);
        seg.state = SegmentState::Free;
        seg.generation++;
        seg.constants_used = 0;
        seg.blocks_used = 0;
        stats.segments_freed.fetch_add(1, std::memory_order_relaxed);
        TrackFootprint();
    }
    std::erase_if(retired_tables, [&](const auto& e) { return e.first <= oldest; });
}

void CodeCache::RetireSegment(std::size_t index) {
    Segment& seg = segments[index];
    for (const BlockRecord& rec : seg.blocks) {
        InvalidateBlock(rec.block);
        UnindexBlock(seg, rec);
    }
    UnlinkInto(SegmentBlocks(index), SegmentBlocks(index) + seg.blocks_used);
    seg.links.clear();
    seg.links.shrink_to_fit();
    seg.blocks.clear();
    seg.blocks.shrink_to_fit();
    seg.ranges.clear();
    seg.ranges.shrink_to_fit();
    seg.state = SegmentState::Retired;
    seg.retire_epoch = epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
    stats.segments_retired.fetch_add(1, std::memory_order_relaxed);
}

bool CodeCache::OpenSegment() {
    TryReclaim();
    std::size_t pick = ~std::size_t(0);
    for (std::size_t i = 0; i < segments.size(); i++) {
        if (segments[i].state == SegmentState::Free) {
            pick = i;
            break;
        }
    }
    if (pick == ~std::size_t(0)) {
        return false;
    }
    Segment& seg = segments[pick];
    ReuseSegmentMemory(pick);
    seg.state = SegmentState::Live;
    seg.order = next_order++;
    active = pick;

    const bool any_free = std::any_of(segments.begin(), segments.end(), [](const Segment& s) { return s.state == SegmentState::Free; });
    const bool any_retired = std::any_of(segments.begin(), segments.end(), [](const Segment& s) { return s.state == SegmentState::Retired; });
    if (!any_free && !any_retired) {
        std::size_t oldest = ~std::size_t(0);
        for (std::size_t i = 0; i < segments.size(); i++) {
            if (i != active && segments[i].state == SegmentState::Live && (oldest == ~std::size_t(0) || segments[i].order < segments[oldest].order)) {
                oldest = i;
            }
        }
        if (oldest != ~std::size_t(0)) {
            RetireSegment(oldest);
        }
    }
    return true;
}

bool CodeCache::Reserve(Participant& p, ConstantChunk& chunk, std::size_t size) {
    ASSERT(size <= segment_constant_size);
    bool waited = false;
    std::unique_lock lock{mutex};
    while (true) {
        if (chunk.segment < segments.size()) {
            const Segment& seg = segments[chunk.segment];
            if (seg.generation == chunk.generation && seg.state == SegmentState::Live && chunk.end - chunk.cursor >= size) {
                return waited;
            }
        }
        if (active < segments.size()) {
            Segment& seg = segments[active];
            const std::size_t room = segment_constant_size - seg.constants_used;
            const std::size_t want = std::max(size, std::min(max_chunk_size, segment_constant_size / 8));
            const std::size_t block_room = std::min(max_block_room, segment_block_size / 8);
            if (seg.state == SegmentState::Live && room >= size && segment_block_size - seg.blocks_used >= block_room) {
                const std::size_t take = std::min(want, room);
                const u32 start = static_cast<u32>(active * segment_constant_size + seg.constants_used);
                chunk = ConstantChunk{static_cast<u32>(active), seg.generation, start, static_cast<u32>(start + take)};
                seg.constants_used += static_cast<u32>(take);
                TrackFootprint();
                return waited;
            }
        }
        if (OpenSegment()) {
            continue;
        }

        stats.waits.fetch_add(1, std::memory_order_relaxed);
        u64 target = ~u64(0);
        for (const Segment& seg : segments) {
            if (seg.state == SegmentState::Retired) {
                target = std::min(target, seg.retire_epoch);
            }
        }
        if (target == ~u64(0)) {
            std::size_t oldest = ~std::size_t(0);
            for (std::size_t i = 0; i < segments.size(); i++) {
                if (segments[i].state == SegmentState::Live && (oldest == ~std::size_t(0) || segments[i].order < segments[oldest].order)) {
                    oldest = i;
                }
            }
            ASSERT(oldest != ~std::size_t(0));
            if (oldest == active) {
                active = ~std::size_t(0);
            }
            RetireSegment(oldest);
            continue;
        }
        LaggingParticipants(target, true);
        lock.unlock();
        Quiesce(p);
        waited = true;
        std::this_thread::yield();
        lock.lock();
    }
}

bool CodeCache::InvalidatedSince(u64 count, const std::pair<u64, u64>* ranges, std::size_t n) const {
    const u64 now = invalidations.load(std::memory_order_relaxed);
    if (now - count > history_size) {
        return true;
    }
    for (u64 c = count + 1; c <= now; c++) {
        const Invalidation& inv = history[c % history_size];
        if (inv.all) {
            return true;
        }
        for (const auto& [lo, hi] : inv.ranges) {
            for (std::size_t r = 0; r < n; r++) {
                if (ranges[r].first <= hi && lo < ranges[r].second) {
                    return true;
                }
            }
        }
    }
    return false;
}

Block* CodeCache::Publish(const Prepared& pb, const ConstantChunk& chunk, u64 invalidation_count, bool* mine) {
    *mine = false;
    std::lock_guard lock{mutex};
    if (invalidations.load(std::memory_order_relaxed) != invalidation_count
        && InvalidatedSince(invalidation_count, pb.ranges, pb.num_ranges)) {
        stats.retranslated.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    if (chunk.segment >= segments.size()) {
        return nullptr;
    }
    Segment& seg = segments[chunk.segment];
    if (seg.generation != chunk.generation || seg.state != SegmentState::Live) {
        return nullptr;
    }
    if (Block* const existing = Lookup(pb.location.Value())) {
        stats.duplicates.fetch_add(1, std::memory_order_relaxed);
        return existing;
    }
    const std::size_t size = offsetof(Block, ops) + pb.ops_bytes;
    const std::size_t at = RoundUp(seg.blocks_used, 64);
    if (at + size > segment_block_size) {
        return nullptr;
    }
    seg.blocks_used = at + size;

    Block* const b = reinterpret_cast<Block*>(SegmentBlocks(chunk.segment) + at);
    b->location = pb.location;
    b->num_ops = static_cast<u32>(pb.num_ops);
    b->counts = pb.counts;
    b->valid = true;
    std::memcpy(b->ops, pb.ops, pb.ops_bytes);

    for (std::size_t i = 0; i < pb.num_link_ops; i++) {
        seg.links.push_back(reinterpret_cast<LinkData*>(reinterpret_cast<u8*>(b->ops) + pb.link_ops[i]));
    }
    seg.blocks.push_back(BlockRecord{b, static_cast<u32>(seg.ranges.size()), static_cast<u32>(pb.num_ranges)});
    seg.ranges.insert(seg.ranges.end(), pb.ranges, pb.ranges + pb.num_ranges);
    IndexRanges(b, pb.ranges, pb.num_ranges);
    TableInsert(pb.location.Value(), b);
    TrackFootprint();
    stats.published.fetch_add(1, std::memory_order_relaxed);
    *mine = true;
    return b;
}

void CodeCache::Link(LinkData* link, Block* target) {
    std::lock_guard lock{mutex};
    if (target->valid && __atomic_load_n(&link->target, __ATOMIC_RELAXED) == 0) {
        __atomic_store_n(&link->target, reinterpret_cast<u64>(target), __ATOMIC_RELEASE);
    }
}

void CodeCache::InvalidateRanges(const boost::icl::interval_set<u64>& ranges) {
    if (ranges.empty()) {
        return;
    }
    std::lock_guard lock{mutex};
    bool any = false;
    for (const auto& interval : ranges) {
        const u64 lo = boost::icl::first(interval);
        const u64 hi = boost::icl::last(interval);
        const auto visit = [&](std::vector<PageRef>& refs) {
            for (const PageRef& ref : refs) {
                if (ref.block->valid && ref.start <= hi && lo < ref.end) {
                    InvalidateBlock(ref.block);
                    any = true;
                }
            }
        };
        const u64 first_page = lo >> guest_page_bits;
        const u64 last_page = hi >> guest_page_bits;
        if (last_page - first_page >= pages.size()) {
            for (auto& [page, refs] : pages) {
                if (page >= first_page && page <= last_page) {
                    visit(refs);
                }
            }
        } else {
            for (u64 page = first_page; page <= last_page; page++) {
                if (const auto it = pages.find(page); it != pages.end()) {
                    visit(it->second);
                }
            }
        }
    }
    if (any) {
        UnlinkInvalid();
    }
    const u64 count = invalidations.load(std::memory_order_relaxed) + 1;
    Invalidation& inv = history[count % history_size];
    inv.count = count;
    inv.all = false;
    inv.ranges.clear();
    for (const auto& interval : ranges) {
        inv.ranges.emplace_back(boost::icl::first(interval), boost::icl::last(interval));
    }
    invalidations.store(count, std::memory_order_release);
}

void CodeCache::InvalidateAll() {
    std::lock_guard lock{mutex};
    for (Segment& seg : segments) {
        if (seg.state != SegmentState::Live) {
            continue;
        }
        for (const BlockRecord& rec : seg.blocks) {
            InvalidateBlock(rec.block);
        }
        for (LinkData* link : seg.links) {
            __atomic_store_n(&link->target, u64(0), __ATOMIC_RELAXED);
        }
    }
    const u64 count = invalidations.load(std::memory_order_relaxed) + 1;
    Invalidation& inv = history[count % history_size];
    inv.count = count;
    inv.all = true;
    inv.ranges.clear();
    invalidations.store(count, std::memory_order_release);
}

}
