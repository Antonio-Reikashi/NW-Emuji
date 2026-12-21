// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Common/File/Path.h"
#include "Common/Log.h"
#include "Common/System/OSD.h"
#include "Common/System/System.h"
#include "Common/UI/Screen.h"
#include "Common/UI/ScreenManager.h"
#include "Core/SaveState.h"
#include "Core/System.h"
#include "UI/EmuScreen.h"

#include <string_view>

extern "C" void NWPSPHostGameEnded(void);
extern "C" bool NWPSPHostAcceptsBoot(const char *path);

namespace {

class NWPSPHostIdleScreen : public Screen {
public:
	explicit NWPSPHostIdleScreen(bool afterGame) : afterGame_(afterGame) {}

	const char *tag() const override { return "NWHostIdle"; }
	bool isTopLevel() const override { return true; }
	ScreenRenderRole renderRole(bool isTop) const override { return ScreenRenderRole::CAN_BE_BACKGROUND; }
	ScreenRenderFlags render(ScreenRenderMode mode) override { return ScreenRenderFlags::NONE; }
	bool touch(const TouchInput &touch) override { return false; }
	bool key(const KeyInput &key) override { return false; }
	void axis(const AxisInput &axis) override {}

	void update() override {
		UpdateUIState(UISTATE_MENU);
		if (afterGame_) {
			afterGame_ = false;
			NWPSPHostGameEnded();
		}
	}

	void sendMessage(UIMessage message, const char *value) override {
		if (message == UIMessage::REQUEST_GAME_BOOT && value && *value) {
			if (!NWPSPHostAcceptsBoot(value)) {
				WARN_LOG(Log::Loader, "Ignoring a boot request the host did not make for this game: %s", value);
				return;
			}
			screenManager()->switchScreen(new EmuScreen(Path(value)));
		}
	}

private:
	bool afterGame_;
};

}

Screen *NWPSPCreateHostIdleScreen(bool afterGame) {
	return new NWPSPHostIdleScreen(afterGame);
}

void ShowMessageAfterSaveStateAction(SaveState::Status status, std::string_view message, std::string_view metadata) {
	if (!message.empty()) {
		g_OSD.Show(status == SaveState::Status::SUCCESS ? OSDType::MESSAGE_SUCCESS : OSDType::MESSAGE_ERROR,
			message, metadata, status == SaveState::Status::SUCCESS ? 2.0 : 5.0, "savestateaction");
	}
}
