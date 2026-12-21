// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>

namespace NWSpinStats
{
	enum Site : unsigned
	{
		WorkSemaWork,
		WorkSemaEmpty,
		UserSemaSpin,
		VuRingSpace,
		GsRingSpin,
		XgkickFlag,
		ShortSpinAll,
		KernelWait,
		GsXgkickWait,
		GsEventWait,
		Count
	};

#if defined(NW_SPIN_STATS) && NW_SPIN_STATS
	extern std::atomic<uint64_t> g_ns[Count];
	extern std::atomic<uint64_t> g_n[Count];
	inline void Add(Site site, uint64_t ns)
	{
		g_ns[site].fetch_add(ns, std::memory_order_relaxed);
		g_n[site].fetch_add(1, std::memory_order_relaxed);
	}

	constexpr unsigned SleepSlots = 32;
	struct SleepSlot
	{
		char name[32];
		std::atomic<uint64_t> n;
		std::atomic<uint64_t> ticks;
	};
	extern SleepSlot g_sleep[SleepSlots];
	extern std::atomic<unsigned> g_sleep_used;
	void AddSleep(uint64_t ticks);
#else
	inline void Add(Site, uint64_t) {}
	inline void AddSleep(uint64_t) {}
#endif
}
