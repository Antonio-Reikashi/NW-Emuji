// SPDX-FileCopyrightText: 2026 NW-Emuji
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class BIOSLoadResult;

namespace EmujiBios
{
	bool IsSelected();

	BIOSLoadResult LoadBiosOrStub(std::string* path_out);

	void OnDiscIdentified(const std::string& serial, const std::string& video_mode);

	extern bool g_active;
	inline bool IsActive() { return g_active; }

	void Syscall();

	bool HandleIopSyscallActive();
#if defined(NW_EMUJI_BIOS_SIF1_DRAIN) && NW_EMUJI_BIOS_SIF1_DRAIN
	void Sif1Completed();
#endif
	inline bool HandleIopSyscall() { return g_active && HandleIopSyscallActive(); }

	bool BootEntryReached();

	bool SaveState(std::vector<std::uint8_t>* out, std::string* error);
	bool StageState(const std::uint8_t* data, std::size_t size, std::string* error);
	void CommitState();
	void DiscardStagedState();

	extern bool g_step_trace;
	void TraceStep(unsigned pc, unsigned code);
}
