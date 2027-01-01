// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <string>

struct OSThread_t;

namespace nwstates
{
	enum class ThreadKind
	{
		NotStarted,
		AtSafepoint,
		InWait,
		InServiceLoop,
		Exited,
		Completed,
		Busy
	};

	struct QuiesceStats
	{
		uint32_t freezeUs;
		uint32_t settleRetries;
		uint32_t kinds[7];
	};

	struct CanonStats
	{
		uint32_t waits;
		uint32_t timed;
		uint32_t services;
		uint32_t completed;
	};

	struct SaveStats
	{
		uint32_t quiesceUs, collectUs, writeUs, frozenUs, totalUs, threads;
		uint64_t rawBytes, fileBytes, memSaved, memMapped;
		uint32_t openFiles;
		uint64_t memQueryMismatch;
		CanonStats canon;
	};

	struct LoadStats
	{
		uint32_t verifyUs, quiesceUs, restoreUs, totalUs;
		uint32_t warnings, filesNotReopened;
	};

	int SaveState(const std::string& path, SaveStats& stats, std::string& why, bool keepFrozen = false);
	int LoadState(const std::string& path, LoadStats& stats, std::string& why, bool keepFrozen = false);
	int CompareStates(const std::string& a, const std::string& b, std::string& report);
	ThreadKind ClassifyThread(OSThread_t* thread, std::string* desc);
	int Quiesce(uint32_t timeoutMs, std::string& why, QuiesceStats& stats);
	void Resume();
	bool IsFrozen();
}
