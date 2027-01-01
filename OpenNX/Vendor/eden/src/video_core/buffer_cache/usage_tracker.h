// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/alignment.h"
#include "common/common_types.h"

namespace VideoCommon {

class UsageTracker {
    // PAGE_SHIFT is a macro on FreeBSD
    static constexpr size_t BUFFER_BYTES_PER_BITSHIFT = 6;
    static constexpr size_t BUFFER_PAGE_SHIFT = 6 + BUFFER_BYTES_PER_BITSHIFT;
    static constexpr size_t BUFFER_PAGE_BYTES = 1 << BUFFER_PAGE_SHIFT;
public:
    explicit UsageTracker(size_t size) {
        const size_t num_pages = (size >> BUFFER_PAGE_SHIFT) + 1;
        pages.resize(num_pages, 0ULL);
    }

    void Reset() noexcept {
        std::ranges::fill(pages, 0ULL);
    }

    void Track(u64 offset, u64 size) noexcept {
        ForEachPage(offset, size, [this](size_t page, u64 mask) {
            pages[page] |= mask;
            return false;
        });
    }

    [[nodiscard]] bool IsUsed(u64 offset, u64 size) const noexcept {
        return ForEachPage(offset, size,
                           [this](size_t page, u64 mask) { return (pages[page] & mask) != 0; });
    }

private:
    template <typename Func>
    bool ForEachPage(u64 offset, u64 size, Func&& func) const noexcept {
        if (size == 0) {
            return false;
        }
        static constexpr u64 LAST_BIT = 63;
        const u64 first = offset >> BUFFER_BYTES_PER_BITSHIFT;
        const u64 last = (offset + size - 1) >> BUFFER_BYTES_PER_BITSHIFT;
        const u64 last_page = (std::min<u64>)(last >> 6, pages.size() - 1);
        for (u64 page = first >> 6; page <= last_page; ++page) {
            const u64 low = page == first >> 6 ? first & LAST_BIT : 0;
            const u64 high = page == last >> 6 ? last & LAST_BIT : LAST_BIT;
            const u64 mask = (~u64{0} << low) & (~u64{0} >> (LAST_BIT - high));
            if (func(page, mask)) {
                return true;
            }
        }
        return false;
    }

private:
    std::vector<u64> pages;
};

} // namespace VideoCommon
