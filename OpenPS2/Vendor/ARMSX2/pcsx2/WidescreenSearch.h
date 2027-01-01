// SPDX-FileCopyrightText: 2026 NW-Emuji
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <string>

namespace WidescreenSearch
{
	enum class State : u8
	{
		Idle,
		Waiting,
		Testing,
		Found,
		NotFound,
		Moving,
		Failed,
		FoundCropped,
	};

	struct Status
	{
		State state;
		u32 tested;
		u32 total;
	};

	void Start();
	void Cancel();
	Status GetStatus();
	std::string GetPatchPath(const std::string& serial, u32 crc);

	void OnVSync();
}
