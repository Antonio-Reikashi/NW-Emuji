// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/OS/libs/coreinit/coreinit_Thread.h"
#include "Cafe/OS/libs/coreinit/coreinit_Time.h"
#include "Cafe/OS/libs/coreinit/coreinit_Alarm.h"
#include "Cafe/OS/RPL/rpl.h"
#include "Cafe/CafeSystem.h"
#include "Cafe/HW/Espresso/PPCState.h"
#include "Cafe/IOSU/iosu_ipc_common.h"
#include "Cafe/IOSU/fsa/iosu_fsa.h"
#include "Cafe/IOSU/kernel/iosu_kernel.h"
#include "states.h"
#include "state_file.h"
#include "state_parts.h"
#include "wiiu_core.h"
#include "host.h"
#include <mutex>
#include <dlfcn.h>

namespace coreinit
{
	bool __OSStatesEntryArgs(OSThread_t* thread, uint32& r3, uint32& r4, uint32& sp);
	void __OSStatesReplaceHostThread(OSThread_t* thread);
	void __OSStatesUnwait(OSThread_t* thread);
	void __OSStatesSchedulerSave(std::vector<uint32>& active, uint32 lcg[3]);
	void __OSStatesSchedulerRestore(const std::vector<uint32>& active, const uint32 lcg[3]);
	std::vector<OSThread_t*> __OSStatesActiveThreads();
	void MEMStates_Save(std::vector<uint8>& out, std::vector<VHeap::NWRange>& sysHeap);
	bool MEMStates_Restore(const std::vector<uint8>& in, const std::vector<VHeap::NWRange>& sysHeap);
	std::vector<IOSDevHandle> IPCStates_OpenHandles();
	void IPCStates_SetOpenHandles(const std::vector<IOSDevHandle>& handles);
}
const char* PPCInterpreter_getHLEName(HLEIDX funcIndex);
void coreinitAsyncCallback_StatesClear();
sint32 PPCInterpreter_getHLETable(HLECALL* out, sint32 capacity);
void PPCInterpreter_setHLETable(const HLECALL* table, const std::string* names, sint32 count);
std::vector<std::pair<std::string, HLECALL>> osLib_getFunctions();
void osLib_rebindFunctions(const std::vector<std::pair<std::string, HLECALL>>& functions);
void NWCachedInterp_ResetAll();
#ifdef NW_SIDELOAD_JIT
void PPCRecompiler_allocateRange(uint32 startAddress, uint32 size);
void PPCRecompiler_forgetAll();
std::unique_lock<std::mutex> PPCRecompiler_pause();
#endif
extern sint64 g_nwCycleAdjust;
extern bool g_nwSaveStates;
uint64 NWHost_FrameCount();

namespace nwstates
{
	namespace
	{
		void PutFsaHandles(StateWriter& w, const std::vector<iosu::fsa::FSAStateHandle>& v)
		{
			uint32 n = (uint32)v.size();
			w.Put(n);
			for (auto& h : v)
			{
				w.Put(h.index);
				w.Put(h.checkValue);
				w.Put(h.access);
				w.Put(h.dirReads);
				w.Put(h.position);
				w.PutString(h.path);
			}
		}

		bool GetFsaHandles(StateReader& r, std::vector<iosu::fsa::FSAStateHandle>& v)
		{
			uint32 n;
			if (!r.Get(n) || n > 0x3C0)
				return false;
			v.resize(n);
			for (auto& h : v)
				if (!r.Get(h.index) || !r.Get(h.checkValue) || !r.Get(h.access) || !r.Get(h.dirReads) || !r.Get(h.position) || !r.GetString(h.path))
					return false;
			return true;
		}

		uintptr_t ImageBase()
		{
			Dl_info info{};
			dladdr((const void*)&ImageBase, &info);
			return (uintptr_t)info.dli_fbase;
		}

		template<typename T> void PutVec(StateWriter& w, const std::vector<T>& v)
		{
			uint32 n = (uint32)v.size();
			w.Put(n);
			if (n)
				w.Write(v.data(), n * sizeof(T));
		}

		template<typename T> bool GetVec(StateReader& r, std::vector<T>& v, uint32 limit = 1u << 22)
		{
			uint32 n;
			if (!r.Get(n) || n > limit)
				return false;
			v.resize(n);
			return n == 0 || r.Read(v.data(), n * sizeof(T));
		}

		struct TimeRecord
		{
			uint64 mftb;
			uint64 cyclesSince2000;
			uint64 timerClock;
			uint64 utc;
		};

		bool IsTimedName(const char* name, int& which)
		{
			if (strcmp(name, "coreinit.OSSleepTicks") == 0)
				return which = 1, true;
			if (strcmp(name, "coreinit.OSWaitEventWithTimeout") == 0)
				return which = 2, true;
			return false;
		}

		void Canonicalize(CanonStats& st)
		{
			uint64 now = coreinit::OSGetTime();
			for (OSThread_t* t : coreinit::__OSStatesActiveThreads())
			{
				ThreadKind k = ClassifyThread(t, nullptr);
				uint32 e3 = 0, e4 = 0, esp = 0;
				bool haveEntry = k != ThreadKind::Busy && coreinit::__OSStatesEntryArgs(t, e3, e4, esp);
				uint32 sp = _swapEndianU32(t->context.gpr[1]);
				uint32 stackLow = MEMPTR<void>(t->stackEnd).GetMPTR(), stackHigh = MEMPTR<void>(t->stackBase).GetMPTR();
				if (haveEntry && esp >= sp && esp <= stackHigh && esp > stackLow && (k == ThreadKind::InWait || k == ThreadKind::InServiceLoop))
					t->context.gpr[1] = _swapEndianU32(esp);
				if (k == ThreadKind::Completed)
				{
					t->context.srr0 = _swapEndianU32(t->context.lr);
					coreinit::__OSStatesReplaceHostThread(t);
					st.completed++;
					continue;
				}
				if (k != ThreadKind::InWait && k != ThreadKind::InServiceLoop)
					continue;
				if (k == ThreadKind::InWait)
				{
					uint32 op = memory_readU32(t->context.srr0);
					int which = 0;
					uint64 deadline;
					if (IsTimedName(PPCInterpreter_getHLEName(op & 0xFFFF), which) && coreinit::OSAlarmStates_WaitDeadline(t, deadline))
					{
						uint64 remaining = deadline > now ? deadline - now : 1;
						if (which == 1)
						{
							t->context.gpr[3] = _swapEndianU32((uint32)(remaining >> 32));
							t->context.gpr[4] = _swapEndianU32((uint32)remaining);
						}
						else
						{
							uint64 ns = (uint64)((unsigned __int128)remaining * 32000ULL / ((uint64)coreinit::EspressoTime::GetTimerClock() / 31250ULL)) * 100 / 98 + 1;
							t->context.gpr[5] = _swapEndianU32((uint32)(ns >> 32));
							t->context.gpr[6] = _swapEndianU32((uint32)ns);
						}
						st.timed++;
					}
					st.waits++;
				}
				else
				{
					if (haveEntry)
					{
						t->context.gpr[3] = _swapEndianU32(e3);
						t->context.gpr[4] = _swapEndianU32(e4);
					}
					st.services++;
				}
				coreinit::OSAlarmStates_DropThreadTimeout(t);
				coreinit::__OSStatesUnwait(t);
				coreinit::__OSStatesReplaceHostThread(t);
			}
		}

		static_assert(kStateLayout == 1 && sizeof(TimeRecord) == 32 && sizeof(coreinit::OSAlarmStateRecord) == 24 && sizeof(RPLStateData::Callable) == 16 && sizeof(RPLStateData::Import) == 24);
		static_assert(sizeof(VHeap::NWRange) == 12 && sizeof(IOSDevHandle) == 4 && sizeof(RPLStateData::counters) == 32);

		struct HleEntry
		{
			uint64 offset;
			std::string name;
		};

		uint64 GuestLayout()
		{
			uint64 h = SysAllocatorContainer::GetInstance().LayoutHash() * 31 + CafeStaticData::LayoutHash();
			return h ? h : 1;
		}

		bool ResolveFunctions(const StateHeader& h, uintptr_t base, std::vector<HleEntry>& hle, RPLStateData& rpl, std::vector<HLECALL>& table)
		{
			std::unordered_map<std::string, HLECALL> functions;
			for (auto& [name, fn] : osLib_getFunctions())
				functions.emplace(name, fn);
			std::unordered_map<uint64, HLECALL> moved;
			for (auto& e : hle)
			{
				HLECALL fn = nullptr;
				if (e.name.starts_with("callback:"))
					fn = RPLLoader_FindCallable(std::strtoull(e.name.c_str() + 9, nullptr, 16));
				else if (e.name.starts_with("PPCCallback"))
				{
					uint64 id = KnownCallback(h, e.offset);
					fn = RPLLoader_FindCallable(id);
					e.name = fmt::format("callback:{:016x}", id);
				}
				else if (auto it = functions.find(e.name); it != functions.end())
					fn = it->second;
				if (!fn)
				{
					nwhost::Log(0, fmt::format("state: no function for {} at {:x}", e.name, e.offset));
					return false;
				}
				table.push_back(fn);
				moved.emplace(e.offset, fn);
			}
			for (auto& c : rpl.callables)
			{
				auto it = moved.find(c.fnOffset);
				if (it == moved.end())
					return false;
				c.fnOffset = (uint64)((uintptr_t)it->second - base);
			}
			return true;
		}
	}

	int SaveState(const std::string& path, SaveStats& stats, std::string& why, bool keepFrozen)
	{
		auto t0 = std::chrono::steady_clock::now();
		stats = {};
		if (!RPLLoader_CallableIdsUnique())
			return why = "two callbacks share an id", WIIUC_E_FAILED;
#ifdef NW_WIIU_MEASURE
		for (uint64 id : KnownCallbacks())
			if (!RPLLoader_FindCallable(id))
				return why = fmt::format("callback {:016x} of an earlier engine is missing", id), WIIUC_E_FAILED;
		nwhost::Log(0, fmt::format("state: guest layout {:016x}", GuestLayout()));
#endif
		QuiesceStats qs{};
		if (!IsFrozen() && Quiesce(2000, why, qs) != 0)
			return WIIUC_E_NOT_NOW;
		stats.quiesceUs = qs.freezeUs;
		auto t1 = std::chrono::steady_clock::now();

		std::vector<uint32> active;
		uint32 lcg[3];
		std::vector<coreinit::OSAlarmStateRecord> alarms;
		RPLStateData rpl;
		std::vector<HLECALL> hle(0x4000);
		std::vector<uint8> mem;
		std::vector<VHeap::NWRange> sysHeap;
		std::vector<IOSDevHandle> handles;
		TimeRecord time{};
		uintptr_t base = ImageBase();

		__OSLockScheduler();
		Canonicalize(stats.canon);
		coreinit::__OSStatesSchedulerSave(active, lcg);
		alarms = coreinit::OSAlarmStates_Save();
		__OSUnlockScheduler();
		RPLLoader_StatesSave(rpl, base);
		sint32 hleCount = PPCInterpreter_getHLETable(hle.data(), (sint32)hle.size());
		coreinit::MEMStates_Save(mem, sysHeap);
		handles = coreinit::IPCStates_OpenHandles();
		time.mftb = PPCInterpreter_GetMFTB();
		time.cyclesSince2000 = ppcCyclesSince2000;
		time.timerClock = ppcCyclesSince2000TimerClock;
		time.utc = ppcCyclesSince2000_UTC;
		auto t2 = std::chrono::steady_clock::now();

		StateWriter w;
		if (!w.Open(path + ".tmp"))
		{
			Resume();
			why = "cannot write the file";
			return WIIUC_E_STATE_FILE;
		}
		w.BeginSection(FourCC("META"));
		w.Put(time);
		w.EndSection();

		w.BeginSection(FourCC("RPLL"));
		{
			uint32 n = (uint32)rpl.dependencies.size();
			w.Put(n);
			for (auto& d : rpl.dependencies)
			{
				w.PutString(d.name);
				w.Put(d.flags);
				w.Put(d.textBase);
				w.Put(d.referenceCount);
				w.Put(d.coreinitHandle);
				w.Put(d.tlsModuleIndex);
			}
			n = (uint32)rpl.modules.size();
			w.Put(n);
			for (auto& m : rpl.modules)
			{
				w.PutString(m.name);
				w.Put(m.textBase);
				w.Put(m.dataBase);
				w.Put(m.entrypointCalled);
				w.Put(m.funcAlloc);
				w.Put(m.funcFree);
			}
			PutVec(w, rpl.callables);
			PutVec(w, rpl.imports);
			PutVec(w, rpl.workarea);
			PutVec(w, rpl.trampolineArea);
			PutVec(w, rpl.codeArea);
			PutVec(w, rpl.trampolineBlocks);
			w.Put(rpl.trampolineCurrent);
			w.Put(rpl.trampolineOffset);
			w.Write(rpl.counters, sizeof(rpl.counters));
		}
		w.EndSection();

		w.BeginSection(FourCC("HLET"));
		w.Put(hleCount);
		for (sint32 i = 0; i < hleCount; i++)
		{
			uint64 off = (uint64)((uintptr_t)hle[i] - base);
			w.Put(off);
			w.PutString(PPCInterpreter_getHLEName(i));
		}
		w.EndSection();

		w.BeginSection(FourCC("SCHD"));
		PutVec(w, active);
		w.Write(lcg, sizeof(lcg));
		w.EndSection();

		w.BeginSection(FourCC("ALRM"));
		PutVec(w, alarms);
		w.EndSection();

		w.BeginSection(FourCC("CMEM"));
		PutVec(w, mem);
		PutVec(w, sysHeap);
		w.EndSection();

		w.BeginSection(FourCC("IPCH"));
		PutVec(w, handles);
		{
			std::vector<iosu::kernel::IOSStateHandle> ios;
			uint32 counter = 0;
			iosu::kernel::IOSStates_SaveHandles(ios, counter);
			w.Put(counter);
			uint32 n = (uint32)ios.size();
			w.Put(n);
			for (auto& h : ios)
			{
				w.Put(h.index);
				w.Put(h.checkValue);
				w.Put(h.msgQueueId);
				w.Put(h.hasTarget);
				w.Put(h.target);
				w.PutString(h.path);
			}
		}
		w.EndSection();

		{
			iosu::fsa::FSAStateData fsa;
			iosu::fsa::FSAStates_Save(fsa);
			w.BeginSection(FourCC("FSA0"));
			PutFsaHandles(w, fsa.files);
			PutFsaHandles(w, fsa.dirs);
			w.Put(fsa.fileCounter);
			w.Put(fsa.dirCounter);
			uint32 n = (uint32)fsa.clients.size();
			w.Put(n);
			for (auto& c : fsa.clients)
			{
				w.Put(c.first);
				w.PutString(c.second);
			}
			w.EndSection();
			stats.openFiles = (uint32)fsa.files.size();
		}

		w.BeginSection(FourCC("GPU0"));
		SaveGpu(w);
		w.EndSection();

		w.BeginSection(FourCC("AUD0"));
		SaveAudio(w);
		w.EndSection();

		w.BeginSection(FourCC("MEMD"));
		MemoryStats ms;
		SaveMemory(w, ms);
		w.EndSection();
		auto t3 = std::chrono::steady_clock::now();
		if (!keepFrozen)
			Resume();

		StateHeader h{};
		h.titleId = CafeSystem::GetForegroundTitleId();
		h.titleVersion = CafeSystem::GetForegroundTitleVersion();
		h.mediaHash = ((uint64)CafeSystem::GetRPXHashBase() << 32) | CafeSystem::GetRPXHashUpdated();
		h.createdUnix = (uint64)time_t(std::time(nullptr));
		h.guestTime = time.mftb + time.timerClock;
		h.frames = NWHost_FrameCount();
		h.guestLayout = GuestLayout();
		bool ok = w.Finish(h);
		if (ok && rename((path + ".tmp").c_str(), path.c_str()) != 0)
			ok = false;
		auto t4 = std::chrono::steady_clock::now();
		stats.collectUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t2 - t1).count();
		stats.writeUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t3 - t2).count();
		stats.frozenUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t3 - t0).count();
		stats.totalUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t4 - t0).count();
		stats.rawBytes = w.RawSize();
		stats.fileBytes = h.fileSize;
		stats.memSaved = ms.saved;
		stats.memMapped = ms.mapped;
		stats.memQueryMismatch = ms.queryMismatch;
		stats.threads = (uint32)active.size();
		if (!ok)
		{
			why = "cannot write the file";
			return WIIUC_E_STATE_FILE;
		}
		return 0;
	}

	int LoadState(const std::string& path, LoadStats& stats, std::string& why, bool keepFrozen)
	{
		auto t0 = std::chrono::steady_clock::now();
		stats = {};
		StateHeader h{};
		OpenResult vr = VerifyFile(path, h);
		if (vr == OpenResult::OtherBuild || vr == OpenResult::OtherFormat)
			return why = "made by another engine build", WIIUC_E_STATE_BUILD;
		if (vr != OpenResult::Ok)
			return why = "damaged or not a state file", WIIUC_E_STATE_FILE;
		if (h.titleId != CafeSystem::GetForegroundTitleId() || h.titleVersion != CafeSystem::GetForegroundTitleVersion())
			return why = "belongs to another game", WIIUC_E_STATE_TITLE;
		auto t1 = std::chrono::steady_clock::now();

		StateReader r;
		StateHeader h2;
		if (r.Open(path, h2) != OpenResult::Ok)
			return why = "damaged or not a state file", WIIUC_E_STATE_FILE;
		TimeRecord time{};
		RPLStateData rpl;
		std::vector<HleEntry> hle;
		std::vector<uint32> active;
		uint32 lcg[3];
		std::vector<coreinit::OSAlarmStateRecord> alarms;
		std::vector<uint8> mem;
		std::vector<VHeap::NWRange> sysHeap;
		std::vector<IOSDevHandle> handles;
		bool ok = r.BeginSection(FourCC("META")) && r.Get(time) && r.EndSection();
		ok = ok && r.BeginSection(FourCC("RPLL"));
		if (ok)
		{
			uint32 n = 0;
			ok = r.Get(n) && n < 4096;
			for (uint32 i = 0; ok && i < n; i++)
			{
				RPLStateData::Dependency d;
				ok = r.GetString(d.name) && r.Get(d.flags) && r.Get(d.textBase) && r.Get(d.referenceCount) && r.Get(d.coreinitHandle) && r.Get(d.tlsModuleIndex);
				rpl.dependencies.push_back(d);
			}
			ok = ok && r.Get(n) && n < 4096;
			for (uint32 i = 0; ok && i < n; i++)
			{
				RPLStateData::Module m;
				ok = r.GetString(m.name) && r.Get(m.textBase) && r.Get(m.dataBase) && r.Get(m.entrypointCalled) && r.Get(m.funcAlloc) && r.Get(m.funcFree);
				rpl.modules.push_back(m);
			}
			ok = ok && GetVec(r, rpl.callables) && GetVec(r, rpl.imports) && GetVec(r, rpl.workarea) && GetVec(r, rpl.trampolineArea) &&
				GetVec(r, rpl.codeArea) && GetVec(r, rpl.trampolineBlocks) && r.Get(rpl.trampolineCurrent) && r.Get(rpl.trampolineOffset) &&
				r.Read(rpl.counters, sizeof(rpl.counters)) && r.EndSection();
		}
		ok = ok && r.BeginSection(FourCC("HLET"));
		if (ok)
		{
			sint32 n = 0;
			ok = r.Get(n) && n >= 0 && n <= 0x4000;
			for (sint32 i = 0; ok && i < n; i++)
			{
				HleEntry e;
				ok = r.Get(e.offset) && r.GetString(e.name);
				hle.push_back(e);
			}
			ok = ok && r.EndSection();
		}
		ok = ok && r.BeginSection(FourCC("SCHD")) && GetVec(r, active) && r.Read(lcg, sizeof(lcg)) && r.EndSection();
		ok = ok && r.BeginSection(FourCC("ALRM")) && GetVec(r, alarms) && r.EndSection();
		ok = ok && r.BeginSection(FourCC("CMEM")) && GetVec(r, mem) && GetVec(r, sysHeap) && r.EndSection();
		std::vector<iosu::kernel::IOSStateHandle> ios;
		uint32 iosCounter = 0;
		ok = ok && r.BeginSection(FourCC("IPCH")) && GetVec(r, handles) && r.Get(iosCounter);
		if (ok)
		{
			uint32 n = 0;
			ok = r.Get(n) && n <= 96;
			ios.resize(ok ? n : 0);
			for (auto& h : ios)
				ok = ok && r.Get(h.index) && r.Get(h.checkValue) && r.Get(h.msgQueueId) && r.Get(h.hasTarget) && r.Get(h.target) && r.GetString(h.path);
			ok = ok && r.EndSection();
		}
		iosu::fsa::FSAStateData fsa;
		ok = ok && r.BeginSection(FourCC("FSA0")) && GetFsaHandles(r, fsa.files) && GetFsaHandles(r, fsa.dirs) && r.Get(fsa.fileCounter) && r.Get(fsa.dirCounter);
		if (ok)
		{
			uint32 n = 0;
			ok = r.Get(n) && n <= 624;
			for (uint32 i = 0; ok && i < n; i++)
			{
				std::pair<uint32, std::string> c;
				ok = r.Get(c.first) && r.GetString(c.second);
				fsa.clients.push_back(c);
			}
			ok = ok && r.EndSection();
		}
		GpuBlob gpu;
		ok = ok && r.BeginSection(FourCC("GPU0")) && ReadGpu(r, gpu) && r.EndSection();
		AudioBlob audio;
		ok = ok && r.BeginSection(FourCC("AUD0")) && ReadAudio(r, audio) && r.EndSection();
		if (!ok)
			return why = "damaged or not a state file", WIIUC_E_STATE_FILE;
		uintptr_t base = ImageBase();
		std::vector<HLECALL> table;
		std::vector<std::string> names;
		bool sameEngine = SameEngine(h);
		if (sameEngine)
			for (auto& e : hle)
				table.push_back((HLECALL)(base + (uintptr_t)e.offset));
		else if ((h.guestLayout ? h.guestLayout : EarlierGuestLayout()) != GuestLayout() || !ResolveFunctions(h, base, hle, rpl, table))
			return why = "made by another engine build", WIIUC_E_STATE_BUILD;
		for (auto& e : hle)
			names.push_back(e.name);

		QuiesceStats qs{};
		if (Quiesce(2000, why, qs) != 0)
			return WIIUC_E_NOT_NOW;
#ifdef NW_SIDELOAD_JIT
		auto recompilerPause = PPCRecompiler_pause();
#endif
		stats.quiesceUs = qs.freezeUs;
		auto t2 = std::chrono::steady_clock::now();
		std::string rplWhy;
		if (!RPLLoader_StatesCompatible(rpl, rplWhy))
		{
			Resume();
			why = "the game is at another loading stage (" + rplWhy + ")";
			return WIIUC_E_NOT_NOW;
		}

		__OSLockScheduler();
		ok = r.BeginSection(FourCC("MEMD")) && LoadMemory(r, why) && r.EndSection();
		if (ok)
		{
			auto functions = osLib_getFunctions();
			PPCInterpreter_setHLETable(table.data(), names.data(), (sint32)table.size());
			if (!sameEngine)
				osLib_rebindFunctions(functions);
			ok = RPLLoader_StatesRestore(rpl, base, rplWhy) && coreinit::MEMStates_Restore(mem, sysHeap);
			if (!ok)
				why = "loader state " + rplWhy;
		}
		if (ok)
		{
			if (coreinit::IPCStates_OpenHandles() != handles)
				stats.warnings |= 1;
			coreinit::IPCStates_SetOpenHandles(handles);
			if (iosu::kernel::IOSStates_RestoreHandles(ios, iosCounter) != 0)
				stats.warnings |= 2;
			stats.filesNotReopened = iosu::fsa::FSAStates_Restore(fsa);
			RestoreGpu(gpu);
			RestoreAudio(audio);
			coreinitAsyncCallback_StatesClear();
			coreinit::OSAlarmStates_Restore(alarms);
			coreinit::__OSStatesSchedulerRestore(active, lcg);
			ppcCyclesSince2000 = time.cyclesSince2000;
			ppcCyclesSince2000TimerClock = time.timerClock;
			ppcCyclesSince2000_UTC = time.utc;
			g_nwCycleAdjust += (sint64)(time.mftb * 20) - (sint64)PPCInterpreter_getMainCoreCycleCounter();
			NWCachedInterp_ResetAll();
#ifdef NW_SIDELOAD_JIT
			PPCRecompiler_allocateRange(MEMORY_CODEAREA_ADDR, RPLLoader_GetMaxCodeOffset() - MEMORY_CODEAREA_ADDR);
			PPCRecompiler_forgetAll();
#endif
		}
		__OSUnlockScheduler();
		auto t3 = std::chrono::steady_clock::now();
		if (!keepFrozen || !ok)
			Resume();
		stats.verifyUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
		stats.restoreUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t3 - t2).count();
		stats.totalUs = (uint32)std::chrono::duration_cast<std::chrono::microseconds>(t3 - t0).count();
		if (!ok)
		{
			nwhost::Log(0, "state load failed after the title was touched: " + why);
			return WIIUC_E_STATE_FILE;
		}
		return 0;
	}
}
