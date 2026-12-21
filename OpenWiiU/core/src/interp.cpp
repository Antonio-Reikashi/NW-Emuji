// SPDX-License-Identifier: MPL-2.0
#define NWCI_NS nwci
#define NWLAB_NOCOUNT 1
#include "cached_interp_impl.h"
#include "nw_idle.h"

bool g_nwIdleSleep = true;
std::atomic<uint32_t> g_nwSpeed{1};
NWIdleWaker g_nwGpuWork;
NWIdleWaker g_nwCpuWork;
bool g_nwHleChain = true;
bool g_nwFastTime = false;
bool g_nwPollSleep = false;
bool g_nwHleInline = true;
bool g_nwPreciseWait = true;
bool g_nwSideExits = false;
bool g_nwSuperInstr = false;

std::atomic<uint64> NWLab_HleCounts[0x4000];

namespace
{
	bool s_hleInlineable[0x4000];
}

void NWLab_HleName(sint32 index, const std::string& name)
{
	if (index < 0 || index >= 0x4000)
		return;
	static const char* const getters[] = {"coreinit.OSGetTime", "coreinit.OSGetSystemTime", "coreinit.OSGetTick",
		"coreinit.OSGetCurrentThread", "coreinit.OSGetThreadSpecific", "coreinit.OSGetCoreId", "coreinit.OSGetSystemInfo",
		"coreinit.OSYieldThread"};
	for (const char* g : getters)
		if (name == g)
			s_hleInlineable[index] = true;
}

bool NWLab_HleInlineable(uint32 id)
{
	return id < 0x4000 && s_hleInlineable[id];
}

void NWCachedInterp_InvalidateRange(uint32 startAddr, uint32 endAddr)
{
	nwci::InvalidateRange(startAddr, endAddr);
}

#ifdef NW_WIIU_MEASURE
void NWMeasure_SliceEnd(PPCInterpreter_t* hCPU);
#endif

void NWLab_RunSlice(PPCInterpreter_t* hCPU)
{
	nwci::RunSlice(hCPU);
#ifdef NW_WIIU_MEASURE
	NWMeasure_SliceEnd(hCPU);
#endif
}

#include "host.h"
void LabStats_OnGuestLine(const char* text, int len)
{
	nwhost::Log(3, std::string(text, (size_t)std::max(len, 0)));
}
