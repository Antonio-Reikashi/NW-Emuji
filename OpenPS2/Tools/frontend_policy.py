#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path

MARKER = 'if(NW_HOST_FRONTEND)'

SOURCES_BLOCK = '''
option(NW_HOST_FRONTEND "Host app provides the frontend: leave out the Big Picture UI" ON)
if(NW_HOST_FRONTEND)
	list(REMOVE_ITEM pcsx2ImGuiSources
		ImGui/FullscreenUI.cpp
		ImGui/FullscreenUI_Drivers.cpp
		ImGui/FullscreenUI_OnlinePatches.cpp
		ImGui/FullscreenUI_Packs.cpp
		ImGui/FullscreenUI_Saves.cpp
		ImGui/FullscreenUI_Arcade.cpp
		ImGui/FullscreenUI_Settings.cpp
		ImGui/FullscreenUI_TexturePacks.cpp
		ImGui/FullscreenUIShot.cpp
		ImGui/ImGuiFullscreen_Keyboard.cpp
		ImGui/OnScreenKeyboardModel.cpp)
	get_filename_component(NW_HOST_FRONTEND_STUBS "${CMAKE_CURRENT_SOURCE_DIR}/../../../Sources/NWHostFrontendPS2.cpp" ABSOLUTE)
	list(APPEND pcsx2ImGuiSources "${NW_HOST_FRONTEND_STUBS}")
endif()
'''

LINK_BLOCK = '''
if(NW_HOST_FRONTEND)
	target_include_directories(PCSX2_FLAGS INTERFACE "$<TARGET_PROPERTY:discord-rpc,INTERFACE_INCLUDE_DIRECTORIES>")
endif()
'''


def apply(root: Path):
    path = root / 'Vendor/ARMSX2/pcsx2/CMakeLists.txt'
    text = path.read_text()
    if MARKER in text:
        assert text.count(MARKER) == 2, 'Unexpected NW_HOST_FRONTEND state in ' + str(path)
        return
    anchor = '\tImGui/OnScreenKeyboardModel.h\n)\n'
    assert text.count(anchor) == 1, 'pcsx2ImGuiHeaders list changed upstream'
    text = text.replace(anchor, anchor + SOURCES_BLOCK, 1)
    link = '\trcheevos\n\tdiscord-rpc\n'
    assert text.count(link) == 1, 'PCSX2_FLAGS link list changed upstream'
    text = text.replace(link, '\trcheevos\n\t$<$<NOT:$<BOOL:${NW_HOST_FRONTEND}>>:discord-rpc>\n', 1)
    start = text.rindex('target_link_libraries(PCSX2_FLAGS INTERFACE\n', 0, text.index('discord-rpc>\n'))
    end = text.index('\n)\n', start) + len('\n)\n')
    text = text[:end] + LINK_BLOCK + text[end:]
    path.write_text(text)
