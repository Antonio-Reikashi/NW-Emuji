#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path

HOST = '#if defined(NW_HOST_FRONTEND)\n'
NOT_HOST = '#if !defined(NW_HOST_FRONTEND)\n'


def _read(path):
    with path.open(newline='') as file:
        return file.read()


def _write(path, text):
    with path.open('w', newline='') as file:
        file.write(text)


def _block(text, start, end):
    assert text.count(start) == 1, 'anchor not unique: ' + start
    first = text.rindex('\n', 0, text.index(start)) + 1
    last = text.index(end, text.index(start)) + len(end)
    last = text.index('\n', last - 1) + 1 if not end.endswith('\n') else last
    return first, last


def upstream_only(text, start, end):
    first, last = _block(text, start, end)
    return text[:first] + NOT_HOST + text[first:last] + '#endif\n' + text[last:]


def host_instead(text, start, end, host):
    first, last = _block(text, start, end)
    return text[:first] + HOST + host + '#else\n' + text[first:last] + '#endif\n' + text[last:]


def replace_all(text, old, new, count):
    assert text.count(old) == count, f'expected {count} x {old!r}'
    return text.replace(old, new)


EMU_HELPERS = '''
#if defined(NW_HOST_FRONTEND)
Screen *NWPSPCreateHostIdleScreen(bool afterGame);
#endif

// Where a finished game goes back to.
static Screen *CreateMenuScreen() {
#if defined(NW_HOST_FRONTEND)
	return NWPSPCreateHostIdleScreen(true);
#else
	return new MainScreen();
#endif
}

// The app has its own pause menu in NW_HOST_FRONTEND builds.
static void PushPauseScreen(ScreenManager *screenManager, const Path &gamePath, bool bootPending) {
#if !defined(NW_HOST_FRONTEND)
	screenManager->push(new GamePauseScreen(gamePath, bootPending));
#endif
}
'''


def _emu_screen(text):
    text = replace_all(text, 'new MainScreen()', 'CreateMenuScreen()', 4)
    text = replace_all(text, 'screenManager()->push(new GamePauseScreen(gamePath_, bootPending_));',
                       'PushPauseScreen(screenManager(), gamePath_, bootPending_);', 3)
    anchor = '#include "UI/DebugOverlay.h"\n'
    assert text.count(anchor) == 1
    text = text.replace(anchor, anchor + EMU_HELPERS, 1)
    text = upstream_only(text, '\t} else if (message == UIMessage::SHOW_CONTROL_MAPPING',
                         'screenManager()->push(new GameSettingsScreen(gamePath_));')
    text = upstream_only(text, 'if (!bootPending_) {\n\t\t\t\tstd::string confirmExitMessage = GetConfirmExitMessage();',
                         '\t\t\t\t\tSystem_ExitApp();\n\t\t\t\t}\n\t\t\t}\n')
    text = host_instead(text, '\t\t\t\tif (g_Config.bConfirmLoadState) {',
                        '\t\t\t\t\tSaveState::LoadSlot(SaveState::GetGamePrefix(g_paramSFO), g_Config.iCurrentStateSlot, &ShowMessageAfterSaveStateAction);\n\t\t\t\t}\n',
                        '\t\t\t\tSaveState::LoadSlot(SaveState::GetGamePrefix(g_paramSFO), g_Config.iCurrentStateSlot, &ShowMessageAfterSaveStateAction);\n')
    text = host_instead(text, '\t\tscreenManager()->push(new PromptScreen(gamePath_, errLoadingFile, di->T("OK"), ""));',
                        '\t\tquit_ = true;\n',
                        '\t\tg_OSD.Show(OSDType::MESSAGE_ERROR, errLoadingFile, 15.0f, "bootfailed");\n\t\terrorMessage_.clear();\n')
    text = upstream_only(text, '\tDevMenuScreen *devMenu = new DevMenuScreen(gamePath_, I18NCat::DEVELOPER);',
                         '\tscreenManager()->push(devMenu);')
    return text


def _native_app(text):
    text = upstream_only(text, 'static std::unique_ptr<ImDebugger> imDebugger_;', 'static ImGuiContext *ctx_ = nullptr;')
    text = upstream_only(text, '\tg_Config.bShowImDebugger = true;\n\timCmd_ = ImCommand{', 'currentMIPS->pc};')
    text = host_instead(text, 'void runImDebugger(Draw::DrawContext *draw) {', '\t\t\tImGui_ImplThin3d_RenderDrawData(ImGui::GetDrawData(), draw);\n\t\t}\n\t}\n}\n',
                        'void runImDebugger(Draw::DrawContext *draw) {}\nvoid renderImDebugger(Draw::DrawContext *draw) {}\n')
    text = upstream_only(text, '\tUI::SetDisabledActivationCallback(&ShowWhyViewDisabled);', '&ShowWhyViewDisabled);')
    text = host_instead(text, '\tif (g_Config.memStickDirectory.empty()) {\n\t\tINFO_LOG(Log::System, "No memstick directory! Asking',
                        '\t\tg_screenManager->switchScreen(new MainScreen());\n\t}\n',
                        '\tg_screenManager->switchScreen(NWPSPCreateHostIdleScreen(false));\n')
    text = upstream_only(text, '\tif (imguiInited_) {\n\t\tImGui_ImplThin3d_CreateDeviceObjects(g_draw);', 'CreateDeviceObjects(g_draw);\n\t}\n')
    text = upstream_only(text, '\tif (imguiInited_) {\n\t\timDebugger_->DeviceLost();', 'ImGui_ImplThin3d_DestroyDeviceObjects();\n\t}\n')
    text = upstream_only(text, '\tGamePacker::UpdateOnUIThread();', '\tGamePacker::UpdateOnUIThread();')
    text = upstream_only(text, '\t\tif (g_Config.bShowImDebugger && imguiInited_) {\n\t\t\t// Let ImGui handle input if it\'s active.',
                         '\t\t\t\tfilterKey = true;\n\t\t\t}\n\t\t}\n')
    text = upstream_only(text, '\t\tif (g_Config.bShowImDebugger && imguiInited_) {\n\t\t\tswitch (event.type) {',
                         '\t\t\tdefault:\n\t\t\t\tbreak;\n\t\t\t}\n\t\t}\n')
    text = upstream_only(text, '\t} else if (message == UIMessage::SAVE_FRAME_DUMP) {', '\t\t\timDebugger_->OnSoftKeyboardHidden();\n\t\t}\n\t\treturn true;\n')
    text = upstream_only(text, '\tif (g_Config.bShowImDebugger && imguiInited_) {\n\t\tif (ImGui::GetIO().WantCaptureKeyboard) {',
                         '\t\t\tinputMode &= ~InputMode::Mouse;\n\t\t}\n\t}\n')
    text = upstream_only(text, '\t// A half-written image would be left behind otherwise.\n\tGamePacker::Shutdown();', '\tGamePacker::Shutdown();')
    text = upstream_only(text, '\tif (imguiInited_) {\n\t\tImGui_ImplPlatform_SaveIni(true);\n\t\t// The device objects went with',
                         '\t\timguiInited_ = false;\n\t}\n')
    anchor = 'void SaveFrameDump();\n'
    assert text.count(anchor) == 1
    text = text.replace(anchor, anchor + HOST + 'Screen *NWPSPCreateHostIdleScreen(bool afterGame);\n#endif\n', 1)
    return text


def _background_audio(text):
    return upstream_only(text, '\t// Setup UI sound callback. For navigation sounds only.', '\tg_threadManager.EnqueueTask(new SampleLoadTask(this));\n')


def _automatic_firmware_notice(text):
    return upstream_only(text, 'g_OSD.Show(OSDType::MESSAGE_SUCCESS, sy->T("Installed firmware")', '3.0f);')


EDITS = {'UI/EmuScreen.cpp': _emu_screen, 'UI/NativeApp.cpp': _native_app, 'UI/BackgroundAudio.cpp': _background_audio,
         'Core/Util/PSARUnpack.cpp': _automatic_firmware_notice}


def apply(root: Path):
    for name, edit in EDITS.items():
        path = root / 'Vendor/ppsspp' / name
        text = _read(path)
        if 'NW_HOST_FRONTEND' in text:
            continue
        _write(path, edit(text))
