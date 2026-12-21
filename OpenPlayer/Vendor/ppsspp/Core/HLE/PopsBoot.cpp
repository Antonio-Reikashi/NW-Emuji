// Copyright (c) 2012- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

// PS1 EBOOTs, run by the firmware's own POPS manager (popsman.prx) and emulator (pops_0Xg.prx).
// This stands in for the parts of the POPS boot PPSSPP doesn't run: the kernel's init, and the
// Media Engine the manager's ME loop runs on. See docs/POPS.md.

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

#include "zlib.h"
#include "ext/libkirk/amctrl.h"

#include "Common/Serialize/Serializer.h"
#include "Common/Data/Text/I18n.h"
#include "Common/Serialize/SerializeFuncs.h"
#include "Core/CoreTiming.h"
#include "Core/Debugger/MemBlockInfo.h"
#include "Core/ELF/PBPReader.h"
#include "Core/ELF/PrxDecrypter.h"
#include "Core/FileSystems/MetaFileSystem.h"
#include "Core/HLE/FunctionWrappers.h"
#include "Core/HLE/HLE.h"
#include "Core/HLE/ErrorCodes.h"
#include "Core/HLE/HLEHelperThread.h"
#include "Core/HLE/PopsBoot.h"
#include "Core/HLE/sceChnnlsv.h"
#include "Core/HLE/sceKernelMemory.h"
#include "Core/HLE/sceKernelModule.h"
#include "Core/HLE/sceKernelThread.h"
#include "Core/HW/PopsMMIO.h"
#include "Core/Loaders.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MIPS/MIPSCodeUtils.h"
#include "Core/MIPS/MIPSTables.h"
#include "Core/MemMap.h"
#include "Core/MemMapHelpers.h"
#include "Core/Screenshot.h"
#include "Core/System.h"
#include "GPU/GPU.h"
#include "GPU/GPUCommon.h"


void __PopsBootInit() {}
void __PopsBootShutdown() {}

bool PopsBootActive() {
	return false;
}

void __PopsBootDoState(PointerWrap &p) {
	auto s = p.Section("PopsBoot", 0, 3);
	if (!s) {
		return;
	}
	bool boot = false;
	bool converted = false;
	u32 initPath = 0;
	bool hasInitThread = false;
	int layout = 0;
	u32 imageLoadState = 0;
	Do(p, boot);
	Do(p, converted);
	Do(p, initPath);
	Do(p, hasInitThread);
	if (boot || hasInitThread) {
		p.SetError(p.ERROR_FAILURE);
		return;
	}
	if (s >= 2) {
		Do(p, layout);
	}
	if (s >= 3) {
		Do(p, imageLoadState);
	}
}

void __PopsBootLoadModules() {}

bool __PopsBootStartInit(FileLoader *pbp, const std::string &gamePath, std::string *error) {
	auto er = GetI18NCategory(I18NCat::ERRORS);
	*error = er->T("UnencryptedSoftwareOnly", "This version accepts only unencrypted software.");
	return false;
}

void __PopsBootPatchEmulator(u32 textAddr, u32 textSize, u32 decodeStub) {}
void __PopsBootSetVersionKeyFunc(u32 func) {}

static int __PopsUnavailable() {
	return hleLogError(Log::sceKernel, SCE_KERNEL_ERROR_UNSUPPORTED_PRX_TYPE, "no POPS in this build");
}

const HLEFunction PopsBootCalls[] = {
	{ 0x13370006, &WrapI_V<__PopsUnavailable>, "__PopsDeflateDecompress", 'i', "" },
	{ 0x13370007, &WrapI_V<__PopsUnavailable>, "__PopsGetVersionKey",     'i', "" },
	{ 0x13370008, &WrapI_V<__PopsUnavailable>, "__PopsReadIcon0",         'i', "" },
	{ 0x13370009, &WrapI_V<__PopsUnavailable>, "__PopsImageLoadRow",      'i', "" },
};

void Register_PopsBootCalls() {
	RegisterHLEModule("PopsBootCalls", ARRAY_SIZE(PopsBootCalls), PopsBootCalls);
}

