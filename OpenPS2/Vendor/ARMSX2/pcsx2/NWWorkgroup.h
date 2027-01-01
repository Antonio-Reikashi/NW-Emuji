// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/Pcsx2Defs.h"

#if defined(__APPLE__) && defined(NW_APPLE_WORKGROUP) && NW_APPLE_WORKGROUP
#include <AudioToolbox/AudioWorkInterval.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <os/workgroup.h>
#include <atomic>
#include <pthread.h>
#include "common/Console.h"
#include "Host.h"

namespace NWWorkgroup
{
	inline bool Enabled()
	{
		static const bool enabled = Host::GetBaseBoolSettingValue("EmuCore", "NWWorkgroupJoin", false);
		return enabled;
	}
	inline os_workgroup_interval_t Get()
	{
		static os_workgroup_interval_t wg = [] {
			os_workgroup_interval_t created = nullptr;
			if (__builtin_available(iOS 14.0, macOS 11.0, *))
				created = AudioWorkIntervalCreate("NW-Emuji EE+VU1", OS_CLOCK_MACH_ABSOLUTE_TIME, nullptr);
			return created;
		}();
		return wg;
	}
	inline std::atomic<bool>& EEJoined() { static std::atomic<bool> joined{false}; return joined; }
	inline int MakeRealtime()
	{
		mach_timebase_info_data_t tb{};
		mach_timebase_info(&tb);
		const auto abs = [&](double ms) { return static_cast<uint32_t>(ms * 1e6 * tb.denom / tb.numer); };
		thread_time_constraint_policy_data_t policy{};
		policy.period = abs(16.67);
		policy.computation = abs(12.0);
		policy.constraint = abs(16.67);
		policy.preemptible = 1;
		return thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
			reinterpret_cast<thread_policy_t>(&policy), THREAD_TIME_CONSTRAINT_POLICY_COUNT);
	}
	inline void JoinCurrent(const char* role, bool ee)
	{
		static thread_local bool tried = false;
		if (tried || !Enabled())
			return;
		tried = true;
		os_workgroup_interval_t wg = Get();
		int rc = -1, rt = -1;
		if (wg)
		{
			rt = MakeRealtime();
			static thread_local os_workgroup_join_token_s token;
			rc = os_workgroup_join(wg, &token);
			if (ee && rc == 0)
				EEJoined().store(true, std::memory_order_release);
		}
		Console.WriteLn("@@NW_WORKGROUP@@ joined=%s rc=%d realtime=%d available=%d", role, rc, rt, wg ? 1 : 0);
	}
	inline void OnFrame(u64 frame_ns)
	{
		if (!Enabled())
			return;
		JoinCurrent("ee", true);
		os_workgroup_interval_t wg = Get();
		if (!wg || !EEJoined().load(std::memory_order_acquire))
			return;
		static bool started = false;
		static mach_timebase_info_data_t tb = [] { mach_timebase_info_data_t t{}; mach_timebase_info(&t); return t; }();
		if (started)
			(void)os_workgroup_interval_finish(wg, nullptr);
		const u64 now = mach_absolute_time();
		const u64 period = tb.numer ? frame_ns * tb.denom / tb.numer : frame_ns;
		started = os_workgroup_interval_start(wg, now, now + period, nullptr) == 0;
	}
}
#define NW_WORKGROUP_FRAME(frame_ns) NWWorkgroup::OnFrame(frame_ns)
#define NW_WORKGROUP_JOIN(role) NWWorkgroup::JoinCurrent(role, false)
#else
#define NW_WORKGROUP_FRAME(frame_ns) ((void)0)
#define NW_WORKGROUP_JOIN(role) ((void)0)
#endif
