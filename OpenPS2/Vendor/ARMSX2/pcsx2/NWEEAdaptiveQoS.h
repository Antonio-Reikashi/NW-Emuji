// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/Pcsx2Defs.h"

#if defined(__APPLE__) && defined(NW_APPLE_EE_ADAPTIVE_QOS) && NW_APPLE_EE_ADAPTIVE_QOS
#include <atomic>
#include <pthread.h>
#include <pthread/qos.h>
#include "common/Console.h"
#include "common/HostSys.h"

namespace NWEEAdaptiveQoS
{
	inline thread_local u64 t_wait_ticks = 0;
	inline std::atomic<int> g_efficiency{0};

	struct State
	{
		u64 last = 0, total = 0, wait = 0;
		u32 frames = 0, late = 0, hold = 0;
		bool efficiency = false;
		u64 switches = 0;
	};

	inline State& Get()
	{
		static State s;
		return s;
	}

	inline u64 Now() { return GetCPUTicks(); }
	inline void AddWait(u64 ticks) { t_wait_ticks += ticks; }

	inline void OnFrame(bool late)
	{
		State& s = Get();
		const u64 now = Now();
		if (!s.last)
		{
			s.last = now;
			t_wait_ticks = 0;
			return;
		}
		s.total += now - s.last;
		s.last = now;
		s.wait += t_wait_ticks;
		t_wait_ticks = 0;
		s.late += late ? 1u : 0u;
		if (++s.frames < 30)
			return;
		const double slack = s.total ? static_cast<double>(s.wait) / static_cast<double>(s.total) : 0.0;
		bool want = s.efficiency;
		if (s.hold)
			--s.hold;
		else if (!s.efficiency && slack >= 0.25)
			want = true;
		else if (s.efficiency && s.late >= 3 && slack < 0.10)
			want = false;
		if (want != s.efficiency)
		{
			const int rc = pthread_set_qos_class_self_np(want ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INTERACTIVE, 0);
			s.efficiency = want;
			g_efficiency.store(want ? 1 : 0, std::memory_order_relaxed);
			s.hold = want ? 2u : 8u;
			++s.switches;
			Console.WriteLn("@@NW_EE_QOS@@ mode=%s slack=%.3f late=%u switches=%llu rc=%d", want ? "efficiency" : "performance",
				slack, s.late, static_cast<unsigned long long>(s.switches), rc);
		}
		s.frames = 0;
		s.late = 0;
		s.total = 0;
		s.wait = 0;
	}

	inline bool InEfficiency() { return g_efficiency.load(std::memory_order_relaxed) != 0; }

	struct ScopedWait
	{
		u64 begin = Now();
		~ScopedWait() { AddWait(Now() - begin); }
	};
}
#define NW_EE_QOS_FRAME(late) NWEEAdaptiveQoS::OnFrame(late)
#define NW_EE_QOS_WAIT() NWEEAdaptiveQoS::ScopedWait nw_ee_qos_wait_
#define NW_EE_QOS_IN_EFFICIENCY() NWEEAdaptiveQoS::InEfficiency()
#else
#define NW_EE_QOS_FRAME(late) ((void)0)
#define NW_EE_QOS_WAIT() ((void)0)
#define NW_EE_QOS_IN_EFFICIENCY() false
#endif
