// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if defined(NW_IOS_GS_PIPELINE_WARMUP) && NW_IOS_GS_PIPELINE_WARMUP
#include "common/Pcsx2Types.h"
#include <atomic>
namespace NWGSPipelineWarmup
{
	enum Counter { Misses, CompileTicks, Hits, WarmupTicks, Built, Count };
#if defined(NW_DEVICE_WAIT_STATS) && NW_DEVICE_WAIT_STATS
	inline std::atomic<u64> counters[Count]{};
	inline std::atomic<u64> max_miss_ticks{0};
	inline void Add(Counter counter, u64 value)
	{
		counters[counter].fetch_add(value, std::memory_order_relaxed);
	}
	inline void Miss(u64 ticks)
	{
		u64 prev = max_miss_ticks.load(std::memory_order_relaxed);
		while (ticks > prev && !max_miss_ticks.compare_exchange_weak(prev, ticks, std::memory_order_relaxed))
			;
	}
#else
	inline void Add(Counter, u64) {}
	inline void Miss(u64) {}
#endif

	inline std::atomic<bool> preparing{false};
	inline std::atomic<bool> skip{false};
	inline std::atomic<u32> prepared{0};
	inline std::atomic<u32> prepare_total{0};
	inline std::atomic<bool> picture_shown{false};
}
#endif
