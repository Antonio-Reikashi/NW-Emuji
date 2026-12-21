// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <atomic>
#include <string>
#include <cstdint>

namespace nwhost
{
	struct Screen
	{
		std::atomic<void*> layer{nullptr};
		std::atomic<int> width{0}, height{0};
		std::atomic<float> scale{1.0f};
		std::atomic<bool> shown{false};
	};
	extern Screen g_screens[2];

	struct Input
	{
		std::atomic<uint32_t> buttons{0};
		std::atomic<float> lx{0}, ly{0}, rx{0}, ry{0};
		std::atomic<bool> touch{false};
		std::atomic<float> tx{0}, ty{0};
		std::atomic<float> acc[3]{{0}, {-1}, {0}};
		std::atomic<float> gyro[3]{{0}, {0}, {0}};
		std::atomic<float> vibration{0};
	};
	extern Input g_input;

	void AudioSetMuted(bool muted);
	void AudioSetFast(bool fast);
	void AudioSetPaused(bool paused);
	void AudioSetVolume(int volume);

	void Log(int level, const std::string& text);
	extern std::atomic<int> g_logLevel;

	void OnFramePresented();
}
