// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>

#ifndef NW_NOJIT_VU1_BORROW_METADATA
#define NW_NOJIT_VU1_BORROW_METADATA 0
#endif
#ifndef NW_NOJIT_VU1_BORROW_RAW_STORAGE
#define NW_NOJIT_VU1_BORROW_RAW_STORAGE 0
#endif
#if NW_NOJIT_VU1_BORROW_RAW_STORAGE
#if !NW_NOJIT_VU1_BORROW_METADATA
#error "Raw metadata storage requires metadata borrowing"
#endif
#include "NWVU1LazyTrivialStorage.h"
#endif
#if NW_NOJIT_VU1_BORROW_METADATA
#if !defined(NW_NOJIT_VU1_OWNED_CONTEXT) || !NW_NOJIT_VU1_OWNED_CONTEXT || !defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) || !NW_NOJIT_VU1_REGISTER_METADATA_CACHE
#error "Metadata borrowing requires owned context and register metadata cache"
#endif
#endif

namespace NWVU1MetadataBorrow {
template<class Cache>
class Domain final {
public:
    using Entry = typename Cache::Entry;
    using Record = std::remove_cvref_t<decltype(Entry::upper)>;
    explicit Domain(Cache& cache) : cache_(cache) {}
    Domain(const Domain&) = delete;
    Domain& operator=(const Domain&) = delete;

    class Boundary final {
    public:
        explicit Boundary(Domain& domain) : domain_(domain), previous_(domain.depth_) {
            domain_.depth_ = previous_ == std::numeric_limits<unsigned>::max()
                ? previous_ : previous_ + 1;
        }
        ~Boundary() { domain_.depth_ = previous_; }
        Boundary(const Boundary&) = delete;
        Boundary& operator=(const Boundary&) = delete;
    private:
        Domain& domain_;
        unsigned previous_;
    };

    struct View final {
        const Record* upper = nullptr;
        const Record* lower = nullptr;
        explicit operator bool() const { return upper && lower; }
    };

    class Pair final {
    public:
        Pair(Domain& domain, std::uint32_t pc, std::uint32_t lower, std::uint32_t upper)
            : shared_(domain.depth_ == 1) {
            if (shared_) {
                entry_ = &domain.cache_.BeginPair(pc, lower, upper);
            } else {
                local_.emplace();
                entry_ = &*local_;
                entry_->pc = pc;
                entry_->lower_word = lower;
                entry_->upper_word = upper;
            }
        }
        Pair(const Pair&) = delete;
        Pair& operator=(const Pair&) = delete;
        Entry& entry() { return *entry_; }
        const Entry& entry() const { return *entry_; }
        bool uses_shared_cache() const { return shared_; }

#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
        const typename Cache::ConflictPlan* TryConflictPlan(bool tracing, bool test_hooks) {
            if (!shared_ || tracing || test_hooks) return nullptr;
            return Cache::TryConflictPlan(*entry_);
        }
#endif

        View TryBorrow(bool nop_dispatch_enabled, bool tracing, bool test_hooks) {
#if NW_NOJIT_VU1_BORROW_METADATA
            if (!shared_ || tracing || test_hooks) return {};
            const bool canonical_upper = nop_dispatch_enabled &&
                (entry_->upper_word & 0x7ffu) == 0x2ffu;
            const bool canonical_lower = (entry_->upper_word & 0x80000000u) != 0;
            if (!canonical_upper && !Cache::HasUpperMetadata(*entry_)) return {};
            if (!canonical_lower && !Cache::HasLowerMetadata(*entry_)) return {};
            const Record* upper = &entry_->upper;
            const Record* lower = &entry_->lower;
            if (canonical_upper) { upper_zero_.emplace(); upper = &*upper_zero_; }
            if (canonical_lower) { lower_zero_.emplace(); lower = &*lower_zero_; }
            return {upper, lower};
#else
            (void)nop_dispatch_enabled; (void)tracing; (void)test_hooks;
            return {};
#endif
        }
    private:
#if NW_NOJIT_VU1_BORROW_RAW_STORAGE
        NWVU1LazyTrivialStorage::RawStorage<Entry> local_;
        NWVU1LazyTrivialStorage::RawStorage<Record> upper_zero_, lower_zero_;
#else
        std::optional<Entry> local_;
        std::optional<Record> upper_zero_, lower_zero_;
#endif
        Entry* entry_ = nullptr;
        bool shared_ = false;
    };

    unsigned boundary_depth_for_test() const { return depth_; }
private:
    Cache& cache_;
    unsigned depth_ = 0;
};
}
