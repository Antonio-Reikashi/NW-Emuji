// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ImGui/FullscreenUI.h"
#include "ImGui/FullscreenUIShot.h"
#include "SaveState.h"
#include "MTGS.h"

#include <cstdio>

namespace FullscreenUI
{
	bool Initialize() { return false; }
	bool IsInitialized() { return false; }
	void ReloadSvgResources() {}
	bool HasActiveWindow() { return false; }
	void CheckForConfigChanges(const Pcsx2Config&) {}
	void OnVMStarted() {}
	void OnVMDestroyed() {}
	void OnVMResumed() {}
	void GameChanged(std::string, std::string, std::string, u32, u32) {}
	void OpenPauseMenu() {}
	bool OpenAchievementsWindow() { return false; }
	bool OpenLeaderboardsWindow() { return false; }

	void ReportStateLoadError(const std::string& message, std::optional<s32> slot, bool backup)
	{
		MTGS::RunOnGSThread([message, slot, backup]() { SaveState_ReportLoadErrorOSD(message, slot, backup); });
	}

	void ReportStateSaveError(const std::string& message, std::optional<s32> slot)
	{
		MTGS::RunOnGSThread([message, slot]() { SaveState_ReportSaveErrorOSD(message, slot); });
	}

	bool IsAchievementsWindowOpen() { return false; }
	bool IsLeaderboardsWindowOpen() { return false; }
	void ReturnToPreviousWindow() {}
	void ReturnToMainWindow() {}
	void SetStandardSelectionFooterText(bool) {}
	void LocaleChanged() {}
	void GamepadLayoutChanged() {}
	void PreferEnglishGameListChanged() {}
	void Shutdown(bool) {}
	void Render() {}
	void InvalidateCoverCache() {}

	TinyString TimeToPrintableString(time_t t)
	{
		struct tm lt = {};
		localtime_r(&t, &lt);
		TinyString ret;
		std::strftime(ret.data(), ret.buffer_size(), "%c", &lt);
		ret.update_size();
		return ret;
	}

	bool CreateHardDriveWithProgress(const std::string&, int, bool) { return false; }
	void CancelAllHddOperations() {}

	bool OpenPageByName(std::string_view, std::string* error)
	{
		if (error)
			*error = "no fullscreen UI in this build";
		return false;
	}

	std::string PageNames() { return {}; }
}

namespace FullscreenUIShot
{
	bool HandlePineCommand(u8, const u8*, u32, u32*, std::string*) { return false; }
}

#include "discord_rpc.h"

extern "C" {
void Discord_Initialize(const char*, DiscordEventHandlers*, int, const char*) {}
void Discord_Shutdown(void) {}
void Discord_RunCallbacks(void) {}
void Discord_UpdatePresence(const DiscordRichPresence*) {}
void Discord_ClearPresence(void) {}
}
