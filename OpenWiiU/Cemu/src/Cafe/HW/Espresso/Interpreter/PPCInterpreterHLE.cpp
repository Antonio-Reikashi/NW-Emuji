#include "../PPCState.h"
#include "PPCInterpreterInternal.h"
#include "PPCInterpreterHelper.h"

#ifdef NW_WIIU_HOST
void NWLab_HleName(sint32 index, const std::string& name);
extern std::atomic<uint64> NWLab_HleCounts[0x4000];
#endif
std::unordered_set<std::string> s_unsupportedHLECalls;

void PPCInterpreter_handleUnsupportedHLECall(PPCInterpreter_t* hCPU)
{
	const char* libFuncName = (char*)memory_getPointerFromVirtualOffset(hCPU->instructionPointer + 8);
	std::string tempString = fmt::format("Unsupported lib call: {}", libFuncName);
	if (s_unsupportedHLECalls.find(tempString) == s_unsupportedHLECalls.end())
	{
		cemuLog_log(LogType::UnsupportedAPI, "{}", tempString);
		s_unsupportedHLECalls.emplace(tempString);
	}
	hCPU->gpr[3] = 0;
	PPCInterpreter_nextInstruction(hCPU);
}

static constexpr size_t HLE_TABLE_CAPACITY = 0x4000;
HLECALL s_ppcHleTable[HLE_TABLE_CAPACITY]{};
sint32 s_ppcHleTableWriteIndex = 0;
std::mutex s_ppcHleTableMutex;
#ifdef NW_WIIU_HOST
std::string s_ppcHleNames[HLE_TABLE_CAPACITY];

const char* PPCInterpreter_getHLEName(HLEIDX funcIndex)
{
	if (funcIndex < 0 || funcIndex >= s_ppcHleTableWriteIndex)
		return "";
	return s_ppcHleNames[funcIndex].c_str();
}

sint32 PPCInterpreter_getHLETable(HLECALL* out, sint32 capacity)
{
	std::unique_lock _l(s_ppcHleTableMutex);
	sint32 n = std::min(s_ppcHleTableWriteIndex, capacity);
	for (sint32 i = 0; i < n; i++)
		out[i] = s_ppcHleTable[i];
	return s_ppcHleTableWriteIndex;
}

void PPCInterpreter_setHLETable(const HLECALL* table, const std::string* names, sint32 count)
{
	std::unique_lock _l(s_ppcHleTableMutex);
	cemu_assert(count >= 0 && count <= (sint32)HLE_TABLE_CAPACITY);
	for (sint32 i = 0; i < (sint32)HLE_TABLE_CAPACITY; i++)
	{
		s_ppcHleTable[i] = i < count ? table[i] : nullptr;
		s_ppcHleNames[i] = i < count ? names[i] : std::string();
		if (i < count)
			NWLab_HleName(i, names[i]);
	}
	s_ppcHleTableWriteIndex = count;
}
#endif

HLEIDX PPCInterpreter_registerHLECall(HLECALL hleCall, std::string hleName)
{
	std::unique_lock _l(s_ppcHleTableMutex);
	if (s_ppcHleTableWriteIndex >= HLE_TABLE_CAPACITY)
	{
		cemuLog_log(LogType::Force, "HLE table is full");
		cemu_assert(false);
	}
	for (sint32 i = 0; i < s_ppcHleTableWriteIndex; i++)
	{
		if (s_ppcHleTable[i] == hleCall)
		{
			return i;
		}
	}
	cemu_assert(s_ppcHleTableWriteIndex < HLE_TABLE_CAPACITY);
	s_ppcHleTable[s_ppcHleTableWriteIndex] = hleCall;
#ifdef NW_WIIU_HOST
	NWLab_HleName(s_ppcHleTableWriteIndex, hleName);
	s_ppcHleNames[s_ppcHleTableWriteIndex] = hleName;
#endif
	HLEIDX funcIndex = s_ppcHleTableWriteIndex;
	s_ppcHleTableWriteIndex++;
	return funcIndex;
}

HLECALL PPCInterpreter_getHLECall(HLEIDX funcIndex)
{
	if (funcIndex < 0 || funcIndex >= HLE_TABLE_CAPACITY)
		return nullptr;
	return s_ppcHleTable[funcIndex];
}

std::mutex s_hleLogMutex;

void PPCInterpreter_virtualHLE(PPCInterpreter_t* hCPU, unsigned int opcode)
{
	uint32 hleFuncId = opcode & 0xFFFF;
	if (hleFuncId == 0xFFD0) [[unlikely]]
	{
		s_hleLogMutex.lock();
		PPCInterpreter_handleUnsupportedHLECall(hCPU);
		s_hleLogMutex.unlock();
	}
	else
	{
		// os lib function
		auto hleCall = PPCInterpreter_getHLECall(hleFuncId);
#ifdef NW_WIIU_HOST
		NWLab_HleCounts[hleFuncId & 0x3FFF].fetch_add(1, std::memory_order_relaxed);
		if (hCPU->nwCallbackDepth == 0)
			hCPU->nwHleEntrySp = hCPU->gpr[1];
#endif
		cemu_assert(hleCall);
		hleCall(hCPU);
	}
}