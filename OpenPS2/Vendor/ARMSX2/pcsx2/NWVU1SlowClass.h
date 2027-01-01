// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_SLOW_CLASS_STATS
#define NW_NOJIT_VU1_SLOW_CLASS_STATS 0
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
#include <array>
#include <atomic>
#include <cstdint>
namespace NWVU1SlowClass {
enum : unsigned { Total, Ineligible, AnySub, AnyE255, SubOnly, Other, OpBase, LegacyOnlyTotal = OpBase + 32, Count };
inline std::atomic<unsigned long long> counters[Count]{};
inline void Add(unsigned i) { counters[i].store(counters[i].load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }
using Sample = std::array<unsigned long long, Count>;
inline Sample Read() { Sample s{}; for (unsigned i = 0; i < Count; ++i) s[i] = counters[i].load(std::memory_order_relaxed); return s; }
inline void Classify(bool legacyOnly, bool eligible, unsigned op, unsigned mask, const std::uint32_t* a, const std::uint32_t* b, bool bcast, const std::uint32_t* acc)
{
    Add(Total); Add(OpBase + (op & 31u)); if (legacyOnly) Add(LegacyOnlyTotal);
    if (!eligible) { Add(Ineligible); return; }
    bool sub = false, e255 = false;
    const auto look = [&](std::uint32_t w) {
        const std::uint32_t e = (w >> 23) & 0xffu;
        if (e == 0 && (w & 0x7fffffu)) sub = true;
        if (e == 0xffu) e255 = true;
    };
    for (unsigned lane = 0; lane < 4; ++lane) {
        if (!(mask & (8u >> lane))) continue;
        look(a[lane]); look(bcast ? b[0] : b[lane]);
        if (acc) look(acc[lane]);
    }
    if (sub) Add(AnySub);
    if (e255) Add(AnyE255);
    if (sub && !e255) Add(SubOnly);
    if (!sub && !e255) Add(Other);
}
}
#endif
