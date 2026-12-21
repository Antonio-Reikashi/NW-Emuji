// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "NWVU1PairShapes.h"
#include "NWVU1ArithCounters.h"
#include "NWVU1RebuildStats.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <utility>
#include <vector>

#if defined(NW_NOJIT_FRAME_BENCHMARK) && NW_NOJIT_FRAME_BENCHMARK
#include <cmath>
#include <cstdlib>
#include <limits>
#endif

#include "common/Console.h"
#include "NWDiagLog.h"
#include "common/Timer.h"
#include "common/HostSys.h"
#if defined(NW_READBACK_TOUCH_STATS) && NW_READBACK_TOUCH_STATS
#include "NWReadbackTouch.h"
#include <dlfcn.h>
#endif
#if defined(NW_NOJIT_VU1_FALLBACK_STATS) && NW_NOJIT_VU1_FALLBACK_STATS
extern "C" unsigned long long NWVU1FallbackStat(unsigned);
extern "C" const char* NWVU1FallbackStatName(unsigned);
extern "C" unsigned NWVU1FallbackStatCount();
#endif
#if defined(NW_DEVICE_WAIT_STATS) && NW_DEVICE_WAIT_STATS
std::atomic<u64> g_nw_gpu_us{0}, g_nw_gpu_presents{0}, g_nw_drawable_wait_ticks{0}, g_nw_drawable_calls{0}, g_nw_drawable_nil{0};
extern std::atomic<u64> g_nw_ee_gs_wait_ticks, g_nw_ee_vu1_wait_ticks, g_nw_ee_gs_waits, g_nw_ee_vu1_waits;
extern std::atomic<u64> g_nw_site_ticks[6], g_nw_site_count[6];
std::atomic<u64> g_nw_readback_count{0}, g_nw_readback_qwc{0};
#endif
#include "common/Threading.h"

#include "PerformanceMetrics.h"
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
#include "NWHleTrace.h"
#endif

#if defined(NW_PGO_GENERATE) && NW_PGO_GENERATE
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(const char*);
extern "C" void __llvm_profile_reset_counters(void);
static void NWPgoDump()
{
	static char path[1024];
	if (!path[0])
	{
		const char* home = std::getenv("HOME");
		std::snprintf(path, sizeof(path), "%s/Documents/nwpgo.profraw", home ? home : "/tmp");
		__llvm_profile_set_filename(path);
	}
	__llvm_profile_write_file();
}
#endif
#include "GS/Renderers/Metal/NWGSPipelineWarmup.h"
#include "NWVU1PublishStats.h"
#include "NWVU1RecordsStats.h"
#include "Memory.h"

#include "GS.h"
#include "Config.h"
#include "GS/GS.h"
#include <string>
#include "IopThread/IopPlacement.h"
#include "IopThread/IopThreadVm.h"
#include "MTGS.h"
#include "MTVU.h"
#include "no-jit-improvements.h"
#include "VMManager.h"
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
#include <pthread.h>
#include <unistd.h>
#include <cstring>
extern "C" int proc_pidinfo(int pid, int flavor, uint64_t arg, void* buffer, int buffersize);
#include <sys/resource.h>
extern "C" int proc_pid_rusage(int pid, int flavor, rusage_info_t* buffer);
#if defined(NW_NOJIT_VU1_LEGACY_REASONS) && NW_NOJIT_VU1_LEGACY_REASONS
extern "C" unsigned long long NWVU1LegacyReason(unsigned);
extern "C" const char* NWVU1LegacyReasonName(unsigned);
extern "C" unsigned NWVU1LegacyReasonCount();
#endif
extern "C" unsigned long long NWVU1DiagCachedPairs();
extern "C" unsigned long long NWVU1DiagFallbacks();
extern "C" unsigned long long NWVU1DiagBlocks();
extern "C" unsigned long long NWVU1DiagChainHits();
namespace {
constexpr int kNWProcPidThreadCounts = 34;
struct NWPmcHeader { uint16_t len; uint16_t reserved0; uint32_t reserved1; };
struct NWPmcData { uint64_t instructions, cycles, user_mach, system_mach, energy_nj; };
struct NWPmcSample {
#if defined(NW_NOJIT_VU1_LEGACY_REASONS) && NW_NOJIT_VU1_LEGACY_REASONS
 u64 reasons[32]{};
#endif
 u64 instr[4][2]{}; u64 cycles[4][2]{}; u64 energy[4][2]{}; u64 mach[4][2]{}; unsigned levels[4]{}; const void* identity[4]{}; u64 pairs=0, fallbacks=0, blocks=0, chains=0;
 u64 proc_energy_nj=0, proc_penergy_nj=0, wall_ticks=0; };
bool NWReadThreadPmc(const Threading::ThreadHandle& thread, NWPmcSample& out, unsigned index)
{
	if (!thread)
		return false;
	uint64_t tid = 0;
	if (pthread_threadid_np(static_cast<pthread_t>(static_cast<void*>(thread)), &tid) != 0)
		return false;
	alignas(8) unsigned char buffer[sizeof(NWPmcHeader) + 4 * sizeof(NWPmcData)] = {};
	const int bytes = proc_pidinfo(getpid(), kNWProcPidThreadCounts, tid, buffer, sizeof(buffer));
	if (bytes < static_cast<int>(sizeof(NWPmcHeader) + sizeof(NWPmcData)))
		return false;
	unsigned levels = static_cast<unsigned>((bytes - sizeof(NWPmcHeader)) / sizeof(NWPmcData));
	if (levels > 2)
		levels = 2;
	for (unsigned level = 0; level < levels; ++level)
	{
		NWPmcData data;
		std::memcpy(&data, buffer + sizeof(NWPmcHeader) + level * sizeof(NWPmcData), sizeof(data));
		out.instr[index][level] = data.instructions;
		out.cycles[index][level] = data.cycles;
		out.energy[index][level] = data.energy_nj;
		out.mach[index][level] = data.user_mach + data.system_mach;
	}
	out.levels[index] = levels;
	out.identity[index] = static_cast<void*>(thread);
	return true;
}
}
static NWPmcSample NWReadPmcAll();
#include <mach/mach_time.h>
void NWReadFrameLateness(u64 (&out)[6]);
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_info.h>
#include <algorithm>
#include "fmt/format.h"
#include "common/NWSpinStats.h"
namespace {
struct NWThreadCensusEntry { u64 tid = 0; u64 cpu_ns = 0; char name[32] = {}; };
struct NWThreadCensus
{
	NWThreadCensusEntry t[128];
	unsigned n = 0;
	u64 proc_cpu = 0, intr_wakeups = 0, idle_wakeups = 0, wall = 0;
	u64 spin_ns[NWSpinStats::Count] = {}, spin_n[NWSpinStats::Count] = {};
	u64 sleep_n[32] = {}, sleep_ticks[32] = {};
	unsigned sleep_used = 0;
	u64 vu0[16] = {};
};
NWThreadCensus s_nw_census_start;
}
extern u64 g_nwVU0PathStats[16];
namespace {
const u64 s_nw_main_tid = [] { u64 t = 0; pthread_threadid_np(nullptr, &t); return t; }();
u64 NWMachToNs(u64 t)
{
	static const mach_timebase_info_data_t tb = [] { mach_timebase_info_data_t i; mach_timebase_info(&i); return i; }();
	return t * tb.numer / tb.denom;
}
NWThreadCensus NWThreadCensusRead()
{
	NWThreadCensus c;
	thread_act_array_t list = nullptr;
	mach_msg_type_number_t count = 0;
	if (task_threads(mach_task_self(), &list, &count) == KERN_SUCCESS)
	{
		for (mach_msg_type_number_t i = 0; i < count; ++i)
		{
			thread_identifier_info_data_t id;
			mach_msg_type_number_t idn = THREAD_IDENTIFIER_INFO_COUNT;
			thread_extended_info_data_t ext;
			mach_msg_type_number_t extn = THREAD_EXTENDED_INFO_COUNT;
			if (c.n < std::size(c.t) &&
				thread_info(list[i], THREAD_IDENTIFIER_INFO, reinterpret_cast<thread_info_t>(&id), &idn) == KERN_SUCCESS &&
				thread_info(list[i], THREAD_EXTENDED_INFO, reinterpret_cast<thread_info_t>(&ext), &extn) == KERN_SUCCESS)
			{
				NWThreadCensusEntry& e = c.t[c.n++];
				e.tid = id.thread_id;
				e.cpu_ns = ext.pth_user_time + ext.pth_system_time;
				if (e.tid == s_nw_main_tid)
					std::snprintf(e.name, sizeof(e.name), "main");
				else if (ext.pth_name[0])
					std::snprintf(e.name, sizeof(e.name), "%s", ext.pth_name);
				else
					std::snprintf(e.name, sizeof(e.name), "anon-p%d%s", ext.pth_curpri, id.dispatch_qaddr ? "-q" : "");
				for (char* q = e.name; *q; ++q)
					if (*q == ' ' || *q == ',' || *q == ':' || *q == '=')
						*q = '_';
			}
			mach_port_deallocate(mach_task_self(), list[i]);
		}
		vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(list), count * sizeof(thread_act_t));
	}
	rusage_info_v6 ri = {};
	if (proc_pid_rusage(getpid(), RUSAGE_INFO_V6, reinterpret_cast<rusage_info_t*>(&ri)) == 0)
	{
		c.proc_cpu = NWMachToNs(ri.ri_user_time + ri.ri_system_time);
		c.intr_wakeups = ri.ri_interrupt_wkups;
		c.idle_wakeups = ri.ri_pkg_idle_wkups;
	}
	c.wall = mach_absolute_time();
	for (unsigned i = 0; i < 16; ++i)
		c.vu0[i] = g_nwVU0PathStats[i];
#if defined(NW_SPIN_STATS) && NW_SPIN_STATS
	for (unsigned i = 0; i < NWSpinStats::Count; ++i)
	{
		c.spin_ns[i] = NWSpinStats::g_ns[i].load(std::memory_order_relaxed);
		c.spin_n[i] = NWSpinStats::g_n[i].load(std::memory_order_relaxed);
	}
	c.sleep_used = NWSpinStats::g_sleep_used.load(std::memory_order_acquire);
	for (unsigned i = 0; i < c.sleep_used; ++i)
	{
		c.sleep_n[i] = NWSpinStats::g_sleep[i].n.load(std::memory_order_relaxed);
		c.sleep_ticks[i] = NWSpinStats::g_sleep[i].ticks.load(std::memory_order_relaxed);
	}
#endif
	return c;
}
void NWThreadCensusReport(u64 from, u64 to, const NWThreadCensus& b, const NWThreadCensus& e)
{
	const double frames = static_cast<double>(to - from);
	if (frames <= 0)
		return;
	const double wall_ms = static_cast<double>(NWMachToNs(e.wall - b.wall)) / 1e6 / frames;
	struct Row { double ms; const char* name; };
	Row rows[128];
	unsigned nrows = 0, active = 0, awake = 0;
	double threads_ms = 0;
	for (unsigned i = 0; i < e.n; ++i)
	{
		u64 before = 0;
		for (unsigned j = 0; j < b.n; ++j)
			if (b.t[j].tid == e.t[i].tid) { before = b.t[j].cpu_ns; break; }
		if (e.t[i].cpu_ns < before)
			continue;
		const double ms = static_cast<double>(e.t[i].cpu_ns - before) / 1e6 / frames;
		threads_ms += ms;
		if (ms >= 0.5)
			++active;
		if (ms >= 0.05)
		{
			++awake;
			rows[nrows++] = {ms, e.t[i].name};
		}
	}
	std::sort(rows, rows + nrows, [](const Row& x, const Row& y) { return x.ms > y.ms; });
	std::string top;
	for (unsigned i = 0; i < nrows && i < 16; ++i)
		top += fmt::format(" {}:{:.3f}", rows[i].name, rows[i].ms);
	const double proc_ms = static_cast<double>(e.proc_cpu - b.proc_cpu) / 1e6 / frames;
	NW_DIAG_LINE("@@NW_STATIC_FRAME_THREADS@@ from=%llu to=%llu wall_ms=%.3f proc_cpu_ms=%.3f threads_cpu_ms=%.3f busy_cores=%.3f threads_active=%u threads_awake=%u threads_total=%u intr_wakeups=%.2f idle_wakeups=%.2f unit=per_frame top:%s",
		static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), wall_ms, proc_ms, threads_ms,
		wall_ms > 0 ? proc_ms / wall_ms : -1.0, active, awake, e.n,
		static_cast<double>(e.intr_wakeups - b.intr_wakeups) / frames, static_cast<double>(e.idle_wakeups - b.idle_wakeups) / frames,
		top.c_str());
#if defined(NW_SPIN_STATS) && NW_SPIN_STATS
	static const char* const names[NWSpinStats::Count] = {"worksema_work", "worksema_empty", "usersema_spin", "vu_ring_space", "gs_ring_spin", "xgkick_flag", "shortspin", "kernel_wait", "gs_xgkick_wait", "gs_event_wait"};
	static const bool ticks[NWSpinStats::Count] = {false, false, false, true, true, false, false, true, true, true};
	std::string spins;
	for (unsigned i = 0; i < NWSpinStats::Count; ++i)
	{
		const u64 d = e.spin_ns[i] - b.spin_ns[i];
		const double ms = static_cast<double>(ticks[i] ? NWMachToNs(d) : d) / 1e6 / frames;
		spins += fmt::format(" {}_ms={:.4f} {}_n={:.2f}", names[i], ms, names[i], static_cast<double>(e.spin_n[i] - b.spin_n[i]) / frames);
	}
	NW_DIAG_LINE("@@NW_STATIC_FRAME_SPINS@@ from=%llu to=%llu%s unit=per_frame",
		static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), spins.c_str());
	{
		std::string v;
		for (unsigned i = 0; i < 14; ++i)
			v += fmt::format(" v{}={:.1f}", i, static_cast<double>(e.vu0[i] - b.vu0[i]) / frames);
		NW_DIAG_LINE("@@NW_STATIC_FRAME_VU0PATH@@ from=%llu to=%llu%s unit=per_frame",
			static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), v.c_str());
	}
	std::string sleeps;
	for (unsigned i = 0; i < e.sleep_used; ++i)
	{
		const u64 n0 = i < b.sleep_used ? b.sleep_n[i] : 0, t0 = i < b.sleep_used ? b.sleep_ticks[i] : 0;
		if (e.sleep_n[i] == n0)
			continue;
		std::string name = NWSpinStats::g_sleep[i].name;
		for (char& ch : name)
			if (ch == ' ' || ch == ':' || ch == '=' || ch == ',')
				ch = '_';
		sleeps += fmt::format(" {}:{:.2f}/{:.3f}", name, static_cast<double>(e.sleep_n[i] - n0) / frames,
			static_cast<double>(NWMachToNs(e.sleep_ticks[i] - t0)) / 1e6 / frames);
	}
	NW_DIAG_LINE("@@NW_STATIC_FRAME_SLEEPS@@ from=%llu to=%llu unit=per_frame_sleeps/ms threads:%s",
		static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), sleeps.c_str());
#endif
}
}
#endif
static Threading::ThreadHandle NWIopThreadHandleForPmc();
static void NWReportPmc(u64 from, u64 to, const NWPmcSample& b, const NWPmcSample& e);
static NWPmcSample s_nw_pmc_start;
#if NW_NOJIT_VU1_PAIR_SHAPES
static NWVU1PairShapes::Sample s_nw_shapes_start;
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
static NWVU1ArithCounters::Sample s_nw_arith_start;
#endif
#endif

#if defined(__ANDROID__)
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <dlfcn.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

static const float UPDATE_INTERVAL = 0.5f;

static float s_fps = 0.0f;
static PerformanceMetrics::AverageFPS s_avg_vps;
static float s_internal_fps = 0.0f;
static float s_minimum_frame_time = 0.0f;
static float s_minimum_frame_time_accumulator = 0.0f;
static float s_average_frame_time = 0.0f;
static float s_average_frame_time_accumulator = 0.0f;
static float s_maximum_frame_time = 0.0f;
static float s_maximum_frame_time_accumulator = 0.0f;
static u32 s_frames_since_last_update = 0;
static u32 s_unskipped_frames_since_last_update = 0;
static Common::Timer s_last_update_time;
static Common::Timer s_last_frame_time;

// Session perf logging: a rolling emulog line every ~30s of presented
// frames, and a whole-session average at shutdown (LogSessionSummary).
// Gives every -logfile run a durable framerate record. Wall-clock based:
// paused time dilutes the session average but not the rolling lines.
static const float LOG_INTERVAL = 30.0f;
static Common::Timer s_session_timer;
static float s_log_accum_time = 0.0f;
static u32 s_log_accum_frames = 0;

// frame number, updated by the GS thread
static u64 s_frame_number = 0;

#if defined(NW_NOJIT_FRAME_BENCHMARK) && NW_NOJIT_FRAME_BENCHMARK
static constexpr bool NWParseBenchmarkFrame(const char* text, u64& value)
{
    if (!text || !*text)
        return false;
    u64 parsed = 0;
    for (const char* cursor = text; *cursor; ++cursor)
    {
        if (*cursor < '0' || *cursor > '9')
            return false;
        const u64 digit = static_cast<u64>(*cursor - '0');
        if (parsed > (std::numeric_limits<u64>::max() - digit) / 10)
            return false;
        parsed = parsed * 10 + digit;
    }
    value = parsed;
    return true;
}

static constexpr bool NWParseBenchmarkRange(const char* start, const char* end, u64& from, u64& to)
{
    u64 first = 0, last = 0;
    if (!NWParseBenchmarkFrame(start, first) || !NWParseBenchmarkFrame(end, last) ||
        first >= last || last - first > 1000000)
        return false;
    from = first;
    to = last;
    return true;
}

struct NWStaticBenchmarkCPU
{
    u64 ticks[4]{};
    const void* identity[4]{};
    u32 valid = 0;
    u32 backend = 0;
    u64 vuCompletedRuns = 0;
};

static constexpr double NWCPUFrameMillis(u64 begin, u64 end, u64 frames, u64 frequency)
{
    return (!begin || end < begin || !frames || !frequency) ? -1.0 :
        (static_cast<double>(end - begin) * 1000.0 / static_cast<double>(frequency) / static_cast<double>(frames));
}

static constexpr double NWCPUFrameMillisForThread(const NWStaticBenchmarkCPU& begin,
    const NWStaticBenchmarkCPU& end, unsigned index, u64 frames, u64 frequency)
{
    return (index >= 4 || !(begin.valid & end.valid & (1u << index)) ||
        begin.identity[index] != end.identity[index]) ? -1.0 :
        NWCPUFrameMillis(begin.ticks[index], end.ticks[index], frames, frequency);
}
static NWStaticBenchmarkCPU NWStaticBenchmarkReadCPU();
static void NWStaticBenchmarkReportCPU(u64 frames, const NWStaticBenchmarkCPU& begin, const NWStaticBenchmarkCPU& end);

enum class NWStaticBenchmarkPhase { Inactive, Armed, Running, Done };
static NWStaticBenchmarkPhase s_static_benchmark_phase = NWStaticBenchmarkPhase::Inactive;
static u64 s_static_benchmark_from = 0;
static u64 s_static_benchmark_to = 0;
#if NW_NOJIT_VU1_RECORDS_STATS
static NWVU1RecordsStats::Sample s_nw_records_start;
#endif
#if NW_NOJIT_VU1_PUBLISH_STATS
static NWVU1PublishStats::Counts s_nw_publish_start;
#endif
#if defined(NW_NOJIT_VU_SIMD_E255_VERIFY) && NW_NOJIT_VU_SIMD_E255_VERIFY
#include "NWStaticVuFpu.h"
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
#include "NWVU1SlowClass.h"
static NWVU1SlowClass::Sample s_nw_slow_start, s_nw_slow_end;
#endif
static Common::Timer s_static_benchmark_timer;
static NWStaticBenchmarkCPU s_static_benchmark_cpu_start;

#if defined(NW_NOJIT_FRAME_ROLLING) && NW_NOJIT_FRAME_ROLLING
static u64 NWStaticBenchmarkRollingStep()
{
    static const u64 step = [] {
        const char* text = std::getenv("NWF_STATIC_BENCH_STEP");
        const unsigned long long value = text ? std::strtoull(text, nullptr, 10) : 0;
        return static_cast<u64>((value >= 10 && value <= 3000) ? value : 300);
    }();
    return step;
}
#endif

static void NWStaticBenchmarkClear()
{
    s_static_benchmark_phase = NWStaticBenchmarkPhase::Inactive;
    s_static_benchmark_from = s_static_benchmark_to = 0;
    s_static_benchmark_cpu_start = {};
    const char* start = std::getenv("NWF_STATIC_BENCH_START");
    const char* end = std::getenv("NWF_STATIC_BENCH_END");
    if (!start && !end)
    {
#if defined(NW_NOJIT_FRAME_ROLLING) && NW_NOJIT_FRAME_ROLLING
        NWDiagPeriodic::Refresh();
        if (!NWDiagPeriodic::Enabled())
            return;
        s_static_benchmark_from = 600;
        s_static_benchmark_to = 600 + NWStaticBenchmarkRollingStep();
        s_static_benchmark_phase = NWStaticBenchmarkPhase::Armed;
#endif
        return;
    }
    if (!NWParseBenchmarkRange(start, end, s_static_benchmark_from, s_static_benchmark_to))
    {
        Console.Warning("Static frame benchmark: invalid frame range; inactive.");
        return;
    }
    s_static_benchmark_phase = NWStaticBenchmarkPhase::Armed;
    if (s_static_benchmark_from == 0)
    {
        s_static_benchmark_timer.Reset();
        s_static_benchmark_cpu_start = NWStaticBenchmarkReadCPU();
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
        s_nw_pmc_start = NWReadPmcAll();
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
        s_nw_census_start = NWThreadCensusRead();
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
        s_nw_shapes_start = NWVU1PairShapes::Read();
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
        s_nw_arith_start = NWVU1ArithCounters::Read();
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
        s_nw_records_start=NWVU1RecordsStats::Read();
#endif
#if NW_NOJIT_VU1_PUBLISH_STATS
        s_nw_publish_start=NWVU1PublishStats::Read();
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
        s_nw_slow_start=NWVU1SlowClass::Read();
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
        NWVU1RebuildStats::Snapshot();
#endif
        s_static_benchmark_phase = NWStaticBenchmarkPhase::Running;
    }
}

static void NWStaticBenchmarkFrame(u64 frame, Common::Timer::Value tick)
{
    if (s_static_benchmark_phase == NWStaticBenchmarkPhase::Armed && frame == s_static_benchmark_from)
    {
        s_static_benchmark_timer.ResetTo(tick);
        s_static_benchmark_cpu_start = NWStaticBenchmarkReadCPU();
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
        s_nw_pmc_start = NWReadPmcAll();
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
        s_nw_census_start = NWThreadCensusRead();
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
        s_nw_shapes_start = NWVU1PairShapes::Read();
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
        s_nw_arith_start = NWVU1ArithCounters::Read();
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
        s_nw_records_start=NWVU1RecordsStats::Read();
#endif
#if NW_NOJIT_VU1_PUBLISH_STATS
        s_nw_publish_start=NWVU1PublishStats::Read();
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
        s_nw_slow_start=NWVU1SlowClass::Read();
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
        NWVU1RebuildStats::Snapshot();
#endif
        s_static_benchmark_phase = NWStaticBenchmarkPhase::Running;
    }
    else if (s_static_benchmark_phase == NWStaticBenchmarkPhase::Running && frame == s_static_benchmark_to)
    {
        s_static_benchmark_phase = NWStaticBenchmarkPhase::Done;
        const NWStaticBenchmarkCPU cpu_end = NWStaticBenchmarkReadCPU();
#if NW_NOJIT_VU1_RECORDS_STATS
        const auto records_end=NWVU1RecordsStats::Read();
#endif
#if NW_NOJIT_VU1_PUBLISH_STATS
        const auto publish_end=NWVU1PublishStats::Read();
#endif
#if defined(NW_NOJIT_VU_SIMD_E255_VERIFY) && NW_NOJIT_VU_SIMD_E255_VERIFY
        NW_DIAG_LINE("@@NW_STATIC_FRAME_E255_VERIFY@@ to=%llu checks=%llu mismatches=%llu unit=cumulative",
            (unsigned long long)s_static_benchmark_to,
            (unsigned long long)NWStaticVuFpu::E255Checks.load(std::memory_order_relaxed),
            (unsigned long long)NWStaticVuFpu::E255Mismatches.load(std::memory_order_relaxed));
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
        s_nw_slow_end=NWVU1SlowClass::Read();
        {
            const double fr=double(s_static_benchmark_to-s_static_benchmark_from);
            const auto d=[&](unsigned i){return double(s_nw_slow_end[i]-s_nw_slow_start[i])/fr;};
            NW_DIAG_LINE("@@NW_STATIC_FRAME_VU1_SLOW@@ from=%llu to=%llu total=%.1f ineligible=%.1f any_sub=%.1f any_e255=%.1f sub_only=%.1f other=%.1f add=%.1f sub=%.1f mul=%.1f madd=%.1f msub=%.1f legacy_only=%.1f unit=per_frame",
                (unsigned long long)s_static_benchmark_from,(unsigned long long)s_static_benchmark_to,d(0),d(1),d(2),d(3),d(4),d(5),d(6),d(7),d(8),d(9),d(10),d(NWVU1SlowClass::LegacyOnlyTotal));
        }
#endif
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
        const NWPmcSample pmc_end = NWReadPmcAll();
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
        const NWThreadCensus census_end = NWThreadCensusRead();
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
        const auto shapes_end=NWVU1PairShapes::Read();
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
        const auto arith_end=NWVU1ArithCounters::Read();
#endif
#endif
        const Common::Timer::Value start = s_static_benchmark_timer.GetStartValue();
        if (tick <= start)
        {
            Console.Warning("Static frame benchmark: non-increasing clock; result discarded.");
            return;
        }
        const double seconds = Common::Timer::ConvertValueToSeconds(tick - start);
        if (!(seconds > 0.0) || !std::isfinite(seconds))
        {
            Console.Warning("Static frame benchmark: invalid elapsed time; result discarded.");
            return;
        }
        const u64 frames = s_static_benchmark_to - s_static_benchmark_from;
        NW_DIAG_LINE("@@NW_STATIC_FRAME_BENCHMARK@@ from=%llu to=%llu wallseconds=%.9f fps=%.6f state=DONE",
            static_cast<unsigned long long>(s_static_benchmark_from),
            static_cast<unsigned long long>(s_static_benchmark_to), seconds,
            static_cast<double>(frames) / seconds);
        NWStaticBenchmarkReportCPU(frames, s_static_benchmark_cpu_start, cpu_end);
#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
        NWHalfRender::Report(s_static_benchmark_from, s_static_benchmark_to);
#endif
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
        NWHleTrace::Flush("bench_end", true, s_static_benchmark_to);
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
        NWVU1RecordsStats::Report(s_static_benchmark_from,s_static_benchmark_to,s_nw_records_start,records_end,
            [](const char* format,auto... args){NW_DIAG_LINE(format,args...);});
#endif
#if NW_NOJIT_VU1_PUBLISH_STATS
        NWVU1PublishStats::Report(s_static_benchmark_from,s_static_benchmark_to,s_nw_publish_start,publish_end,
            [](const char* format,auto... args){NW_DIAG_LINE(format,args...);});
#endif
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
        NWReportPmc(s_static_benchmark_from, s_static_benchmark_to, s_nw_pmc_start, pmc_end);
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
        NWThreadCensusReport(s_static_benchmark_from, s_static_benchmark_to, s_nw_census_start, census_end);
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
        NWVU1ArithCounters::Report(s_static_benchmark_from,s_static_benchmark_to,s_nw_arith_start,arith_end,
            [](const char* format,auto... args){NW_DIAG_LINE(format,args...);});
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
        NWVU1PairShapes::Report(s_static_benchmark_from,s_static_benchmark_to,s_nw_shapes_start,shapes_end,
            [](const char* format,auto... args){NW_DIAG_LINE(format,args...);});
#endif
#endif
#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
        {
            u64 st[10];
            NoJITImprovements::Cached2::ReadStats(st);
#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
            {
                const char* names[20]; u64 counts[20], totals[3];
                NoJITImprovements::Cached2::Cached3::ReadGenericStats(names, counts, totals);
                const double gf = static_cast<double>(s_static_benchmark_to - s_static_benchmark_from);
                NW_DIAG_LINE("@@NW_STATIC_FRAME_EE_GENERIC@@ from=%llu to=%llu generic_per_frame=%.1f memslow_per_frame=%.1f overflow=%llu",
                    static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
                    gf > 0 ? totals[0] / gf : 0.0, gf > 0 ? totals[1] / gf : 0.0, static_cast<unsigned long long>(totals[2]));
                for (int i = 0; i < 20 && names[i]; ++i)
                    NW_DIAG_LINE("@@NW_STATIC_FRAME_EE_GENERIC_OP@@ rank=%d op=%s per_frame=%.1f", i + 1, names[i], gf > 0 ? counts[i] / gf : 0.0);
            }
#endif
            NW_DIAG_LINE("@@NW_EE_CACHED2@@ to=%llu builds=%llu verify_builds=%llu page_resets=%llu empty=%llu collide=%llu tlb=%llu gen=%llu verify_fail=%llu",
                static_cast<unsigned long long>(s_static_benchmark_to), static_cast<unsigned long long>(st[0]),
                static_cast<unsigned long long>(st[9]), static_cast<unsigned long long>(st[3]),
                static_cast<unsigned long long>(st[4]), static_cast<unsigned long long>(st[5]), static_cast<unsigned long long>(st[6]),
                static_cast<unsigned long long>(st[7]), static_cast<unsigned long long>(st[8]));
#if defined(NW_NOJIT_EE_BUILD_STATS) && NW_NOJIT_EE_BUILD_STATS
            NoJITImprovements::Cached2::ReportBuildStats(s_static_benchmark_to);
#endif
#if defined(NW_NOJIT_EE_ENTRY_STATS) && NW_NOJIT_EE_ENTRY_STATS
            NoJITImprovements::Cached2::ReportEntryStats(s_static_benchmark_to);
#endif
#if defined(NW_NOJIT_IOP_PC_STATS) && NW_NOJIT_IOP_PC_STATS
            { void NWIOPPcStatsReport(unsigned long long); NWIOPPcStatsReport(s_static_benchmark_to); }
#endif
#if defined(NW_NOJIT_VU0_PC_STATS) && NW_NOJIT_VU0_PC_STATS
            { void NWVU0PcStatsReport(unsigned long long); NWVU0PcStatsReport(s_static_benchmark_to); }
#endif
        }
#endif
#if defined(NW_DEVICE_WAIT_STATS) && NW_DEVICE_WAIT_STATS
        {
            static u64 prev[9] = {};
            const u64 now[9] = {g_nw_ee_gs_wait_ticks.load(), g_nw_ee_gs_waits.load(), g_nw_ee_vu1_wait_ticks.load(),
                g_nw_ee_vu1_waits.load(), g_nw_gpu_us.load(), g_nw_gpu_presents.load(), g_nw_drawable_wait_ticks.load(),
                g_nw_drawable_calls.load(), g_nw_drawable_nil.load()};
            const double frames = static_cast<double>(s_static_benchmark_to - s_static_benchmark_from);
            const double tick_ms = 1000.0 / static_cast<double>(GetTickFrequency());
            const double drawable_ms = Common::Timer::ConvertValueToMilliseconds(now[6] - prev[6]);
            if (frames > 0)
                NW_DIAG_LINE("@@NW_STATIC_FRAME_WAITS@@ from=%llu to=%llu ee_gs_wait_ms=%.3f ee_gs_waits=%.2f ee_vu1_wait_ms=%.3f ee_vu1_waits=%.2f gpu_ms=%.3f presents=%.3f drawable_wait_ms=%.3f drawable_calls=%.3f drawable_nil=%llu unit=per_frame",
                    static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
                    (now[0] - prev[0]) * tick_ms / frames, (now[1] - prev[1]) / frames, (now[2] - prev[2]) * tick_ms / frames,
                    (now[3] - prev[3]) / frames, (now[4] - prev[4]) / 1000.0 / frames, (now[5] - prev[5]) / frames,
                    drawable_ms / frames, (now[7] - prev[7]) / frames, static_cast<unsigned long long>(now[8] - prev[8]));
            for (int i = 0; i < 9; ++i)
                prev[i] = now[i];
            static u64 sprev[6] = {}, cprev[6] = {}, rbprev[2] = {};
            static const char* const site_names[6] = {"none", "vsync", "ringfull", "readback", "waitgs", "gifwait"};
            std::string sites;
            for (int i = 1; i < 6; ++i)
            {
                const u64 t = g_nw_site_ticks[i].load(), c = g_nw_site_count[i].load();
                char buf[96];
                std::snprintf(buf, sizeof(buf), " %s_ms=%.3f %s_n=%.2f", site_names[i], frames > 0 ? (t - sprev[i]) * tick_ms / frames : 0.0,
                    site_names[i], frames > 0 ? (c - cprev[i]) / frames : 0.0);
                sites += buf;
                sprev[i] = t;
                cprev[i] = c;
            }
            const u64 rbc = g_nw_readback_count.load(), rbq = g_nw_readback_qwc.load();
            NW_DIAG_LINE("@@NW_STATIC_FRAME_WAITSITES@@ from=%llu to=%llu%s readbacks=%.2f readback_qwc=%.1f unit=per_frame",
                static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
                sites.c_str(), frames > 0 ? (rbc - rbprev[0]) / frames : 0.0, frames > 0 ? (rbq - rbprev[1]) / frames : 0.0);
            rbprev[0] = rbc;
            rbprev[1] = rbq;
#if defined(NW_IOS_GS_PIPELINE_WARMUP) && NW_IOS_GS_PIPELINE_WARMUP
            {
                using namespace NWGSPipelineWarmup;
                static u64 pipeline_prev[Count]{};
                u64 delta[Count];
                for (unsigned i = 0; i < Count; ++i)
                {
                    const u64 value = counters[i].load(std::memory_order_relaxed);
                    delta[i] = value - pipeline_prev[i];
                    pipeline_prev[i] = value;
                }
                NW_DIAG_LINE("@@NW_STATIC_FRAME_PIPELINES@@ from=%llu to=%llu gs_misses=%llu gs_compile_ms=%.3f gs_miss_max_ms=%.3f warmup_hits=%llu warmup_ms=%.3f warmup_built=%llu unit=per_window",
                    static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
                    static_cast<unsigned long long>(delta[Misses]), Common::Timer::ConvertValueToMilliseconds(delta[CompileTicks]),
                    Common::Timer::ConvertValueToMilliseconds(max_miss_ticks.exchange(0, std::memory_order_relaxed)),
                    static_cast<unsigned long long>(delta[Hits]), Common::Timer::ConvertValueToMilliseconds(delta[WarmupTicks]),
                    static_cast<unsigned long long>(delta[Built]));
            }
#endif
        }
#endif
#if defined(NW_NOJIT_VU1_FALLBACK_STATS) && NW_NOJIT_VU1_FALLBACK_STATS
        {
            static u64 prev[64] = {};
            const unsigned n = std::min(NWVU1FallbackStatCount(), 64u);
            const double frames = static_cast<double>(s_static_benchmark_to - s_static_benchmark_from);
            std::string line;
            for (unsigned i = 0; i < n; ++i)
            {
                const u64 now = NWVU1FallbackStat(i);
                char buf[80];
                std::snprintf(buf, sizeof(buf), " %s=%.1f", NWVU1FallbackStatName(i), frames > 0 ? static_cast<double>(now - prev[i]) / frames : 0.0);
                line += buf;
                prev[i] = now;
            }
            NW_DIAG_LINE("@@NW_STATIC_FRAME_VU1_FALLBACK@@ from=%llu to=%llu per_frame:%s",
                static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to), line.c_str());
        }
#endif
#if NW_NOJIT_VU1_REBUILD_STATS
        {
            using namespace NWVU1RebuildStats;
            auto& prev=NWVU1RebuildStats::start;
            const double frames=static_cast<double>(s_static_benchmark_to-s_static_benchmark_from);
            std::string line;
            for(unsigned i=0;i<Count;++i) {
                const auto now=counts[i].load(std::memory_order_relaxed);
                char buf[80];
                std::snprintf(buf,sizeof(buf)," %s=%.2f",Names[i],frames>0?double(now-prev[i])/frames:0.0);
                line+=buf;prev[i]=now;
            }
            NW_DIAG_LINE("@@NW_STATIC_FRAME_VU1_REBUILD@@ from=%llu to=%llu per_frame:%s",
                static_cast<unsigned long long>(s_static_benchmark_from),static_cast<unsigned long long>(s_static_benchmark_to),line.c_str());
        }
#endif
#if defined(NW_READBACK_TOUCH_STATS) && NW_READBACK_TOUCH_STATS
        {
            static NWReadbackTouch::Stats prev = {};
            NWReadbackTouch::Stats now;
            NWReadbackTouch::Read(now);
            const u64 touched = now.touched - prev.touched;
            const double t = touched ? static_cast<double>(touched) : 1.0;
            const char* sym = "?";
            uptr sym_off = 0;
            Dl_info info{};
            if (now.last_host_pc && dladdr(reinterpret_cast<void*>(now.last_host_pc), &info) && info.dli_sname)
            {
                sym = info.dli_sname;
                sym_off = now.last_host_pc - reinterpret_cast<uptr>(info.dli_saddr);
            }
            NW_DIAG_LINE("@@NW_STATIC_FRAME_READBACK_TOUCH@@ from=%llu to=%llu armed=%llu touched=%llu untouched=%llu writes=%llu "
                            "avg_us=%.1f max_us=%llu min_us=%llu avg_frac=%.3f avg_dma_pos=%.3f avg_ee_cycles=%.0f avg_kb=%.1f "
                            "last_ee_pc=%08x last_host=%s+0x%llx",
                static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
                static_cast<unsigned long long>(now.armed - prev.armed), static_cast<unsigned long long>(touched),
                static_cast<unsigned long long>(now.untouched - prev.untouched), static_cast<unsigned long long>(now.writes - prev.writes),
                (now.sum_us - prev.sum_us) / t, static_cast<unsigned long long>(now.max_us),
                static_cast<unsigned long long>(now.min_us == ~0ull ? 0 : now.min_us),
                (now.sum_frac_permille - prev.sum_frac_permille) / t / 1000.0,
                (now.sum_dma_pos_permille - prev.sum_dma_pos_permille) / t / 1000.0,
                static_cast<double>(now.sum_ee_cycles - prev.sum_ee_cycles) / t,
                (now.armed - prev.armed) ? static_cast<double>(now.sum_bytes - prev.sum_bytes) / static_cast<double>(now.armed - prev.armed) / 1024.0 : 0.0,
                now.last_ee_pc, sym, static_cast<unsigned long long>(sym_off));
            prev = now;
        }
#endif
#if defined(NW_NOJIT_VU1_LINK_STATS) && NW_NOJIT_VU1_LINK_STATS
        {
            static const char* const names[16] = {"end_calls","end_budget","end_nochain","end_chained","link_calls",
                "slot0_hit","slot1_hit","keyed_hit","key_mismatch","needskey_pending","id_mismatch","identity_fail",
                "no_successor","self_loop","pending_at_end","finish_after_end"};
            static u64 prev[16] = {};
            u64 now[16] = {};
            extern void NWVU1ReadLinkStats(u64* out, unsigned n);
            NWVU1ReadLinkStats(now, 16);
            const double frames = static_cast<double>(s_static_benchmark_to - s_static_benchmark_from);
            std::string line;
            for (int i = 0; i < 16; ++i)
            {
                char buf[64];
                std::snprintf(buf, sizeof(buf), " %s=%.1f", names[i], frames > 0 ? static_cast<double>(now[i] - prev[i]) / frames : 0.0);
                line += buf;
                prev[i] = now[i];
            }
            NW_DIAG_LINE("@@NW_STATIC_FRAME_VU1_LINK@@ from=%llu to=%llu per_frame:%s",
                static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to), line.c_str());
        }
#endif
#if defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
        {
            static u64 prev[6] = {};
            u64 now[6];
            NoJITImprovements::Cached2::ReadIdleSkipStats(now);
            NW_DIAG_LINE("@@NW_EE_IDLE_SKIP@@ to=%llu backedges=%llu vetoed_slow=%llu ineligible=%llu skips=%llu iterations=%llu skipped_cycles=%llu",
                static_cast<unsigned long long>(s_static_benchmark_to), static_cast<unsigned long long>(now[0] - prev[0]),
                static_cast<unsigned long long>(now[1] - prev[1]), static_cast<unsigned long long>(now[2] - prev[2]),
                static_cast<unsigned long long>(now[3] - prev[3]), static_cast<unsigned long long>(now[4] - prev[4]),
                static_cast<unsigned long long>((now[5] - prev[5]) >> 3));
            for (int i = 0; i < 6; ++i)
                prev[i] = now[i];
        }
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
        {
            static u64 prev[7] = {};
            u64 now[7];
            NoJITImprovements::Cached2::ReadLoopSkipStats(now);
            const double f = static_cast<double>(s_static_benchmark_to - s_static_benchmark_from);
            const auto pf = [&](int i) { return f > 0 ? static_cast<double>(now[i] - prev[i]) / f : 0.0; };
            NW_DIAG_LINE("@@NW_EE_LOOPSKIP@@ from=%llu to=%llu closes=%.1f verified=%.1f skips=%.1f passes=%.1f ind_skips=%.1f ind_passes=%.1f cycles=%.1f unit=per_frame",
                static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
                pf(0), pf(1), pf(2), pf(3), pf(5), pf(6), pf(4));
            for (int i = 0; i < 7; ++i)
                prev[i] = now[i];
        }
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
        {
            u64 v[5];
            NoJITImprovements::Cached2::ReadLoopVerifyStats(v);
            NW_DIAG_LINE("@@NW_EE_LOOPSKIP_VERIFY@@ to=%llu armed=%llu ok=%llu bad_cycle=%llu bad_gpr=%llu broken=%llu unit=cumulative",
                static_cast<unsigned long long>(s_static_benchmark_to), static_cast<unsigned long long>(v[0]),
                static_cast<unsigned long long>(v[1]), static_cast<unsigned long long>(v[2]),
                static_cast<unsigned long long>(v[3]), static_cast<unsigned long long>(v[4]));
        }
#endif
#if defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS
        {
            u64 ct[7], slt[8]; u32 xpcs[8], car[8]; u8 cls[8], len[8];
            NoJITImprovements::Cached2::ReadIdleStatsEx(ct, xpcs, cls, len, car, slt);
            NW_DIAG_LINE("@@NW_EE_IDLE_CLASS@@ to=%llu ok_ram8=%llu ok_slow8=%llu stores8=%llu other8=%llu carried8=%llu branchkind8=%llu notloop8=%llu",
                static_cast<unsigned long long>(s_static_benchmark_to), static_cast<unsigned long long>(ct[0]),
                static_cast<unsigned long long>(ct[6]), static_cast<unsigned long long>(ct[1]), static_cast<unsigned long long>(ct[2]),
                static_cast<unsigned long long>(ct[3]), static_cast<unsigned long long>(ct[4]), static_cast<unsigned long long>(ct[5]));
            for (int k = 0; k < 8 && xpcs[k]; ++k)
                NW_DIAG_LINE("@@NW_EE_IDLE_SHAPE@@ pc=%08x class=%u len=%u carried=%08x slow8=%llu", xpcs[k], cls[k], len[k], car[k],
                    static_cast<unsigned long long>(slt[k]));
        }
        {
            u64 st[5], pt[8]; u32 pcs[8], ps[8];
            NoJITImprovements::Cached2::ReadIdleStats(st, pcs, pt, ps);
            NW_DIAG_LINE("@@NW_EE_IDLE@@ to=%llu guest_cycles=%llu cached8=%llu selfloop_free8=%llu selfloop_store8=%llu selfloop_runs=%llu",
                static_cast<unsigned long long>(s_static_benchmark_to), static_cast<unsigned long long>(st[4]),
                static_cast<unsigned long long>(st[0]), static_cast<unsigned long long>(st[1]),
                static_cast<unsigned long long>(st[2]), static_cast<unsigned long long>(st[3]));
            for (int k = 0; k < 8 && pt[k]; ++k)
                NW_DIAG_LINE("@@NW_EE_IDLE_PC@@ pc=%08x time8=%llu stores=%08x", pcs[k], static_cast<unsigned long long>(pt[k]), ps[k]);
        }
#endif
#if defined(NW_NOJIT_FRAME_ROLLING) && NW_NOJIT_FRAME_ROLLING
        if (!std::getenv("NWF_STATIC_BENCH_START") && !std::getenv("NWF_STATIC_BENCH_END"))
        {
#if NW_NOJIT_VU1_PUBLISH_STATS
            s_nw_publish_start=publish_end;
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
            s_nw_slow_start=s_nw_slow_end;
#endif
            s_static_benchmark_from = s_static_benchmark_to;
            s_static_benchmark_to += NWStaticBenchmarkRollingStep();
            s_static_benchmark_timer.ResetTo(tick);
            s_static_benchmark_cpu_start = cpu_end;
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
            s_nw_pmc_start = pmc_end;
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
            s_nw_census_start = census_end;
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
            s_nw_shapes_start = shapes_end;
#endif
#endif
            s_static_benchmark_phase = NWStaticBenchmarkPhase::Running;
        }
#endif
    }
}
#endif

#if defined(NW_NOJIT_FRAME_SNAPSHOT) && NW_NOJIT_FRAME_SNAPSHOT
static bool NWSnapshotFrame(u64 frame)
{
	static const std::vector<u64> frames = [] {
		std::vector<u64> out;
		if (const char* text = std::getenv("NWF_SNAP_FRAMES"))
		{
			for (const char* p = text; *p;)
			{
				char* end = nullptr;
				const unsigned long long value = std::strtoull(p, &end, 10);
				if (end == p) break;
				out.push_back(value);
				p = (*end == ',') ? end + 1 : end;
			}
		}
		if (out.empty()) out = {2650, 5150};
		return out;
	}();
	for (u64 f : frames)
		if (f == frame) return true;
	return false;
}
#endif
#if defined(NW_DEV_PAD_SCRIPT) && NW_DEV_PAD_SCRIPT
#include "SIO/Pad/Pad.h"
#include "SIO/Pad/PadDualshock2.h"
#include "SPU2/defs.h"
#include "Host.h"
#include "NWHalfRender.h"
extern bool g_touchPadState[64] __attribute__((weak));
namespace {
struct NWPadEntry { u64 start, end, period, hold; u32 mask; };
static const std::vector<NWPadEntry>& NWPadScript()
{
	static const std::vector<NWPadEntry> entries = [] {
		std::vector<NWPadEntry> out;
		const char* text = std::getenv("NWF_PAD_SCRIPT");
		if (!text) return out;
		static const struct { const char* name; u32 input; } names[] = {
			{"UP", PadDualshock2::PAD_UP}, {"RIGHT", PadDualshock2::PAD_RIGHT}, {"DOWN", PadDualshock2::PAD_DOWN},
			{"LEFT", PadDualshock2::PAD_LEFT}, {"TRI", PadDualshock2::PAD_TRIANGLE}, {"CIR", PadDualshock2::PAD_CIRCLE},
			{"CROSS", PadDualshock2::PAD_CROSS}, {"SQ", PadDualshock2::PAD_SQUARE}, {"SELECT", PadDualshock2::PAD_SELECT},
			{"START", PadDualshock2::PAD_START}, {"L1", PadDualshock2::PAD_L1}, {"L2", PadDualshock2::PAD_L2},
			{"R1", PadDualshock2::PAD_R1}, {"R2", PadDualshock2::PAD_R2}, {"LUP", PadDualshock2::PAD_L_UP},
			{"LRIGHT", PadDualshock2::PAD_L_RIGHT}, {"LDOWN", PadDualshock2::PAD_L_DOWN}, {"LLEFT", PadDualshock2::PAD_L_LEFT},
			{"RUP", PadDualshock2::PAD_R_UP}, {"RRIGHT", PadDualshock2::PAD_R_RIGHT}, {"RDOWN", PadDualshock2::PAD_R_DOWN},
			{"RLEFT", PadDualshock2::PAD_R_LEFT}};
		std::string all(text);
		size_t pos = 0;
		while (pos < all.size())
		{
			size_t comma = all.find(',', pos);
			if (comma == std::string::npos) comma = all.size();
			const std::string item = all.substr(pos, comma - pos);
			pos = comma + 1;
			NWPadEntry e{};
			char buttons[128] = {};
			unsigned long long a = 0, b = 0, per = 0, hold = 0;
			if (std::sscanf(item.c_str(), "%llu-%llu/%llu:%127[^:]:%llu", &a, &b, &per, buttons, &hold) == 5 && per)
				e = {a, b, per, hold, 0};
			else if (std::sscanf(item.c_str(), "%llu:%127[^:]:%llu", &a, buttons, &hold) == 3)
				e = {a, a, 0, hold, 0};
			else
				continue;
			for (char* tok = std::strtok(buttons, "+"); tok; tok = std::strtok(nullptr, "+"))
				for (const auto& n : names)
					if (std::strcmp(tok, n.name) == 0) e.mask |= 1u << n.input;
			if (e.mask && e.hold) out.push_back(e);
		}
		NW_DIAG_LINE("@@NW_DEV_PAD_SCRIPT@@ entries=%zu", out.size());
		return out;
	}();
	return entries;
}
}
static void NWDevStateScriptFrame(u64 frame)
{
	struct Item { u64 frame; std::string path; bool save; };
	static const std::vector<Item> items = [] {
		std::vector<Item> out;
		const auto parse = [&out](const char* text, bool save) {
			if (!text) return;
			std::string all(text);
			size_t pos = 0;
			while (pos < all.size())
			{
				size_t comma = all.find(',', pos);
				if (comma == std::string::npos) comma = all.size();
				const std::string item = all.substr(pos, comma - pos);
				pos = comma + 1;
				const size_t colon = item.find(':');
				if (colon == std::string::npos) continue;
				out.push_back({std::strtoull(item.c_str(), nullptr, 10), item.substr(colon + 1), save});
			}
		};
		parse(std::getenv("NWF_LOAD_STATE"), false);
		parse(std::getenv("NWF_SAVE_STATE_AT"), true);
		return out;
	}();
	for (const auto& it : items)
	{
		if (it.frame != frame) continue;
		const std::string path = it.path;
		if (it.save)
			Host::RunOnCPUThread([path]() {
				VMManager::SaveState(path.c_str(), false, false, [path](const std::string& error) {
					Console.Error("@@NW_DEV_STATE@@ save_failed path=%s error=%s", path.c_str(), error.c_str()); });
				NW_DIAG_LINE("@@NW_DEV_STATE@@ saved path=%s", path.c_str());
			}, false);
		else
			Host::RunOnCPUThread([path]() {
				const bool ok = VMManager::LoadState(path.c_str());
				NW_DIAG_LINE("@@NW_DEV_STATE@@ loaded=%d path=%s", ok ? 1 : 0, path.c_str());
			}, false);
	}
}
static u32 NWDevLiveMask(u64 frame)
{
	static const char* file = std::getenv("NWF_PAD_FILE");
	static std::vector<std::pair<u64, u32>> active;
	if (!file) return 0;
	if (frame % 15 == 0)
	{
		if (std::FILE* f = std::fopen(file, "r"))
		{
			char line[512];
			std::vector<std::string> lines;
			while (std::fgets(line, sizeof(line), f)) lines.emplace_back(line);
			std::fclose(f);
			if (!lines.empty())
			{
				if (std::FILE* t = std::fopen(file, "w")) std::fclose(t);
				for (std::string l : lines)
				{
					while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
					if (l.rfind("SAVE:", 0) == 0 || l.rfind("LOAD:", 0) == 0)
					{
						const bool save = l[0] == 'S'; const std::string path = l.substr(5);
						Host::RunOnCPUThread([save, path]() {
							if (save) VMManager::SaveState(path.c_str(), false, false, [](const std::string&) {});
							else VMManager::LoadState(path.c_str());
							NW_DIAG_LINE("@@NW_DEV_STATE@@ live %s path=%s", save ? "save" : "load", path.c_str());
						}, false);
						continue;
					}
					const size_t colon = l.rfind(':');
					if (colon == std::string::npos) continue;
					char buttons[256] = {};
					std::snprintf(buttons, sizeof(buttons), "%s", l.substr(0, colon).c_str());
					const u64 hold = std::strtoull(l.c_str() + colon + 1, nullptr, 10);
					u32 mask = 0;
					static const struct { const char* name; u32 input; } names[] = {
						{"UP", PadDualshock2::PAD_UP}, {"RIGHT", PadDualshock2::PAD_RIGHT}, {"DOWN", PadDualshock2::PAD_DOWN},
						{"LEFT", PadDualshock2::PAD_LEFT}, {"TRI", PadDualshock2::PAD_TRIANGLE}, {"CIR", PadDualshock2::PAD_CIRCLE},
						{"CROSS", PadDualshock2::PAD_CROSS}, {"SQ", PadDualshock2::PAD_SQUARE}, {"SELECT", PadDualshock2::PAD_SELECT},
						{"START", PadDualshock2::PAD_START}, {"L1", PadDualshock2::PAD_L1}, {"L2", PadDualshock2::PAD_L2},
						{"R1", PadDualshock2::PAD_R1}, {"R2", PadDualshock2::PAD_R2}, {"LUP", PadDualshock2::PAD_L_UP},
						{"LRIGHT", PadDualshock2::PAD_L_RIGHT}, {"LDOWN", PadDualshock2::PAD_L_DOWN}, {"LLEFT", PadDualshock2::PAD_L_LEFT},
						{"RUP", PadDualshock2::PAD_R_UP}, {"RRIGHT", PadDualshock2::PAD_R_RIGHT}, {"RDOWN", PadDualshock2::PAD_R_DOWN},
						{"RLEFT", PadDualshock2::PAD_R_LEFT}};
					for (char* tok = std::strtok(buttons, "+"); tok; tok = std::strtok(nullptr, "+"))
						for (const auto& n : names)
							if (std::strcmp(tok, n.name) == 0) mask |= 1u << n.input;
					if (mask && hold) active.push_back({frame + hold, mask});
					NW_DIAG_LINE("@@NW_DEV_PAD@@ live frame=%llu cmd=%s", static_cast<unsigned long long>(frame), l.c_str());
				}
			}
		}
	}
	u32 mask = 0;
	for (auto it = active.begin(); it != active.end();)
	{
		if (frame >= it->first) it = active.erase(it);
		else { mask |= it->second; ++it; }
	}
	return mask;
}
static void NWDevSpuLevelFrame(u64 frame)
{
	static const u64 every = std::getenv("NWF_SPU_LEVEL") ? std::strtoull(std::getenv("NWF_SPU_LEVEL"), nullptr, 10) : 0;
	if (!every || frame % every)
		return;
	u32 env = 0, voices = 0;
	for (u32 core = 0; core < 2; ++core)
		for (u32 voice = 0; voice < 24; ++voice)
		{
			const s32 v = Cores[core].Voices[voice].ADSR.Value;
			const u32 e = v > 0 ? static_cast<u32>(v) & 0x7fffu : 0u;
			env += e;
			voices += e != 0;
		}
	NW_DIAG_LINE("@@NW_SPU@@ f=%llu env=%u voices=%u", static_cast<unsigned long long>(frame), env, voices);
}
static void NWDevPadScriptFrame(u64 frame)
{
	NWDevStateScriptFrame(frame);
	NWDevSpuLevelFrame(frame);
	const auto& script = NWPadScript();
	static u32 previous = 0;
	u32 mask = NWDevLiveMask(frame);
	constexpr u32 sticks = 0xFFu << PadDualshock2::PAD_L_UP;
	if (script.empty() && mask == previous && !(mask & sticks)) return;
	for (const auto& e : script)
	{
		if (!e.period) { if (frame >= e.start && frame < e.start + e.hold) mask |= e.mask; }
		else if (frame >= e.start && frame <= e.end && (frame - e.start) % e.period < e.hold) mask |= e.mask;
	}
	if (mask == previous && !(mask & sticks)) return;
	if (auto* pad = Pad::GetPad(0, 0))
	{
		if (mask == previous)
		{
			for (u32 i = PadDualshock2::PAD_L_UP; i <= PadDualshock2::PAD_R_LEFT; ++i)
				if (mask & (1u << i))
					pad->Set(i, 1.0f);
			return;
		}
		NW_DIAG_LINE("@@NW_DEV_PAD@@ frame=%llu mask=%08x type=%d", static_cast<unsigned long long>(frame), mask, static_cast<int>(pad->GetType()));
		for (u32 i = 0; i < 32; ++i)
			if ((mask ^ previous) & (1u << i))
			{
				pad->Set(i, (mask & (1u << i)) ? 1.0f : 0.0f);
				if (&g_touchPadState != nullptr)
					g_touchPadState[i] = (mask & (1u << i)) != 0;
			}
		previous = mask;
	}
}
#endif

// internal fps heuristics
static PerformanceMetrics::InternalFPSMethod s_internal_fps_method = PerformanceMetrics::InternalFPSMethod::None;
static u32 s_gs_framebuffer_blits_since_last_update = 0;
static u32 s_gs_privileged_register_writes_since_last_update = 0;

static Threading::ThreadHandle s_cpu_thread_handle;
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
static NWPmcSample NWReadPmcAll()
{
	NWPmcSample sample;
	NWReadThreadPmc(s_cpu_thread_handle, sample, 0);
	NWReadThreadPmc(MTGS::GetThreadHandle(), sample, 1);
	if (THREAD_VU1)
		NWReadThreadPmc(vu1Thread.GetThreadHandle(), sample, 2);
	{
		const Threading::ThreadHandle iop = NWIopThreadHandleForPmc();
		NWReadThreadPmc(iop, sample, 3);
	}
#if defined(NW_NOJIT_VU1_LEGACY_REASONS) && NW_NOJIT_VU1_LEGACY_REASONS
    for(unsigned i=0;i<NWVU1LegacyReasonCount();++i)sample.reasons[i]=NWVU1LegacyReason(i);
#endif
	{
		rusage_info_v6 ri = {};
		if (proc_pid_rusage(getpid(), RUSAGE_INFO_V6, reinterpret_cast<rusage_info_t*>(&ri)) == 0)
		{
			sample.proc_energy_nj = ri.ri_energy_nj;
			sample.proc_penergy_nj = ri.ri_penergy_nj;
		}
		sample.wall_ticks = Common::Timer::GetCurrentValue();
	}
	sample.pairs = NWVU1DiagCachedPairs();
	sample.fallbacks = NWVU1DiagFallbacks();
	sample.blocks = NWVU1DiagBlocks();
	sample.chains = NWVU1DiagChainHits();
	return sample;
}
static void NWReportPmc(u64 from, u64 to, const NWPmcSample& b, const NWPmcSample& e)
{
	const u64 frames = to - from;
	double v[3][4];
	unsigned valid = 0;
	for (unsigned i = 0; i < 3; ++i)
	{
		for (unsigned k = 0; k < 4; ++k) v[i][k] = -1.0;
		if (!frames || !b.levels[i] || b.levels[i] != e.levels[i] || b.identity[i] != e.identity[i])
			continue;
		u64 instr = 0, pc = 0, ec = 0, pi = 0;
		bool ok = true;
		for (unsigned l = 0; l < b.levels[i]; ++l)
		{
			if (e.instr[i][l] < b.instr[i][l] || e.cycles[i][l] < b.cycles[i][l]) ok = false;
			instr += e.instr[i][l] - b.instr[i][l];
		}
		if (!ok) continue;
		pi = e.instr[i][0] - b.instr[i][0];
		pc = e.cycles[i][0] - b.cycles[i][0];
		if (b.levels[i] > 1) ec = e.cycles[i][1] - b.cycles[i][1];
		v[i][0] = static_cast<double>(instr) / 1e6 / frames;
		v[i][1] = static_cast<double>(pc) / 1e6 / frames;
		v[i][2] = static_cast<double>(ec) / 1e6 / frames;
		v[i][3] = instr ? static_cast<double>(pi) / instr : -1.0;
		valid |= 1u << i;
	}
#if defined(NW_PGO_GENERATE) && NW_PGO_GENERATE
	{
		static const unsigned long long reset_at = [] { const char* t = std::getenv("NWF_PGO_RESET_AT"); return t ? std::strtoull(t, nullptr, 10) : 0ull; }();
		if (reset_at && to == reset_at)
		{
			__llvm_profile_reset_counters();
			NW_DIAG_LINE("@@NW_PGO@@ counters reset at frame %llu", reset_at);
		}
	}
	NWPgoDump();
#endif
	NW_DIAG_LINE("@@NW_STATIC_FRAME_PMC@@ from=%llu to=%llu ee_minstr=%.4f ee_pmcyc=%.4f ee_emcyc=%.4f ee_pshare=%.4f gs_minstr=%.4f gs_pmcyc=%.4f gs_emcyc=%.4f gs_pshare=%.4f vu_minstr=%.4f vu_pmcyc=%.4f vu_emcyc=%.4f vu_pshare=%.4f valid_mask=%u unit=per_frame_millions",
		static_cast<unsigned long long>(from), static_cast<unsigned long long>(to),
		v[0][0], v[0][1], v[0][2], v[0][3], v[1][0], v[1][1], v[1][2], v[1][3], v[2][0], v[2][1], v[2][2], v[2][3], valid);
#if defined(NW_NOJIT_VU1_LEGACY_REASONS) && NW_NOJIT_VU1_LEGACY_REASONS
    for(unsigned i=0;i<NWVU1LegacyReasonCount();++i)
        NW_DIAG_LINE("@@NW_STATIC_FRAME_VU1_REASON@@ from=%llu to=%llu reason=%s total=%llu per_frame=%.3f",
            (unsigned long long)from,(unsigned long long)to,NWVU1LegacyReasonName(i),
            (unsigned long long)(e.reasons[i]-b.reasons[i]),frames?double(e.reasons[i]-b.reasons[i])/frames:0.0);
#endif
	if (frames && b.levels[3] && b.levels[3] == e.levels[3] && b.identity[3] == e.identity[3])
	{
		u64 instr = 0;
		for (unsigned l = 0; l < b.levels[3]; ++l)
			instr += e.instr[3][l] - b.instr[3][l];
		const u64 pc = e.cycles[3][0] - b.cycles[3][0];
		const u64 ec = b.levels[3] > 1 ? e.cycles[3][1] - b.cycles[3][1] : 0;
		const double ej = static_cast<double>((e.energy[3][0] - b.energy[3][0]) + (b.levels[3] > 1 ? e.energy[3][1] - b.energy[3][1] : 0)) / 1e6 / frames;
		NW_DIAG_LINE("@@NW_STATIC_FRAME_PMC_IOP@@ from=%llu to=%llu iop_minstr=%.4f iop_pmcyc=%.4f iop_emcyc=%.4f iop_mj=%.3f unit=per_frame_millions",
			static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), static_cast<double>(instr) / 1e6 / frames,
			static_cast<double>(pc) / 1e6 / frames, static_cast<double>(ec) / 1e6 / frames, ej);
		const std::string stats = IopThread::OsdStatsLine();
		if (!stats.empty())
			NW_DIAG_LINE("@@NW_IOP_THREAD_STATS@@ %s", stats.c_str());
	}
	{
		double ej[3][2];
		for (unsigned i = 0; i < 3; ++i)
			for (unsigned l = 0; l < 2; ++l)
				ej[i][l] = (frames && e.energy[i][l] >= b.energy[i][l]) ? static_cast<double>(e.energy[i][l] - b.energy[i][l]) / 1e6 / frames : -1.0;
		const double secs = (e.wall_ticks > b.wall_ticks) ? Common::Timer::ConvertValueToSeconds(e.wall_ticks - b.wall_ticks) : 0.0;
		const double proc_mj = frames ? static_cast<double>(e.proc_energy_nj - b.proc_energy_nj) / 1e6 / frames : -1.0;
		const double proc_p_mj = frames ? static_cast<double>(e.proc_penergy_nj - b.proc_penergy_nj) / 1e6 / frames : -1.0;
		const double watts = secs > 0 ? static_cast<double>(e.proc_energy_nj - b.proc_energy_nj) / 1e9 / secs : -1.0;
		NW_DIAG_LINE("@@NW_STATIC_FRAME_ENERGY@@ from=%llu to=%llu ee_p_mj=%.3f ee_e_mj=%.3f gs_p_mj=%.3f gs_e_mj=%.3f vu_p_mj=%.3f vu_e_mj=%.3f proc_mj=%.3f proc_p_mj=%.3f proc_watts=%.3f unit=per_frame",
			static_cast<unsigned long long>(from), static_cast<unsigned long long>(to),
			ej[0][0], ej[0][1], ej[1][0], ej[1][1], ej[2][0], ej[2][1], proc_mj, proc_p_mj, watts);
	}
	{
		static const mach_timebase_info_data_t tb = [] { mach_timebase_info_data_t i; mach_timebase_info(&i); return i; }();
		double ms[3][2], ghz[3][2];
		for (unsigned i = 0; i < 3; ++i)
			for (unsigned l = 0; l < 2; ++l)
			{
				const bool ok = frames && b.identity[i] == e.identity[i] && e.mach[i][l] >= b.mach[i][l] && e.cycles[i][l] >= b.cycles[i][l];
				const double ns = ok ? static_cast<double>(e.mach[i][l] - b.mach[i][l]) * tb.numer / tb.denom : 0.0;
				ms[i][l] = ok ? ns / 1e6 / frames : -1.0;
				ghz[i][l] = ns > 0 ? static_cast<double>(e.cycles[i][l] - b.cycles[i][l]) / ns : 0.0;
			}
		static u64 prev[6] = {};
		u64 now[6];
		NWReadFrameLateness(now);
		NW_DIAG_LINE("@@NW_STATIC_FRAME_CLOCK@@ from=%llu to=%llu ee_p_ms=%.3f ee_e_ms=%.3f ee_p_ghz=%.3f ee_e_ghz=%.3f vu_p_ms=%.3f vu_e_ms=%.3f vu_p_ghz=%.3f vu_e_ghz=%.3f gs_p_ms=%.3f gs_e_ms=%.3f gs_e_ghz=%.3f",
			static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), ms[0][0], ms[0][1], ghz[0][0], ghz[0][1],
			ms[2][0], ms[2][1], ghz[2][0], ghz[2][1], ms[1][0], ms[1][1], ghz[1][1]);
		NW_DIAG_LINE("@@NW_STATIC_FRAME_LATE@@ from=%llu to=%llu late_any=%llu no_slack=%llu late_sum_ms=%.2f worst_ms=%.2f boost_on=%llu boosts=%llu",
			static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), static_cast<unsigned long long>(now[0] - prev[0]),
			static_cast<unsigned long long>(now[1] - prev[1]), static_cast<double>(now[2] - prev[2]) / 1e6, static_cast<double>(now[3]) / 1e6,
			static_cast<unsigned long long>(now[4]), static_cast<unsigned long long>(now[5]));
		for (unsigned i = 0; i < 6; ++i)
			prev[i] = now[i];
	}
	const double kp = frames ? static_cast<double>(e.pairs - b.pairs) / 1e3 / frames : -1.0;
	const double kf = frames ? static_cast<double>(e.fallbacks - b.fallbacks) / 1e3 / frames : -1.0;
	const double kb = frames ? static_cast<double>(e.blocks - b.blocks) / 1e3 / frames : -1.0;
	const double ipp = (kp > 0 && v[2][0] > 0) ? v[2][0] * 1e3 / (kp + kf) : -1.0;
	const double kc = frames ? static_cast<double>(e.chains - b.chains) / 1e3 / frames : -1.0;
	NW_DIAG_LINE("@@NW_STATIC_FRAME_VUWORK@@ from=%llu to=%llu cached_kpairs=%.3f legacy_ksteps=%.3f kblocks=%.3f kchained=%.3f vu_instr_per_step=%.2f",
		static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), kp, kf, kb, kc, ipp);
}
#endif
static u64 s_last_cpu_time = 0;

// The CPU thread's frame-work clock, in GetCPUTicks() units. It opens at the limiter's
// post-sleep return and closes at the next Throttle() entry, so it measures the frame's
// active work with the deliberate limiter sleep taken out. Zero means no period is open, which
// is how a frame the limiter did not pace is refused rather than reported.
//
// CPU-thread-owned. It uses the GetCPUTicks() domain rather than Common::Timer's: on AArch64
// that is one mrs of the architected counter instead of a vDSO call, and it is the clock the
// limiter's own target is expressed in.
static u64 s_frame_work_start = 0;
static u64 s_last_gs_time = 0;
static u64 s_last_gs_back_time = 0;
static u64 s_last_vu_time = 0;
static u64 s_last_iop_time = 0;
static u64 s_last_ticks = 0;

// The GS back thread registers itself from its own entry point and is cleared from the MTGS
// thread after the join, so unlike every other handle here this one is written by a thread
// other than the one sampling it. Handle and running total are therefore both owned by the
// mutex, which is taken twice a second at most.
static std::mutex s_gs_back_thread_mutex;
static Threading::ThreadHandle s_gs_back_thread_handle;

/// CPU time consumed by the back thread since the last call, in Threading tick units.
/// A thread that started or stopped inside the window contributes only the part of it that
/// the handle was installed for; the alternative is a u64 subtraction that wraps into a
/// nonsense percentage on the first window after a GSreopen.
static u64 SampleGSBackThreadCPUTime()
{
	std::unique_lock lock(s_gs_back_thread_mutex);
	const u64 now = s_gs_back_thread_handle ? s_gs_back_thread_handle.GetCPUTime() : s_last_gs_back_time;
	const u64 delta = (now > s_last_gs_back_time) ? (now - s_last_gs_back_time) : 0;
	s_last_gs_back_time = now;
	return delta;
}

// The IOP thread is started and stopped by the CPU thread and sampled by whichever thread presents a
// frame, so like the GS back thread its handle and running total are owned by a mutex, taken twice a
// second at most.
static std::mutex s_iop_thread_mutex;
static Threading::ThreadHandle s_iop_thread_handle;
#if defined(NW_NOJIT_FRAME_PMC) && NW_NOJIT_FRAME_PMC && defined(__APPLE__)
static Threading::ThreadHandle NWIopThreadHandleForPmc()
{
	std::unique_lock lock(s_iop_thread_mutex);
	return s_iop_thread_handle;
}
#endif

#if defined(NW_NOJIT_FRAME_BENCHMARK) && NW_NOJIT_FRAME_BENCHMARK
static NWStaticBenchmarkCPU NWStaticBenchmarkReadCPU()
{
    NWStaticBenchmarkCPU sample;
    sample.backend = (SysMemory::HasCodeMemory() ? 1u : 0u) |
        (EmuConfig.Cpu.Recompiler.EnableEE ? 2u : 0u) |
        (EmuConfig.Cpu.Recompiler.EnableIOP ? 4u : 0u) |
        (EmuConfig.Cpu.Recompiler.EnableVU0 ? 8u : 0u) |
        (EmuConfig.Cpu.Recompiler.EnableVU1 ? 16u : 0u) |
        (THREAD_VU1 ? 32u : 0u) |
        ((THREAD_VU1 && vu1Thread.IsOpen()) ? 64u : 0u) |
        ((THREAD_VU1 && CpuVU1 && CpuVU1->IsInterpreter) ? 128u : 0u);
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
    sample.vuCompletedRuns = vu1Thread.interpreterCompletedRuns.load(std::memory_order_acquire);
#endif
    const auto capture = [&sample](unsigned index, const Threading::ThreadHandle& thread) {
        if (!thread)
            return;
        sample.identity[index] = static_cast<void*>(thread);
        sample.ticks[index] = thread.GetCPUTime();
        if (sample.ticks[index] != 0)
            sample.valid |= 1u << index;
    };
    capture(0, s_cpu_thread_handle);
    capture(1, MTGS::GetThreadHandle());
    if (THREAD_VU1)
        capture(2, vu1Thread.GetThreadHandle());
    {
        std::unique_lock lock(s_iop_thread_mutex);
        capture(3, s_iop_thread_handle);
    }
    return sample;
}

static void NWStaticBenchmarkReportCPU(u64 frames, const NWStaticBenchmarkCPU& begin, const NWStaticBenchmarkCPU& end)
{
    const u64 frequency = Threading::GetThreadTicksPerSecond();
    double milliseconds[4];
    u32 valid = 0;
    for (unsigned index = 0; index != 4; ++index)
    {
        milliseconds[index] = NWCPUFrameMillisForThread(begin, end, index, frames, frequency);
        if (milliseconds[index] >= 0.0)
            valid |= 1u << index;
    }
    NW_DIAG_LINE("@@NW_STATIC_FRAME_CPU@@ from=%llu to=%llu ee_ms_per_frame=%.6f gs_ms_per_frame=%.6f vu_ms_per_frame=%.6f iop_ms_per_frame=%.6f valid_mask=%u ticks_per_second=%llu unavailable=-1 scope=host_threads_inclusive_inline_work",
        static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
        milliseconds[0], milliseconds[1], milliseconds[2], milliseconds[3], valid, static_cast<unsigned long long>(frequency));
    const u32 backend = end.backend;
    const bool same_backend = begin.backend == end.backend;
    const bool same_vu = (valid & 4u) && begin.identity[2] == end.identity[2];
    const bool valid_jobs = end.vuCompletedRuns >= begin.vuCompletedRuns;
    NW_DIAG_LINE("@@NW_STATIC_FRAME_BACKEND@@ from=%llu to=%llu code_generation=%u ee_rec=%u iop_rec=%u vu0_rec=%u vu1_rec=%u mtvu=%u vu_thread_active=%u vu_backend=%s vu_thread_same=%u backend_same=%u vu_completed_runs=%llu vu_jobs_valid=%u",
        static_cast<unsigned long long>(s_static_benchmark_from), static_cast<unsigned long long>(s_static_benchmark_to),
        backend & 1u, (backend >> 1) & 1u, (backend >> 2) & 1u, (backend >> 3) & 1u, (backend >> 4) & 1u,
        (backend >> 5) & 1u, (backend >> 6) & 1u,
        (backend & 128u) ? "interpreter" : (backend & 64u) ? "recompiler" : "none",
        same_vu ? 1u : 0u, same_backend ? 1u : 0u,
        static_cast<unsigned long long>(valid_jobs ? end.vuCompletedRuns - begin.vuCompletedRuns : 0), valid_jobs ? 1u : 0u);
}
#endif

/// CPU time consumed by the IOP thread since the last call, in Threading tick units. A thread that
/// started or stopped inside the window contributes only the part of it that the handle was installed
/// for, for the same reason as the GS back thread's.
static u64 SampleIOPThreadCPUTime()
{
	std::unique_lock lock(s_iop_thread_mutex);
	const u64 now = s_iop_thread_handle ? s_iop_thread_handle.GetCPUTime() : s_last_iop_time;
	const u64 delta = (now > s_last_iop_time) ? (now - s_last_iop_time) : 0;
	s_last_iop_time = now;
	return delta;
}

#if defined(__ANDROID__)
// ---- Android ADPF (PerformanceHintManager) ---------------------------------
// Tells the OS "these threads produce a frame every N ns, clock them to hit it."
// PS2 emulation is bursty and latency-sensitive, so Android's DVFS governor
// routinely under-clocks the CPU/GPU under it; ADPF is the purpose-built fix.
// Symbols are resolved at runtime from libandroid.so so the app still loads on
// pre-API-33 devices (there the session is never created — everything no-ops).
struct AdpfApi
{
	void* (*getManager)() = nullptr;
	void* (*createSession)(void*, const int32_t*, size_t, int64_t) = nullptr;
	int (*updateTarget)(void*, int64_t) = nullptr;
	int (*reportActual)(void*, int64_t) = nullptr;
	void (*closeSession)(void*) = nullptr;
	bool tried = false;

	bool Available()
	{
		if (!tried)
		{
			tried = true;
			if (void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL))
			{
				getManager = reinterpret_cast<decltype(getManager)>(dlsym(lib, "APerformanceHint_getManager"));
				createSession = reinterpret_cast<decltype(createSession)>(dlsym(lib, "APerformanceHint_createSession"));
				updateTarget = reinterpret_cast<decltype(updateTarget)>(dlsym(lib, "APerformanceHint_updateTargetWorkDuration"));
				reportActual = reinterpret_cast<decltype(reportActual)>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
				closeSession = reinterpret_cast<decltype(closeSession)>(dlsym(lib, "APerformanceHint_closeSession"));
			}
		}
		return getManager && createSession && updateTarget && reportActual && closeSession;
	}
};

static std::mutex s_adpf_mutex;
static AdpfApi s_adpf;
static std::vector<int32_t> s_adpf_tids;
static void* s_adpf_manager = nullptr;
static void* s_adpf_session = nullptr;
static bool s_adpf_enabled = false; // experimental, opt-in
static bool s_adpf_create_failed = false;
static bool s_adpf_report_warned = false;
static bool s_adpf_paused = false; // reporting suspended (unlimited/vsync/interrupted), edge-logged
static int64_t s_adpf_target_ns = 0;
static int64_t s_adpf_work_accum_ns = 0; // this frame's segments closed so far; -1 = frame incomplete, skip it

// The frame deadline in ns: emulated refresh scaled by the limiter's target speed, so turbo /
// slow-motion move the deadline correctly. Returns 0 when there is no finite deadline (Unlimited,
// GetTargetSpeed()==0), so the caller pauses ADPF rather than feeding a bogus/inf target.
static int64_t AdpfTargetNs()
{
	const double fps = VMManager::GetFrameRate() * static_cast<double>(VMManager::GetTargetSpeed());
	return (fps > 1.0) ? static_cast<int64_t>(1.0e9 / fps) : 0;
}

// Must hold s_adpf_mutex. Creates the session once a perf thread has registered and a finite
// deadline exists, and LOGS the real outcome — so "ACTIVE" means a session genuinely exists,
// not merely that the user flipped the toggle.
static void AdpfEnsureSession()
{
	if (s_adpf_session || s_adpf_create_failed || !s_adpf_enabled || s_adpf_tids.empty())
		return;
	if (!s_adpf.Available())
	{
		s_adpf_create_failed = true; // pre-API-33 / no libandroid; stop retrying
		Console.WriteLn("ADPF: PerformanceHintManager symbols unavailable (needs Android 13+) — clock hint inactive.");
		return;
	}
	if (!s_adpf_manager)
		s_adpf_manager = s_adpf.getManager();
	if (!s_adpf_manager)
	{
		s_adpf_create_failed = true;
		Console.WriteLn("ADPF: getManager() returned null — clock hint inactive.");
		return;
	}
	const int64_t target = AdpfTargetNs();
	if (target <= 0)
		return; // no finite deadline yet (Unlimited / VM not paced); retry once one exists
	s_adpf_session = s_adpf.createSession(s_adpf_manager, s_adpf_tids.data(), s_adpf_tids.size(), target);
	if (!s_adpf_session)
	{
		s_adpf_create_failed = true;
		Console.Warning("ADPF: createSession() over %zu threads failed — clock hint inactive.", s_adpf_tids.size());
		return;
	}
	s_adpf_target_ns = target;
	s_adpf_report_warned = false;
	s_adpf_paused = false;
	std::string tid_list;
	for (size_t i = 0; i < s_adpf_tids.size(); i++)
		tid_list += (i ? "," : "") + std::to_string(s_adpf_tids[i]);
	Console.WriteLn("ADPF: session ACTIVE over %zu threads [tids %s], deadline %.2f ms.", s_adpf_tids.size(),
		tid_list.c_str(), static_cast<double>(target) / 1.0e6);
}
#endif // __ANDROID__

static double s_cpu_thread_usage = 0.0f;
static double s_cpu_thread_time = 0.0f;
static float s_gs_thread_usage = 0.0f;
static float s_gs_thread_time = 0.0f;
static float s_gs_back_thread_usage = 0.0f;
static float s_gs_back_thread_time = 0.0f;
static float s_vu_thread_usage = 0.0f;
static float s_vu_thread_time = 0.0f;
static float s_iop_thread_usage = 0.0f;
static float s_iop_thread_time = 0.0f;

// Update() closes a window by writing a dozen statics. TryGetWindowSnapshot() reads them from another
// thread, so the writer brackets its stores with this counter (odd while writing, even otherwise) and
// the reader keeps a copy only if the counter was even and did not move.
static std::atomic<u32> s_window_seq{0};
static float s_window_seconds = 0.0f;
static std::atomic<bool> s_gpu_timer_supported{false};

static PerformanceMetrics::FrameTimeHistory s_frame_time_history;
static u32 s_frame_time_history_pos = 0;

struct GSSWThreadStats
{
	Threading::ThreadHandle handle;
	u64 last_cpu_time = 0;
	double usage = 0.0;
	double time = 0.0;
};
std::vector<GSSWThreadStats> s_gs_sw_threads;

static float s_average_gpu_time = 0.0f;
static float s_last_gpu_time = 0.0f;
static float s_accumulated_gpu_time = 0.0f;
static float s_gpu_usage = 0.0f;
static u32 s_presents_since_last_update = 0;
static double s_average_gpu_vs_invocations = 0.0;
static double s_average_gpu_ps_invocations = 0.0;
static u64 s_accumulated_gpu_vs_invocations = 0;
static u64 s_accumulated_gpu_ps_invocations = 0;

void PerformanceMetrics::Clear()
{
	Reset();
#if defined(NW_IOS_GS_PIPELINE_WARMUP) && NW_IOS_GS_PIPELINE_WARMUP
	NWGSPipelineWarmup::picture_shown.store(false, std::memory_order_relaxed);
#endif

	s_fps = 0.0f;
	s_avg_vps.ClearStats();
	s_internal_fps = 0.0f;
	s_minimum_frame_time = 0.0f;
	s_average_frame_time = 0.0f;
	s_maximum_frame_time = 0.0f;
	s_internal_fps_method = PerformanceMetrics::InternalFPSMethod::None;

	s_cpu_thread_usage = 0.0f;
	s_cpu_thread_time = 0.0f;
	s_gs_thread_usage = 0.0f;
	s_gs_thread_time = 0.0f;
	s_gs_back_thread_usage = 0.0f;
	s_gs_back_thread_time = 0.0f;
	s_vu_thread_usage = 0.0f;
	s_vu_thread_time = 0.0f;
	s_iop_thread_usage = 0.0f;
	s_iop_thread_time = 0.0f;

	s_average_gpu_time = 0.0f;
	s_last_gpu_time = 0.0f;
	s_gpu_usage = 0.0f;

	s_frame_number = 0;

#if defined(NW_NOJIT_FRAME_BENCHMARK) && NW_NOJIT_FRAME_BENCHMARK
    NWStaticBenchmarkClear();
#endif
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
	NWHleTrace::Reset();
#endif

	s_session_timer.Reset();
	s_log_accum_time = 0.0f;
	s_log_accum_frames = 0;

	s_frame_time_history.fill(0.0f);
	s_frame_time_history_pos = 0;
}

void PerformanceMetrics::LogSessionSummary()
{
	NW_DIAG_FLUSH();
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
	NWHleTrace::Flush("shutdown", true, s_frame_number);
#endif
	const double elapsed = s_session_timer.GetTimeSeconds();
	if (s_frame_number == 0 || elapsed < 1.0)
		return;
	Console.WriteLn("PerfLog session: %llu frames in %.1fs wall = %.2f fps average",
		static_cast<unsigned long long>(s_frame_number), elapsed,
		static_cast<double>(s_frame_number) / elapsed);
}

void PerformanceMetrics::Reset()
{
	s_frames_since_last_update = 0;
	s_unskipped_frames_since_last_update = 0;
	s_gs_framebuffer_blits_since_last_update = 0;
	s_gs_privileged_register_writes_since_last_update = 0;
	s_minimum_frame_time_accumulator = 0.0f;
	s_average_frame_time_accumulator = 0.0f;
	s_maximum_frame_time_accumulator = 0.0f;

	s_accumulated_gpu_time = 0.0f;
	s_presents_since_last_update = 0;

	s_last_update_time.Reset();
	s_last_frame_time.Reset();

	s_last_cpu_time = s_cpu_thread_handle.GetCPUTime();
	s_last_gs_time = MTGS::GetThreadHandle().GetCPUTime();
	SampleGSBackThreadCPUTime(); // rebases the running total; the delta is deliberately dropped
	s_last_vu_time = THREAD_VU1 ? vu1Thread.GetThreadHandle().GetCPUTime() : 0;
	SampleIOPThreadCPUTime(); // rebases the running total; the delta is deliberately dropped
	s_last_ticks = GetCPUTicks();

	for (GSSWThreadStats& stat : s_gs_sw_threads)
		stat.last_cpu_time = stat.handle.GetCPUTime();
}

void PerformanceMetrics::Update(bool gs_register_write, bool fb_blit, bool is_skipping_present)
{
	if (!is_skipping_present)
	{
		const float frame_time = s_last_frame_time.GetTimeMillisecondsAndReset();
		s_minimum_frame_time_accumulator = (s_minimum_frame_time_accumulator == 0.0f) ? frame_time : std::min(s_minimum_frame_time_accumulator, frame_time);
		s_average_frame_time_accumulator += frame_time;
		s_maximum_frame_time_accumulator = std::max(s_maximum_frame_time_accumulator, frame_time);
		s_frame_time_history[s_frame_time_history_pos] = frame_time;
		s_frame_time_history_pos = (s_frame_time_history_pos + 1) % NUM_FRAME_TIME_SAMPLES;
		s_unskipped_frames_since_last_update++;
	}

	s_frames_since_last_update++;
	s_gs_privileged_register_writes_since_last_update += static_cast<u32>(gs_register_write);
	s_gs_framebuffer_blits_since_last_update += static_cast<u32>(fb_blit);
	s_frame_number++;
#if defined(NW_HLE_TRACE) && NW_HLE_TRACE
	NWHleTrace::FrameTick(s_frame_number);
#endif
#if defined(NW_NOJIT_FRAME_SNAPSHOT) && NW_NOJIT_FRAME_SNAPSHOT
	if (NWSnapshotFrame(s_frame_number))
		GSQueueSnapshot(EmuFolders::Snapshots + "/NWFRAME-" + std::to_string(s_frame_number) + ".png", 0);
#endif
#if defined(NW_DEV_PAD_SCRIPT) && NW_DEV_PAD_SCRIPT
	NWDevPadScriptFrame(s_frame_number);
#endif

	const Common::Timer::Value now_ticks = Common::Timer::GetCurrentValue();
#if defined(NW_NOJIT_FRAME_BENCHMARK) && NW_NOJIT_FRAME_BENCHMARK
    NWStaticBenchmarkFrame(s_frame_number, now_ticks);
#endif
	const Common::Timer::Value ticks_diff = now_ticks - s_last_update_time.GetStartValue();
	const float time = Common::Timer::ConvertValueToSeconds(ticks_diff);
	if (time < UPDATE_INTERVAL)
		return;

	s_last_update_time.ResetTo(now_ticks);
	s_window_seq.fetch_add(1, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release);
	s_window_seconds = time;
	s_minimum_frame_time = std::exchange(s_minimum_frame_time_accumulator, 0.0f);
	const float unskipped = static_cast<float>(std::max<u32>(s_unskipped_frames_since_last_update, 1));
	s_average_frame_time = std::exchange(s_average_frame_time_accumulator, 0.0f) / unskipped;
	s_maximum_frame_time = std::exchange(s_maximum_frame_time_accumulator, 0.0f);
	s_fps = static_cast<float>(s_frames_since_last_update) / time;
	s_avg_vps.UpdateAvgFPS(s_fps);
	s_average_gpu_time = s_accumulated_gpu_time / unskipped;
	s_average_gpu_vs_invocations = static_cast<double>(s_accumulated_gpu_vs_invocations) / unskipped;
	s_average_gpu_ps_invocations = static_cast<double>(s_accumulated_gpu_ps_invocations) / unskipped;
	s_gpu_usage = s_accumulated_gpu_time / (time * 10.0f);
	s_accumulated_gpu_time = 0.0f;
	s_accumulated_gpu_vs_invocations = 0;
	s_accumulated_gpu_ps_invocations = 0;

	// prefer privileged register write based framerate detection, it's less likely to have false positives
	if (s_gs_privileged_register_writes_since_last_update > 0 && !EmuConfig.Gamefixes.BlitInternalFPSHack)
	{
		s_internal_fps = static_cast<float>(s_gs_privileged_register_writes_since_last_update) / time;
		s_internal_fps_method = InternalFPSMethod::GSPrivilegedRegister;
	}
	else if (s_gs_framebuffer_blits_since_last_update > 0)
	{
		s_internal_fps = static_cast<float>(s_gs_framebuffer_blits_since_last_update) / time;
		s_internal_fps_method = InternalFPSMethod::DISPFBBlit;
	}
	else
	{
		s_internal_fps = 0;
		s_internal_fps_method = InternalFPSMethod::None;
	}

	s_gs_privileged_register_writes_since_last_update = 0;
	s_gs_framebuffer_blits_since_last_update = 0;

	const u64 ticks = GetCPUTicks();
	const u64 ticks_delta = ticks - s_last_ticks;
	s_last_ticks = ticks;

	const double pct_divider =
		100.0 * (1.0 / ((static_cast<double>(ticks_delta) * static_cast<double>(Threading::GetThreadTicksPerSecond())) /
						   static_cast<double>(GetTickFrequency())));
	const double time_divider = 1000.0 * (1.0 / static_cast<double>(Threading::GetThreadTicksPerSecond())) *
								(1.0 / static_cast<double>(s_frames_since_last_update));

	const u64 cpu_time = s_cpu_thread_handle.GetCPUTime();
	const u64 gs_time = MTGS::GetThreadHandle().GetCPUTime();
	const u64 gs_back_delta = SampleGSBackThreadCPUTime();
	const u64 vu_time = THREAD_VU1 ? vu1Thread.GetThreadHandle().GetCPUTime() : 0;
	const u64 iop_delta = SampleIOPThreadCPUTime();

	const u64 cpu_delta = cpu_time - s_last_cpu_time;
	const u64 gs_delta = gs_time - s_last_gs_time;
	const u64 vu_delta = vu_time - s_last_vu_time;
	s_last_cpu_time = cpu_time;
	s_last_gs_time = gs_time;
	s_last_vu_time = vu_time;

	s_cpu_thread_usage = static_cast<double>(cpu_delta) * pct_divider;
	s_gs_thread_usage = static_cast<double>(gs_delta) * pct_divider;
	s_gs_back_thread_usage = static_cast<double>(gs_back_delta) * pct_divider;
	s_vu_thread_usage = static_cast<double>(vu_delta) * pct_divider;
	s_iop_thread_usage = static_cast<double>(iop_delta) * pct_divider;
	s_cpu_thread_time = static_cast<double>(cpu_delta) * time_divider;
	s_gs_thread_time = static_cast<double>(gs_delta) * time_divider;
	s_gs_back_thread_time = static_cast<double>(gs_back_delta) * time_divider;
	s_vu_thread_time = static_cast<double>(vu_delta) * time_divider;
	s_iop_thread_time = static_cast<double>(iop_delta) * time_divider;

	{
		IopThread::PrimeLoad load;
		load.present[IopThread::kPrimeEE] = true;
		load.busy[IopThread::kPrimeEE] = s_cpu_thread_usage;
		load.present[IopThread::kPrimeVU] = THREAD_VU1;
		load.busy[IopThread::kPrimeVU] = s_vu_thread_usage;
		load.present[IopThread::kPrimeGSFront] = true;
		load.busy[IopThread::kPrimeGSFront] = s_gs_thread_usage;
		load.present[IopThread::kPrimeGSBack] = HasGSBackThread();
		load.busy[IopThread::kPrimeGSBack] = s_gs_back_thread_usage;
		VMManager::Internal::UpdatePrimeCorePlacement(load);
	}

	for (GSSWThreadStats& thread : s_gs_sw_threads)
	{
		const u64 time = thread.handle.GetCPUTime();
		const u64 delta = time - thread.last_cpu_time;
		thread.last_cpu_time = time;
		thread.usage = static_cast<double>(delta) * pct_divider;
		thread.time = static_cast<double>(delta) * time_divider;
	}

	// Rolling perf log (uses this window's frame count before it resets).
	s_log_accum_time += time;
	s_log_accum_frames += s_frames_since_last_update;
	if (s_log_accum_time >= LOG_INTERVAL)
	{
		// The back thread only exists with GS multi-threading on, so the field is
		// omitted rather than logged as a permanent 0% in the default configuration.
		char gs_back[32] = {};
		if (HasGSBackThread())
			std::snprintf(gs_back, sizeof(gs_back), " GSB %.0f%%", s_gs_back_thread_usage);

		// The IOP thread only exists while the IOP runs concurrently, so likewise omitted otherwise.
		char iop[32] = {};
		if (HasIOPThread())
			std::snprintf(iop, sizeof(iop), " IOP %.0f%%", s_iop_thread_usage);

		if (NWDiagPeriodic::Enabled())
			NW_DIAG_LINE("PerfLog: %.1f fps | EE %.0f%% GS %.0f%%%s VU %.0f%%%s GPU %.0f%% | frame %llu",
				static_cast<float>(s_log_accum_frames) / s_log_accum_time, s_cpu_thread_usage,
				s_gs_thread_usage, gs_back, s_vu_thread_usage, iop, s_gpu_usage,
				static_cast<unsigned long long>(s_frame_number));
		s_log_accum_time = 0.0f;
		s_log_accum_frames = 0;
	}

	s_frames_since_last_update = 0;
	s_unskipped_frames_since_last_update = 0;
	s_presents_since_last_update = 0;

	s_window_seq.fetch_add(1, std::memory_order_release);

	Host::OnPerformanceMetricsUpdated();
}

void PerformanceMetrics::SetGPUTimerSupported(bool supported)
{
	s_gpu_timer_supported.store(supported, std::memory_order_relaxed);
}

bool PerformanceMetrics::HasGPUTimer()
{
	return s_gpu_timer_supported.load(std::memory_order_relaxed);
}

bool PerformanceMetrics::TryGetWindowSnapshot(WindowSnapshot* out)
{
	const u32 before = s_window_seq.load(std::memory_order_acquire);
	if (before == 0 || (before & 1))
		return false;

	WindowSnapshot snap;
	snap.sequence = before / 2;
	snap.seconds = s_window_seconds;
	snap.speed = GetSpeed();
	snap.ee_usage = s_cpu_thread_usage;
	snap.gs_usage = s_gs_thread_usage;
	snap.gs_back_usage = s_gs_back_thread_usage;
	snap.vu_usage = s_vu_thread_usage;
	snap.iop_usage = s_iop_thread_usage;
	snap.gpu_usage = s_gpu_usage;
	snap.has_gs_back_thread = HasGSBackThread();
	snap.has_iop_thread = HasIOPThread();
	snap.has_gpu_timer = HasGPUTimer();
	snap.ee_ms = static_cast<float>(s_cpu_thread_time);
	snap.gs_ms = static_cast<float>(s_gs_thread_time);
	snap.gs_back_ms = static_cast<float>(s_gs_back_thread_time);
	snap.gpu_ms = s_average_gpu_time;

	std::atomic_thread_fence(std::memory_order_acquire);
	if (s_window_seq.load(std::memory_order_relaxed) != before)
		return false;

	*out = snap;
	return true;
}

static std::atomic<u64> s_nw_present_count{0};
u64 PerformanceMetrics::GetPresentCount()
{
	return s_nw_present_count.load(std::memory_order_relaxed);
}
void PerformanceMetrics::OnGPUPresent(float gpu_time, u64 vs_invocations, u64 ps_invocations)
{
	s_nw_present_count.fetch_add(1, std::memory_order_relaxed);
#if defined(NW_DEVICE_WAIT_STATS) && NW_DEVICE_WAIT_STATS
	if (gpu_time > 0.0f)
		g_nw_gpu_us.fetch_add(static_cast<u64>(gpu_time * 1000.0f), std::memory_order_relaxed);
	g_nw_gpu_presents.fetch_add(1, std::memory_order_relaxed);
#endif
	s_last_gpu_time = gpu_time;
	s_accumulated_gpu_time += gpu_time;
	s_accumulated_gpu_vs_invocations += vs_invocations;
	s_accumulated_gpu_ps_invocations += ps_invocations;
	s_presents_since_last_update++;
}

void PerformanceMetrics::SetCPUThread(Threading::ThreadHandle thread)
{
	s_last_cpu_time = thread ? thread.GetCPUTime() : 0;
	s_cpu_thread_handle = std::move(thread);
}

void PerformanceMetrics::AdpfRegisterCallingThread()
{
#if defined(__ANDROID__)
	const int32_t tid = static_cast<int32_t>(syscall(SYS_gettid));
	std::lock_guard<std::mutex> lock(s_adpf_mutex);
	if (std::find(s_adpf_tids.begin(), s_adpf_tids.end(), tid) != s_adpf_tids.end())
		return;
	s_adpf_tids.push_back(tid);
	// The session's thread list is fixed at creation, so a newly-registered thread
	// means the current session is missing it — drop it and let the next frame
	// recreate it over the full set.
	if (s_adpf_session)
	{
		s_adpf.closeSession(s_adpf_session);
		s_adpf_session = nullptr;
	}
	s_adpf_create_failed = false;
#endif
}

void PerformanceMetrics::AdpfSetEnabled(bool enabled)
{
#if defined(__ANDROID__)
	std::lock_guard<std::mutex> lock(s_adpf_mutex);
	if (s_adpf_enabled == enabled)
		return;
	s_adpf_enabled = enabled;
	if (!enabled && s_adpf_session)
	{
		s_adpf.closeSession(s_adpf_session);
		s_adpf_session = nullptr;
	}
	if (enabled)
		s_adpf_create_failed = false; // allow the next frame to recreate
#else
	(void)enabled;
#endif
}

void PerformanceMetrics::AdpfShutdown()
{
#if defined(__ANDROID__)
	std::lock_guard<std::mutex> lock(s_adpf_mutex);
	if (s_adpf_session)
	{
		s_adpf.closeSession(s_adpf_session);
		s_adpf_session = nullptr;
	}
	s_adpf_tids.clear();
	s_adpf_create_failed = false;
	s_adpf_work_accum_ns = 0;
#endif
	s_frame_work_start = 0;
}

#if defined(__ANDROID__)
// Reports the frame's work to PerformanceHintManager. The limiter waits twice per frame, so a
// frame is two segments: the first is held in s_adpf_work_accum_ns and the pair is reported at
// the frame's last wait. `segment_open` is false when no period was open at this wait (first
// frame, or just resumed from a pause).
static void AdpfEndWorkSegment(bool segment_open, u64 segment_ticks, bool frame_end)
{
	std::lock_guard<std::mutex> lock(s_adpf_mutex);
	if (!s_adpf_enabled)
		return;
	AdpfEnsureSession();
	if (!s_adpf_session || !segment_open)
	{
		// If this is the frame's first wait, its second segment alone would under-report the
		// frame, so skip it.
		s_adpf_work_accum_ns = frame_end ? 0 : -1;
		return;
	}
	const int64_t segment_ns =
		static_cast<int64_t>((static_cast<double>(segment_ticks) * 1.0e9) / static_cast<double>(GetTickFrequency()));
	if (!frame_end)
	{
		if (s_adpf_work_accum_ns >= 0)
			s_adpf_work_accum_ns += segment_ns;
		return;
	}
	if (s_adpf_work_accum_ns < 0)
	{
		s_adpf_work_accum_ns = 0;
		return;
	}
	const int64_t work_ns = s_adpf_work_accum_ns + segment_ns;
	s_adpf_work_accum_ns = 0;
	const int64_t target = AdpfTargetNs();
	if (target > 0 && target != s_adpf_target_ns)
	{
		s_adpf.updateTarget(s_adpf_session, target);
		s_adpf_target_ns = target;
	}
	// Drop absurd outliers (savestate load, renderer recreation, debugger stall): a period several
	// times the deadline is not a real frame and would spam a spurious max-frequency demand.
	if (work_ns <= 0 || (s_adpf_target_ns > 0 && work_ns > s_adpf_target_ns * 4))
		return;
	if (s_adpf_paused)
	{
		Console.WriteLn("ADPF: reporting resumed.");
		s_adpf_paused = false;
	}
	const int ret = s_adpf.reportActual(s_adpf_session, work_ns);
	if (ret != 0 && !s_adpf_report_warned)
	{
		s_adpf_report_warned = true;
		Console.Warning("ADPF: reportActualWorkDuration returned %d — driver is ignoring the hint.", ret);
	}
}
#endif

u64 PerformanceMetrics::OnFrameWorkSegmentComplete(u64 now_ticks, bool frame_end)
{
	// Not pure CPU compute: the EE can still block behind a full MTGS queue that is itself
	// stalled on presentation, so some present-wait leaks in. The cycle-rate sampler times the
	// EE thread's GS and VU1 waits separately and subtracts them.
	const bool segment_open = (s_frame_work_start != 0);
	const u64 segment_ticks = (segment_open && now_ticks > s_frame_work_start) ? (now_ticks - s_frame_work_start) : 0;

#if defined(__ANDROID__)
	AdpfEndWorkSegment(segment_open, segment_ticks, frame_end);
#else
	(void)frame_end;
#endif

	return segment_ticks;
}

void PerformanceMetrics::OnFrameWorkBegin()
{
	s_frame_work_start = GetCPUTicks();
}

void PerformanceMetrics::OnFrameWorkPaused()
{
	// Not frame-limiting (unlimited / host-vsync / interrupted) — invalidate the period so no
	// wall-time-with-wait duration is measured.
	s_frame_work_start = 0;

#if defined(__ANDROID__)
	// Edge-log, so a tester never sees "ACTIVE" while nothing is actually being submitted.
	std::lock_guard<std::mutex> lock(s_adpf_mutex);
	if (s_adpf_session && !s_adpf_paused)
	{
		Console.WriteLn("ADPF: reporting paused (unlimited / host-vsync / interrupted) — no durations submitted.");
		s_adpf_paused = true;
	}
	s_adpf_work_accum_ns = 0;
#endif
}

u64 PerformanceMetrics::GetCPUThreadCPUTime()
{
	return s_cpu_thread_handle.GetCPUTime();
}

void PerformanceMetrics::SetGSSWThreadCount(u32 count)
{
	s_gs_sw_threads.clear();
	s_gs_sw_threads.resize(count);
}

void PerformanceMetrics::SetGSSWThread(u32 index, Threading::ThreadHandle thread)
{
	s_gs_sw_threads[index].last_cpu_time = thread ? thread.GetCPUTime() : 0;
	s_gs_sw_threads[index].handle = std::move(thread);
}

void PerformanceMetrics::SetGSBackThread(Threading::ThreadHandle thread)
{
	std::unique_lock lock(s_gs_back_thread_mutex);
	// Rebase off the incoming handle, so the first window after a GSreopen respawn measures
	// this thread's time rather than its difference against the retired thread's total.
	s_last_gs_back_time = thread ? thread.GetCPUTime() : 0;
	s_gs_back_thread_handle = std::move(thread);
}

void PerformanceMetrics::SetIOPThread(Threading::ThreadHandle thread)
{
	std::unique_lock lock(s_iop_thread_mutex);
	// Rebase off the incoming handle, so the first window after a start measures this thread's time
	// and not its difference against the retired thread's total.
	s_last_iop_time = thread ? thread.GetCPUTime() : 0;
	s_iop_thread_handle = std::move(thread);
	if (!s_iop_thread_handle)
	{
		s_iop_thread_usage = 0.0f;
		s_iop_thread_time = 0.0f;
	}
}

u64 PerformanceMetrics::GetFrameNumber()
{
	return s_frame_number;
}

PerformanceMetrics::InternalFPSMethod PerformanceMetrics::GetInternalFPSMethod()
{
	return s_internal_fps_method;
}

bool PerformanceMetrics::IsInternalFPSValid()
{
	return s_internal_fps_method != InternalFPSMethod::None;
}

float PerformanceMetrics::GetFPS()
{
	return s_fps;
}

float PerformanceMetrics::GetAvgVPS()
{
	return s_avg_vps.GetAvgFPS();
}

float PerformanceMetrics::GetInternalFPS()
{
	return s_internal_fps;
}

float PerformanceMetrics::GetSpeed()
{
	return (s_fps / VMManager::GetFrameRate()) * 100.0;
}

float PerformanceMetrics::GetAverageFrameTime()
{
	return s_average_frame_time;
}

float PerformanceMetrics::GetMinimumFrameTime()
{
	return s_minimum_frame_time;
}

float PerformanceMetrics::GetMaximumFrameTime()
{
	return s_maximum_frame_time;
}

double PerformanceMetrics::GetCPUThreadUsage()
{
	return s_cpu_thread_usage;
}

double PerformanceMetrics::GetCPUThreadAverageTime()
{
	return s_cpu_thread_time;
}

float PerformanceMetrics::GetGSThreadUsage()
{
	return s_gs_thread_usage;
}

float PerformanceMetrics::GetGSThreadAverageTime()
{
	return s_gs_thread_time;
}

bool PerformanceMetrics::HasGSBackThread()
{
	std::unique_lock lock(s_gs_back_thread_mutex);
	return static_cast<bool>(s_gs_back_thread_handle);
}

float PerformanceMetrics::GetGSBackThreadUsage()
{
	return s_gs_back_thread_usage;
}

float PerformanceMetrics::GetGSBackThreadAverageTime()
{
	return s_gs_back_thread_time;
}

float PerformanceMetrics::GetVUThreadUsage()
{
	return s_vu_thread_usage;
}

float PerformanceMetrics::GetVUThreadAverageTime()
{
	return s_vu_thread_time;
}

bool PerformanceMetrics::HasIOPThread()
{
	std::unique_lock lock(s_iop_thread_mutex);
	return static_cast<bool>(s_iop_thread_handle);
}

float PerformanceMetrics::GetIOPThreadUsage()
{
	return s_iop_thread_usage;
}

float PerformanceMetrics::GetIOPThreadAverageTime()
{
	return s_iop_thread_time;
}

u32 PerformanceMetrics::GetGSSWThreadCount()
{
	return static_cast<u32>(s_gs_sw_threads.size());
}

double PerformanceMetrics::GetGSSWThreadUsage(u32 index)
{
	return s_gs_sw_threads[index].usage;
}

double PerformanceMetrics::GetGSSWThreadAverageTime(u32 index)
{
	return s_gs_sw_threads[index].time;
}

float PerformanceMetrics::GetGPUUsage()
{
	return s_gpu_usage;
}

float PerformanceMetrics::GetGPUAverageTime()
{
	return s_average_gpu_time;
}

float PerformanceMetrics::GetLastGPUTime()
{
	return s_last_gpu_time;
}

double PerformanceMetrics::GetGPUAverageVSInvocations()
{
	return s_average_gpu_vs_invocations;
}

double PerformanceMetrics::GetGPUAveragePSInvocations()
{
	return s_average_gpu_ps_invocations;
}

const PerformanceMetrics::FrameTimeHistory& PerformanceMetrics::GetFrameTimeHistory()
{
	return s_frame_time_history;
}

u32 PerformanceMetrics::GetFrameTimeHistoryPos()
{
	return s_frame_time_history_pos;
}
