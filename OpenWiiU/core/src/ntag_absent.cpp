// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/OS/RPL/COSModule.h"

namespace
{
	constexpr sint32 kSuccess = 0;
	constexpr sint32 kInvalidState = -0x3E6;
	constexpr sint32 kNoTag = -0x3E5;

	void Success(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, kSuccess); }
	void IsInit(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, 1); }
	void Nothing(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, 0); }
	void InvalidState(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, kInvalidState); }
	void NoTag(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, kNoTag); }

	class TaglessLibrary : public COSModule
	{
	public:
		std::string_view GetName() override { return "ntag"; }
		void RPLMapped() override
		{
			for (const char* name : {"NTAGInit", "NTAGInitEx", "NTAGShutdown"})
				osLib_addFunction("ntag", name, Success);
			osLib_addFunction("ntag", "NTAGIsInit", IsInit);
			for (const char* name : {"NTAGProc", "NTAGSetFormatSettings", "NTAGSetTagDetectCallback"})
				osLib_addFunction("ntag", name, Nothing);
			osLib_addFunction("ntag", "NTAGAbort", InvalidState);
			for (const char* name : {"NTAGRead", "NTAGWrite", "NTAGFormat"})
				osLib_addFunction("ntag", name, NoTag);
		}
	};
}

namespace ntag
{
	COSModule* GetModule()
	{
		static TaglessLibrary s_module;
		return &s_module;
	}
}
