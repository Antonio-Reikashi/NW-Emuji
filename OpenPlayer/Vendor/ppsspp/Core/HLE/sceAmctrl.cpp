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

// amctrl.prx's PGD MAC and cipher functions, which the POPS manager uses on a store PS1 game's disc.
// libkirk's amctrl.c reimplements the module, and its MAC_KEY and CIPHER_KEY have the layout of the
// contexts callers keep in their memory, so they're used in place.

#include "ext/libkirk/amctrl.h"

#include "Core/Debugger/MemBlockInfo.h"
#include "Core/HLE/HLE.h"
#include "Core/HLE/FunctionWrappers.h"
#include "Core/HLE/sceAmctrl.h"
#include "Core/HLE/sceChnnlsv.h"
#include "Core/MemMap.h"


static int Hle_sceDrmBBUnavailable() {
	return hleLogError(Log::sceKernel, -1, "no DRM BB in this build");
}

const HLEFunction sceAmctrl_driver[] = {
	{ 0x525B8218, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBMacInit",      'i', "", HLE_KERNEL_SYSCALL },
	{ 0x58163FBE, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBMacUpdate",    'i', "", HLE_KERNEL_SYSCALL },
	{ 0xEF95A213, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBMacFinal",     'i', "", HLE_KERNEL_SYSCALL },
	{ 0xF5186D8E, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBMacFinal2",    'i', "", HLE_KERNEL_SYSCALL },
	{ 0x1CCB66D2, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBCipherInit",   'i', "", HLE_KERNEL_SYSCALL },
	{ 0x0785C974, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBCipherUpdate", 'i', "", HLE_KERNEL_SYSCALL },
	{ 0x9951C50F, &WrapI_V<Hle_sceDrmBBUnavailable>, "sceDrmBBCipherFinal",  'i', "", HLE_KERNEL_SYSCALL },
};


void Register_sceAmctrl_driver() {
	RegisterHLEModule("sceAmctrl_driver", ARRAY_SIZE(sceAmctrl_driver), sceAmctrl_driver);
}
