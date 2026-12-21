// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct EmuEnvState;

namespace nwvita::official {

enum class SystemDialogKind { none, message, save_list, save_message, text };

struct SystemDialogSlot {
    size_t index = 0;
    bool exists = false;
    std::string title, subtitle, detail;
    bool dated = false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
    std::vector<uint8_t> icon;
};

struct SystemDialog {
    SystemDialogKind kind = SystemDialogKind::none;
    uint64_t identity = 0;
    std::string title, message;
    bool progress = false;
    uint32_t percent = 0;
    std::vector<std::string> buttons;
    std::vector<SystemDialogSlot> slots;
    bool cancelable = false;
    std::string cancel_label;
    bool circle_confirms = false;
};

bool system_dialog(NWOfficialVita *, SystemDialog &);
bool answer_system_dialog(NWOfficialVita *, uint64_t identity, size_t button);
bool choose_system_dialog_slot(NWOfficialVita *, uint64_t identity, size_t slot);
bool cancel_system_dialog(NWOfficialVita *, uint64_t identity);

void set_system_dialog_input(NWOfficialVita *, bool owned);
uint32_t take_system_dialog_buttons(NWOfficialVita *);
void note_pad_buttons(uint32_t buttons);

struct TrophyNotice {
    std::string headline, name;
    int grade = 0;
    std::vector<uint8_t> icon, grade_icon;
};
void watch_trophies(EmuEnvState &);
bool next_trophy_notice(NWOfficialVita *, TrophyNotice &);

struct StatisticsSettings {
    bool frames = false;
    int detail = 0;
    int position = 0;
    bool shaders = false;
    uint64_t guest_frames = 0;
    uint32_t shaders_compiled = 0;
    std::string shader_notice;
};
bool statistics_settings(NWOfficialVita *, StatisticsSettings &);

EmuEnvState *system_ui_env(NWOfficialVita *);
bool system_ui_input_blocked(NWOfficialVita *);
uint64_t system_ui_guest_frames(NWOfficialVita *);

}
