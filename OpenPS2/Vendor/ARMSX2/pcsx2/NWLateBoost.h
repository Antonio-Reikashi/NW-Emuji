// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/Pcsx2Defs.h"

#if defined(__APPLE__) && defined(NW_APPLE_LATE_BOOST) && NW_APPLE_LATE_BOOST
#include <atomic>
#include <pthread.h>
#include <pthread/qos.h>
#include "common/Console.h"
#include "NWDiagLog.h"

namespace NWLateBoost
{
	inline std::atomic<pthread_t> g_vu1{nullptr};
	inline std::atomic<u64> g_on{0}, g_count{0};

	inline void RegisterVU1() { g_vu1.store(pthread_self(), std::memory_order_release); }

	struct State
	{
		u32 window = 0, lateInWindow = 0;
		u32 sinceBoost = 0, lastLate = 0;
		bool boosted = false;
		pthread_override_t vu1Override = nullptr;
		u64 boosts = 0;
	};
	inline State& Get() { static State s; return s; }

	inline void OnFrame(bool late)
	{
		State& s = Get();
		++s.window; ++s.sinceBoost; ++s.lastLate;
		if (late) { ++s.lateInWindow; s.lastLate = 0; }
		if (!s.boosted)
		{
			if (s.window >= 15)
			{
				if (s.lateInWindow >= 2)
				{
					pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
					if (const pthread_t vu1 = g_vu1.load(std::memory_order_acquire))
						s.vu1Override = pthread_override_qos_class_start_np(vu1, QOS_CLASS_USER_INTERACTIVE, 0);
					s.boosted = true; s.sinceBoost = 0; ++s.boosts;
					g_on.store(1, std::memory_order_relaxed); g_count.store(s.boosts, std::memory_order_relaxed);
					NW_DIAG_LINE("@@NW_LATE_BOOST@@ on late=%u/15 boosts=%llu", s.lateInWindow, static_cast<unsigned long long>(s.boosts));
				}
				s.window = 0; s.lateInWindow = 0;
			}
		}
		else if (s.sinceBoost >= 300 && s.lastLate >= 180)
		{
			if (s.vu1Override) { pthread_override_qos_class_end_np(s.vu1Override); s.vu1Override = nullptr; }
#if defined(NW_APPLE_CORE_QOS_USER_INITIATED) && NW_APPLE_CORE_QOS_USER_INITIATED
			pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
			s.boosted = false; s.window = 0; s.lateInWindow = 0;
			g_on.store(0, std::memory_order_relaxed);
			NW_DIAG_LINE("@@NW_LATE_BOOST@@ off");
		}
	}
}
#define NW_LATE_BOOST_FRAME(late) NWLateBoost::OnFrame(late)
#define NW_LATE_BOOST_REGISTER_VU1() NWLateBoost::RegisterVU1()
#else
#define NW_LATE_BOOST_FRAME(late) ((void)0)
#define NW_LATE_BOOST_REGISTER_VU1() ((void)0)
#endif
