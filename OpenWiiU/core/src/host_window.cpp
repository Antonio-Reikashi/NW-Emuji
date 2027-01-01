// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "WindowSystem.h"
#include "config/LaunchSettings.h"
#include "host.h"

std::atomic_bool g_isGPUInitFinished = false;
extern "C" const char g_fontawesome_data[] = {0};
extern "C" const int g_fontawesome_size = 0;

void requireConsole() {}

namespace nwhost
{
	Screen g_screens[2];
}

namespace WindowSystem
{
	static WindowInfo s_info;

	void ShowErrorDialog(std::string_view message, std::string_view title, std::optional<ErrorCategory>)
	{
		nwhost::Log(0, fmt::format("{} {}", title, message));
	}
	void Create() {}
	WindowInfo& GetWindowInfo() { return s_info; }
	void UpdateWindowTitles(bool, bool, double) {}
	void GetWindowSize(int& w, int& h)
	{
		w = nwhost::g_screens[0].width.load();
		h = nwhost::g_screens[0].height.load();
	}
	void GetPadWindowSize(int& w, int& h)
	{
		w = nwhost::g_screens[1].width.load();
		h = nwhost::g_screens[1].height.load();
	}
	void GetWindowPhysSize(int& w, int& h) { GetWindowSize(w, h); }
	void GetPadWindowPhysSize(int& w, int& h) { GetPadWindowSize(w, h); }
	double GetWindowDPIScale() { return 1.0; }
	double GetPadDPIScale() { return 1.0; }
	bool IsPadWindowOpen() { return nwhost::g_screens[1].shown.load(std::memory_order_relaxed); }
	bool IsKeyDown(uint32) { return false; }
	bool IsKeyDown(PlatformKeyCodes) { return false; }
	std::string GetKeyCodeName(uint32) { return {}; }
	bool InputConfigWindowHasFocus() { return false; }
	void NotifyGameLoaded() {}
	void NotifyGameExited() {}
	void RefreshGameList() {}
	bool IsFullScreen() { return true; }
	void CaptureInput(const ControllerState&, const ControllerState&) {}
}

std::optional<int> LaunchSettings::HandleCommandline(const std::vector<std::wstring>&) { return std::nullopt; }
std::optional<int> LaunchSettings::HandleCommandline(int argc, char* argv[])
{
	s_force_multicore_interpreter = true;
	s_force_interpreter = false;
	s_forward_console_logging = false;
	for (int i = 1; i < argc; i++)
		if (std::string_view(argv[i]) == "--verbose")
			s_verbose = true;
	return std::nullopt;
}
