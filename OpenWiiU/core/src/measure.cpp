// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/HW/Espresso/Interpreter/PPCInterpreterInternal.h"
#include "Cafe/HW/Latte/Core/Latte.h"
#include "Cafe/HW/Latte/Core/LatteShaderCache.h"

extern "C" int thread_selfcounts(int type, void* buf, size_t nbytes);

namespace
{
	std::atomic<uint64> s_coreCycles[4];
	std::atomic<uint64> s_coreInstructions[4];
}

void NWMeasure_SliceEnd(PPCInterpreter_t* hCPU)
{
	uint64 c[2]{};
	thread_selfcounts(1, c, sizeof(c));
	s_coreCycles[PPCInterpreter_getCoreIndex(hCPU) & 3].store(c[1], std::memory_order_relaxed);
	s_coreInstructions[PPCInterpreter_getCoreIndex(hCPU) & 3].store(c[0], std::memory_order_relaxed);
}

extern "C" __attribute__((visibility("default"))) void wiiuc_dev_counters(uint64_t cycles[3], uint64_t* guestFrames)
{
	for (int i = 0; i < 3; i++)
		cycles[i] = s_coreCycles[i].load(std::memory_order_relaxed);
	*guestFrames = LatteGPUState.frameCounter;
}

namespace coreinit { extern std::atomic<uint64> g_nwYieldCalls[3], g_nwYieldWaits[3]; }

extern "C" __attribute__((visibility("default"))) void wiiuc_dev_yields(uint64_t calls[3], uint64_t waits[3])
{
	for (int i = 0; i < 3; i++)
	{
		calls[i] = coreinit::g_nwYieldCalls[i].load(std::memory_order_relaxed);
		waits[i] = coreinit::g_nwYieldWaits[i].load(std::memory_order_relaxed);
	}
}

extern "C" __attribute__((visibility("default"))) void wiiuc_dev_instructions(uint64_t instructions[3])
{
	for (int i = 0; i < 3; i++)
		instructions[i] = s_coreInstructions[i].load(std::memory_order_relaxed);
}

extern "C" __attribute__((visibility("default"))) void wiiuc_dev_shaders(uint64_t out[7])
{
	auto& ps = g_nwShaderPlayStats;
	out[0] = ps.pipelineMisses.load(std::memory_order_relaxed);
	out[1] = ps.pipelineSync.load(std::memory_order_relaxed);
	out[2] = ps.syncMicros.load(std::memory_order_relaxed);
	out[3] = ps.syncMaxMicros.load(std::memory_order_relaxed);
	out[4] = ps.shaderMisses.load(std::memory_order_relaxed);
	out[5] = ps.skippedDraws.load(std::memory_order_relaxed);
	out[6] = ps.framesWithSkips.load(std::memory_order_relaxed);
}
