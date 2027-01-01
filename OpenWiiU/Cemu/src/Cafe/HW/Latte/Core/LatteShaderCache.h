#pragma once

uint32 LatteShaderCache_getShaderCacheExtraVersion(uint64 titleId);
uint32 LatteShaderCache_getPipelineCacheExtraVersion(uint64 titleId);
#ifdef NW_WIIU_CORE
struct NWShaderPlayStats
{
	std::atomic<uint64> pipelineMisses{0};
	std::atomic<uint64> pipelineSync{0};
	std::atomic<uint64> syncMicros{0};
	std::atomic<uint64> syncMaxMicros{0};
	std::atomic<uint64> shaderMisses{0};
	std::atomic<uint64> skippedDraws{0};
	std::atomic<uint64> framesWithSkips{0};
};
extern NWShaderPlayStats g_nwShaderPlayStats;
extern std::atomic<bool> g_nwSkipShaderPreparation;
extern std::atomic<int> g_nwShaderStage;
extern std::atomic<int> g_nwPrepareCapSeconds;
extern std::atomic<bool> g_nwPreparationDone;
bool NWHost_PreparationStopped();
#endif
