// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/OS/libs/coreinit/coreinit_Thread.h"
#include "Cafe/OS/libs/coreinit/coreinit_Time.h"
#include "Cafe/HW/Espresso/PPCState.h"
#include "Cafe/HW/Latte/Core/Latte.h"
#include "states.h"
#include "state_file.h"
#include "wiiu_core.h"
#include "host.h"
#include "nw_idle.h"

namespace coreinit
{
	extern std::atomic<bool> g_nwCapture;
	extern std::atomic<bool> g_nwHoldEvents;
	bool __OSStatesHostInfo(OSThread_t* thread, bool& started, bool& atBase, uint32& callbackDepth, bool& parkCompleted);
	std::vector<OSThread_t*> __OSStatesActiveThreads();
	bool IPCStates_Idle(std::string* why);
	void _OSAlarmThread(PPCInterpreter_t* hCPU);
	void __IPCDriverThreadFunc(PPCInterpreter_t* hCPU);
	void __OSTerminatorThreadFunc(PPCInterpreter_t* hCPU);
}
void _coreinitCallbackThread(PPCInterpreter_t* hCPU);
namespace GX2
{
	void __GX2CallbackThread(PPCInterpreter_t* hCPU);
}
namespace snd_core
{
	void AXIst_ThreadEntry(PPCInterpreter_t* hCPU);
}
namespace proc_ui
{
	bool ProcUIStates_CoreThreadIdle(OSThread_t* thread, HLECALL fn);
}
namespace H264
{
	size_t H264States_OpenSessions();
}
namespace TCL
{
	extern std::atomic<uint32> tclRingBufferA_readIndex;
	extern std::atomic<uint32> tclRingBufferA_writeIndex;
}
const char* PPCInterpreter_getHLEName(HLEIDX funcIndex);
bool Latte_GetStopSignal();

std::atomic<bool> g_nwGpuHold{false};
void NWHost_WakePauseGate();

namespace
{
	std::mutex s_gpuMutex;
	std::condition_variable s_gpuCond;
	std::atomic<bool> s_gpuParked{false};

	using Clock = std::chrono::steady_clock;

	const char* const kReissue[] = {
		"coreinit.OSWaitEvent", "coreinit.OSWaitEventWithTimeout", "coreinit.OSSleepThread", "coreinit.OSLockMutex",
		"coreinit.OSWaitSemaphore", "coreinit.OSWaitCond", "coreinit.OSReceiveMessage", "coreinit.OSSendMessage",
		"coreinit.OSJamMessage", "coreinit.OSJoinThread", "coreinit.OSSleepTicks", "coreinit.OSFastMutex_Lock",
		"coreinit.OSFastCond_Wait", "coreinit.OSGetAlarmFromQueue", "gx2.GX2WaitForVsync", "gx2.GX2WaitForFlip",
		"gx2.GX2WaitTimeStamp"};

	bool IsReissue(const char* name)
	{
		for (const char* n : kReissue)
			if (strcmp(n, name) == 0)
				return true;
		return false;
	}

	bool IsRetry(const char* name)
	{
		static const char* const names[] = {"coreinit.OSAcquireSpinLock", "coreinit.OSTryAcquireSpinLockWithTimeout",
			"coreinit.OSUninterruptibleSpinLock_Acquire", "coreinit.OSUninterruptibleSpinLock_TryAcquireWithTimeout"};
		for (const char* n : names)
			if (strcmp(n, name) == 0)
				return true;
		return false;
	}

	bool IsRestartableEntry(HLECALL fn)
	{
		static const HLECALL entries[] = {coreinit::_OSAlarmThread, coreinit::__IPCDriverThreadFunc, _coreinitCallbackThread,
			coreinit::__OSTerminatorThreadFunc, GX2::__GX2CallbackThread, snd_core::AXIst_ThreadEntry};
		for (HLECALL e : entries)
			if (e == fn)
				return true;
		return false;
	}

	bool StubAt(uint32 pc, uint32& id)
	{
		if (pc == 0 || !memory_isAddressRangeAccessible(pc, 4))
			return false;
		uint32 op = memory_readU32(pc);
		if ((op >> 26) != 1)
			return false;
		id = op & 0xFFFF;
		return true;
	}

	struct Census
	{
		uint32 kinds[7]{};
		std::string dirty;
	};

	bool AllThreadsParked(Census& c)
	{
		bool ok = true;
		for (OSThread_t* t : coreinit::__OSStatesActiveThreads())
		{
			std::string desc;
			nwstates::ThreadKind k = nwstates::ClassifyThread(t, &desc);
			c.kinds[(int)k]++;
			if (k == nwstates::ThreadKind::Busy)
			{
				ok = false;
				if (c.dirty.size() < 400)
					c.dirty += (c.dirty.empty() ? "" : "; ") + desc;
			}
		}
		return ok;
	}

	bool GpuIdle()
	{
		return TCL::tclRingBufferA_readIndex.load() == TCL::tclRingBufferA_writeIndex.load();
	}

	bool s_frozen = false;
}

void NWStates_GpuParkWhileHeld()
{
	std::unique_lock l(s_gpuMutex);
	s_gpuParked = true;
	s_gpuCond.notify_all();
	while (g_nwGpuHold.load() && !Latte_GetStopSignal())
		s_gpuCond.wait_for(l, std::chrono::milliseconds(2));
	s_gpuParked = false;
}

namespace nwstates
{
	ThreadKind ClassifyThread(OSThread_t* t, std::string* desc)
	{
		bool started = false, atBase = false, completed = false;
		uint32 depth = 0;
		ThreadKind k = ThreadKind::Busy;
		const char* name = "";
		uint32 pc = t->context.srr0;
		if (!coreinit::__OSStatesHostInfo(t, started, atBase, depth, completed))
			k = ThreadKind::Busy;
		else if (!started)
			k = ThreadKind::NotStarted;
		else if (atBase)
			k = t->state == OSThread_t::THREAD_STATE::STATE_RUNNING ? ThreadKind::Busy : ThreadKind::AtSafepoint;
		else if (t->state == OSThread_t::THREAD_STATE::STATE_MORIBUND)
			k = ThreadKind::Exited;
		else if (completed && depth == 0 && t->state == OSThread_t::THREAD_STATE::STATE_READY)
		{
			uint32 id;
			if (StubAt(pc, id))
			{
				name = PPCInterpreter_getHLEName(id);
				if (strcmp(name, "coreinit.OSYieldThread") == 0 || strcmp(name, "coreinit.OSSuspendThread") == 0)
					k = ThreadKind::Completed;
				else if (IsRetry(name))
					k = ThreadKind::InWait;
			}
		}
		else if (t->state == OSThread_t::THREAD_STATE::STATE_WAITING && depth == 0)
		{
			uint32 id;
			if (StubAt(pc, id))
			{
				name = PPCInterpreter_getHLEName(id);
				if (IsReissue(name))
					k = ThreadKind::InWait;
				else if (IsRestartableEntry(PPCInterpreter_getHLECall(id)) || proc_ui::ProcUIStates_CoreThreadIdle(t, PPCInterpreter_getHLECall(id)))
					k = ThreadKind::InServiceLoop;
			}
		}
		else
		{
			uint32 id;
			if (StubAt(pc, id))
				name = PPCInterpreter_getHLEName(id);
		}
		if (desc && k == ThreadKind::Busy)
		{
			const char* tn = t->threadName ? t->threadName.GetPtr() : "";
			*desc = fmt::format("{:08x} '{}' state {} susp {} pc {:08x} {} depth {} started {} base {}", MEMPTR<OSThread_t>(t).GetMPTR(), tn,
				(int)t->state.value(), (sint32)t->suspendCounter, pc, name, depth, started, atBase);
		}
		return k;
	}

	int Quiesce(uint32 timeoutMs, std::string& why, QuiesceStats& stats)
	{
		auto start = Clock::now();
		auto deadline = start + std::chrono::milliseconds(timeoutMs);
		stats = {};
		coreinit::g_nwCapture = true;
		NWHost_WakePauseGate();
		std::string lastWhy;
		while (true)
		{
			Census c;
			__OSLockScheduler();
			bool threads = AllThreadsParked(c);
			__OSUnlockScheduler();
			std::string ipcWhy;
			bool ipc = coreinit::IPCStates_Idle(&ipcWhy);
			bool gpu = GpuIdle();
			bool video = H264::H264States_OpenSessions() != 0;
			if (threads && ipc && gpu && !video)
			{
				coreinit::g_nwHoldEvents = true;
				{
					std::lock_guard l(s_gpuMutex);
					g_nwGpuHold = true;
				}
				g_nwGpuWork.Notify();
				auto settle = Clock::now() + std::chrono::milliseconds(25);
				while (Clock::now() < settle)
				{
					bool parked = s_gpuParked.load();
					Census c2;
					__OSLockScheduler();
					bool threads2 = AllThreadsParked(c2);
					__OSUnlockScheduler();
					if (parked && threads2 && coreinit::IPCStates_Idle(nullptr) && GpuIdle())
					{
						s_frozen = true;
						stats.freezeUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
						for (int i = 0; i < 7; i++)
							stats.kinds[i] = c2.kinds[i];
						return 0;
					}
					std::this_thread::sleep_for(std::chrono::microseconds(100));
				}
				stats.settleRetries++;
				g_nwGpuHold = false;
				s_gpuCond.notify_all();
				coreinit::g_nwHoldEvents = false;
				g_nwCpuWork.Notify();
			}
			lastWhy = video ? "video decoder open" : !threads ? "threads: " + c.dirty : !ipc ? "ipc: " + ipcWhy : !gpu ? "gpu busy" : "settle";
			if (Clock::now() > deadline)
				break;
			std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
		Resume();
		why = lastWhy;
		return 1;
	}

	void Resume()
	{
		s_frozen = false;
		{
			std::lock_guard l(s_gpuMutex);
			g_nwGpuHold = false;
		}
		s_gpuCond.notify_all();
		coreinit::g_nwHoldEvents = false;
		coreinit::g_nwCapture = false;
		g_nwCpuWork.Notify();
		g_nwGpuWork.Notify();
	}

	bool IsFrozen()
	{
		return s_frozen;
	}
}

bool g_nwSaveStates = false;


namespace nwstates
{
	int CompareStates(const std::string& a, const std::string& b, std::string& report)
	{
		StateReader ra, rb;
		StateHeader ha, hb;
		if (ra.Open(a, ha) != OpenResult::Ok || rb.Open(b, hb) != OpenResult::Ok)
			return report = "cannot open", -1;
		int differing = 0;
		std::vector<uint8> ba(1 << 16), bb(1 << 16);
		for (uint32 s = 0; s < std::max(ha.sectionCount, hb.sectionCount); s++)
		{
			uint32 ta = 0, tb = 0;
			if (!ra.NextSection(ta) || !rb.NextSection(tb) || ta != tb)
				return report += " section list differs", -1;
			char name[5] = {(char)ta, (char)(ta >> 8), (char)(ta >> 16), (char)(ta >> 24), 0};
			uint64 sa = ra.SectionSize(), sb = rb.SectionSize();
			uint64 pos = 0, first = UINT64_MAX, diffBytes = 0;
			uint64 n = std::min(sa, sb);
			while (pos < n)
			{
				size_t k = (size_t)std::min<uint64>(ba.size(), n - pos);
				if (!ra.Read(ba.data(), k) || !rb.Read(bb.data(), k))
					return report += " read error", -1;
				if (memcmp(ba.data(), bb.data(), k) != 0)
					for (size_t i = 0; i < k; i++)
						if (ba[i] != bb[i])
						{
							if (first == UINT64_MAX)
								first = pos + i;
							if (diffBytes < 8)
								report += fmt::format(" [{}+{}: {:02x}->{:02x}]", name, pos + i, ba[i], bb[i]);
							diffBytes++;
						}
				pos += k;
			}
			ra.EndSection();
			rb.EndSection();
			bool same = sa == sb && diffBytes == 0;
			report += fmt::format("{}{} {}", report.empty() ? "" : ", ", name,
				same ? "IDENTICAL" : fmt::format("DIFFERS (sizes {} / {}, {} bytes differ, first at {})", sa, sb, diffBytes, first));
			if (!same && strcmp(name, "META") != 0)
				differing++;
		}
		return differing;
	}
}


