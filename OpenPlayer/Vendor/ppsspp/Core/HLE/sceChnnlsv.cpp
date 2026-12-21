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

#include <mutex>

#include "Core/MemMapHelpers.h"
#include "Core/HLE/HLE.h"
#include "Core/HLE/FunctionWrappers.h"

#include "Core/HLE/sceChnnlsv.h"
#include "Core/HLE/sceKernel.h"
#include "Core/HLE/ErrorCodes.h"

static KirkState g_kirk;

KirkState *__ChnnlsvKirkState() {
	return &g_kirk;
}

// The savedata IO thread uses these through the sceSd functions below, while the game can call them
// (and the kirk ones) on the emulator thread.
static std::mutex g_lock;

static int sceSdUnavailable() {
	return hleLogError(Log::sceMisc, SCE_KERNEL_ERROR_ERROR, "no save data encryption in this build");
}

const HLEFunction sceChnnlsv[] =
{
	{0XE7833020, &WrapI_V<sceSdUnavailable>,         "sceSdSetIndex",       'i', ""     },
	{0XF21A1FCA, &WrapI_V<sceSdUnavailable>,         "sceSdRemoveValue",    'i', ""     },
	{0XC4C494F8, &WrapI_V<sceSdUnavailable>,         "sceSdGetLastIndex",   'i', ""     },
	{0XABFDFC8B, &WrapI_V<sceSdUnavailable>,         "sceSdCreateList",     'i', ""     },
	{0X850A7FA1, &WrapI_V<sceSdUnavailable>,         "sceSdSetMember",      'i', ""     },
	{0X21BE78B4, &WrapI_V<sceSdUnavailable>,         "sceSdCleanList",      'i', ""     },
};


void Register_sceChnnlsv()
{
	RegisterHLEModule("sceChnnlsv", ARRAY_SIZE(sceChnnlsv), sceChnnlsv);
	kirk_init(&g_kirk);
}

// The below functions don't really belong to sceKernelSemaphore. They are the core crypto functionality,
// exposed through the confusingly named "sceUtilsBufferCopyWithRange" name, which Sony placed in the
// not-at-all-suspicious "semaphore" library, which has nothing to do with semaphores.

static u32 sceUtilsBufferCopyWithRange(u32 outAddr, int outSize, u32 inAddr, int inSize, int cmd) {
	u8 *outAddress = Memory::IsValidRange(outAddr, outSize) ? Memory::GetPointerWriteUnchecked(outAddr) : nullptr;
	u8 *inAddress = Memory::IsValidRange(inAddr, inSize) ? Memory::GetPointerWriteUnchecked(inAddr) : nullptr;
	std::lock_guard<std::mutex> guard(g_lock);
	int temp = kirk_sceUtilsBufferCopyWithRange(&g_kirk, outAddress, outSize, inAddress, inSize, cmd);
	if (temp != 0) {
		ERROR_LOG(Log::sceKernel, "hleUtilsBufferCopyWithRange: Failed with %d", temp);
	}
	return hleNoLog(0);
}

// Note sure what difference there is between this and sceUtilsBufferCopyWithRange.
static int sceUtilsBufferCopyByPollingWithRange(u32 outAddr, int outSize, u32 inAddr, int inSize, int cmd) {
	u8 *outAddress = Memory::IsValidRange(outAddr, outSize) ? Memory::GetPointerWriteUnchecked(outAddr) : nullptr;
	u8 *inAddress = Memory::IsValidRange(inAddr, inSize) ? Memory::GetPointerWriteUnchecked(inAddr) : nullptr;
	std::lock_guard<std::mutex> guard(g_lock);
	return hleNoLog(kirk_sceUtilsBufferCopyWithRange(&g_kirk, outAddress, outSize, inAddress, inSize, cmd));
}

const HLEFunction semaphore[] = {
	{0x4C537C72, &WrapU_UIUII<sceUtilsBufferCopyWithRange>,          "sceUtilsBufferCopyWithRange",                   'x', "xixii" },
	{0x77E97079, &WrapI_UIUII<sceUtilsBufferCopyByPollingWithRange>, "sceUtilsBufferCopyByPollingWithRange",          'i', "xixii"  },
};

void Register_semaphore() {
	RegisterHLEModule("semaphore", ARRAY_SIZE(semaphore), semaphore);
}
