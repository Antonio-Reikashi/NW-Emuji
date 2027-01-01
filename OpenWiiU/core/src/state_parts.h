// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <string>
#include <vector>
#include "state_file.h"

namespace nwstates
{
	struct MemoryStats
	{
		uint64_t mapped;
		uint64_t untouched;
		uint64_t saved;
		uint64_t queryMismatch;
	};
	struct GpuBlob
	{
		std::vector<uint8_t> registers, record;
	};
	struct AudioBlob
	{
		bool ready;
		std::vector<uint8_t> raw;
		std::vector<std::vector<uint32_t>> lists;
	};
	void SaveAudio(StateWriter& w);
	bool ReadAudio(StateReader& r, AudioBlob& out);
	void RestoreAudio(const AudioBlob& in);
	void SaveGpu(StateWriter& w);
	bool ReadGpu(StateReader& r, GpuBlob& out);
	void RestoreGpu(const GpuBlob& in);
	void SaveMemory(StateWriter& w, MemoryStats& stats);
	bool LoadMemory(StateReader& r, std::string& why);
}
