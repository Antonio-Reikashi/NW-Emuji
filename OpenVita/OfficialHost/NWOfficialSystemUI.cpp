// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialSystemUI.h"

#include <config/state.h>
#include <ctrl/state.h>
#include <dialog/state.h>
#include <emuenv/app_util.h>
#include <emuenv/state.h>
#include <ime/functions.h>
#include <lang/state.h>
#include <np/state.h>
#include <np/trophy/context.h>
#include <renderer/state.h>
#include <util/system.h>

#include <algorithm>
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>

namespace nwvita::official {
namespace {

struct SharedInput {
    std::mutex lock;
    bool owned = false;
    uint32_t held = 0;
    uint32_t pressed = 0;
};
SharedInput &pad() {
    static SharedInput state;
    return state;
}

struct TrophyQueue {
    std::mutex lock;
    std::deque<TrophyNotice> notices;
};
TrophyQueue &trophies() {
    static TrophyQueue queue;
    return queue;
}

uint64_t identity_of(const DialogState &dialog) {
    std::string key = std::to_string(dialog.type);
    const auto add = [&key](const std::string &text) {
        key += '\x1f';
        key += text;
    };
    switch (dialog.type) {
    case MESSAGE_DIALOG:
        add(std::to_string(dialog.msg.mode));
        add(dialog.msg.message);
        for (size_t i = 0; i < std::min<size_t>(dialog.msg.btn_num, 3); ++i)
            add(dialog.msg.btn[i] + '=' + std::to_string(dialog.msg.btn_val[i]));
        add(dialog.msg.has_progress_bar ? "p" : "");
        break;
    case SAVEDATA_DIALOG: {
        const auto &save = dialog.savedata;
        add(std::to_string(save.mode) + '/' + std::to_string(save.mode_to_display) + '/' + std::to_string(save.display_type));
        add(save.msg);
        add(save.list_title);
        add(std::to_string(save.selected_save));
        for (const auto id : save.slot_id)
            add(std::to_string(id));
        for (const auto &title : save.title)
            add(title);
        for (size_t i = 0; i < std::min<size_t>(save.btn_num, 2); ++i)
            add(save.btn[i] + '=' + std::to_string(save.btn_val[i]));
        add(save.has_progress_bar ? "p" : "");
        break;
    }
    case IME_DIALOG:
        add(dialog.ime.title);
        break;
    default:
        break;
    }
    return std::hash<std::string>{}(key);
}

SystemDialogSlot slot_of(const SavedataState &save, size_t index) {
    SystemDialogSlot slot;
    slot.index = index;
    if (index < save.slot_info.size())
        slot.exists = save.slot_info[index].isExist != 0;
    if (index < save.title.size())
        slot.title = save.title[index];
    if (index < save.subtitle.size())
        slot.subtitle = save.subtitle[index];
    if (index < save.details.size())
        slot.detail = save.details[index];
    if (index < save.has_date.size() && index < save.date.size() && save.has_date[index]) {
        const auto &date = save.date[index];
        slot.dated = true;
        slot.year = date.year;
        slot.month = date.month;
        slot.day = date.day;
        slot.hour = date.hour;
        slot.minute = date.minute;
    }
    if (index < save.icon_buffer.size())
        slot.icon.assign(save.icon_buffer[index].begin(), save.icon_buffer[index].end());
    if (!slot.exists && slot.title.empty())
        slot.title = lang::get(lang::str::new_saved_data);
    return slot;
}

int back_button(const uint32_t *values, size_t count, uint32_t invalid, uint32_t no) {
    for (size_t i = 0; i < count; ++i)
        if (values[i] == invalid)
            return static_cast<int>(i);
    if (count == 2)
        for (size_t i = 0; i < count; ++i)
            if (values[i] == no)
                return static_cast<int>(i);
    return -1;
}

bool read_dialog(EmuEnvState &env, SystemDialog &out) {
    out = {};
    auto &dialog = env.common_dialog;
    const std::lock_guard guard(dialog.mutex);
    if (dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING)
        return false;
    switch (dialog.type) {
    case MESSAGE_DIALOG: {
        const auto &msg = dialog.msg;
        const size_t count = std::min<size_t>(msg.btn_num, 3);
        out.kind = SystemDialogKind::message;
        out.message = msg.message;
        out.progress = msg.has_progress_bar;
        out.percent = std::min<uint32_t>(msg.bar_percent, 100);
        out.buttons.assign(msg.btn, msg.btn + count);
        out.cancelable = back_button(msg.btn_val, count, SCE_MSG_DIALOG_BUTTON_ID_INVALID, SCE_MSG_DIALOG_BUTTON_ID_NO) >= 0;
        break;
    }
    case SAVEDATA_DIALOG: {
        if (dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING)
            return false;
        const auto &save = dialog.savedata;
        if (save.mode_to_display == SCE_SAVEDATA_DIALOG_MODE_LIST) {
            out.kind = SystemDialogKind::save_list;
            out.title = save.list_title;
            const size_t count = std::min<size_t>(save.slot_list_size, save.slot_id.size());
            for (size_t i = 0; i < count; ++i)
                if (save.slot_id[i] < SCE_APPUTIL_SAVEDATA_SLOT_MAX)
                    out.slots.push_back(slot_of(save, i));
            out.cancelable = true;
        } else {
            const size_t count = std::min<size_t>(save.btn_num, 2);
            out.kind = SystemDialogKind::save_message;
            out.message = save.msg;
            out.progress = save.has_progress_bar;
            out.percent = std::min<uint32_t>(save.bar_percent, 100);
            out.buttons.assign(save.btn, save.btn + count);
            if (save.selected_save < save.title.size() && !save.title[save.selected_save].empty())
                out.slots.push_back(slot_of(save, save.selected_save));
            out.cancelable = back_button(save.btn_val, count, UINT32_MAX, SCE_SAVEDATA_DIALOG_BUTTON_ID_NO) >= 0;
        }
        break;
    }
    case IME_DIALOG:
        out.kind = SystemDialogKind::text;
        out.title = dialog.ime.title;
        out.buttons.push_back(lang::get(lang::str::ok));
        out.cancelable = dialog.ime.cancelable;
        break;
    default:
        return false;
    }
    out.cancel_label = lang::get(lang::str::cancel);
    out.circle_confirms = env.cfg.sys_button == static_cast<int>(SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE);
    out.identity = identity_of(dialog);
    return true;
}

bool press(EmuEnvState &env, uint64_t identity, size_t button) {
    auto &dialog = env.common_dialog;
    const std::lock_guard guard(dialog.mutex);
    if (dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING || identity_of(dialog) != identity)
        return false;
    switch (dialog.type) {
    case MESSAGE_DIALOG: {
        auto &msg = dialog.msg;
        if (button >= std::min<size_t>(msg.btn_num, 3))
            return false;
        msg.status = msg.btn_val[button];
        dialog.result = msg.btn_val[button] == SCE_MSG_DIALOG_BUTTON_ID_INVALID ? SCE_COMMON_DIALOG_RESULT_USER_CANCELED
                                                                                  : SCE_COMMON_DIALOG_RESULT_OK;
        dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
        return true;
    }
    case SAVEDATA_DIALOG: {
        auto &save = dialog.savedata;
        if (dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING || save.mode_to_display == SCE_SAVEDATA_DIALOG_MODE_LIST
            || button >= std::min<size_t>(save.btn_num, 2))
            return false;
        save.button_id = save.btn_val[button];
        dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
        dialog.substatus = SCE_COMMON_DIALOG_STATUS_FINISHED;
        return true;
    }
    case IME_DIALOG:
        if (button != 0)
            return false;
        finish_ime_dialog(env);
        return true;
    default:
        return false;
    }
}

bool choose(EmuEnvState &env, uint64_t identity, size_t slot) {
    auto &dialog = env.common_dialog;
    const std::lock_guard guard(dialog.mutex);
    auto &save = dialog.savedata;
    if (dialog.type != SAVEDATA_DIALOG || dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING
        || dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING || save.mode_to_display != SCE_SAVEDATA_DIALOG_MODE_LIST
        || identity_of(dialog) != identity || slot >= std::min<size_t>(save.slot_list_size, save.slot_id.size())
        || save.slot_id[slot] >= SCE_APPUTIL_SAVEDATA_SLOT_MAX)
        return false;
    save.selected_save = static_cast<uint32_t>(slot);
    save.button_id = SCE_SAVEDATA_DIALOG_BUTTON_ID_INVALID;
    dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
    dialog.substatus = SCE_COMMON_DIALOG_STATUS_FINISHED;
    return true;
}

bool cancel(EmuEnvState &env, uint64_t identity) {
    auto &dialog = env.common_dialog;
    int button = -1;
    {
        const std::lock_guard guard(dialog.mutex);
        if (dialog.status != SCE_COMMON_DIALOG_STATUS_RUNNING || identity_of(dialog) != identity)
            return false;
        switch (dialog.type) {
        case MESSAGE_DIALOG:
            button = back_button(dialog.msg.btn_val, std::min<size_t>(dialog.msg.btn_num, 3),
                SCE_MSG_DIALOG_BUTTON_ID_INVALID, SCE_MSG_DIALOG_BUTTON_ID_NO);
            break;
        case SAVEDATA_DIALOG:
            if (dialog.substatus != SCE_COMMON_DIALOG_STATUS_RUNNING)
                return false;
            if (dialog.savedata.mode_to_display == SCE_SAVEDATA_DIALOG_MODE_LIST) {
                dialog.savedata.button_id = SCE_SAVEDATA_DIALOG_BUTTON_ID_INVALID;
                dialog.result = SCE_COMMON_DIALOG_RESULT_USER_CANCELED;
                dialog.substatus = SCE_COMMON_DIALOG_STATUS_FINISHED;
                return true;
            }
            button = back_button(dialog.savedata.btn_val, std::min<size_t>(dialog.savedata.btn_num, 2), UINT32_MAX,
                SCE_SAVEDATA_DIALOG_BUTTON_ID_NO);
            break;
        case IME_DIALOG:
            if (!dialog.ime.cancelable)
                return false;
            cancel_ime_dialog(env);
            return true;
        default:
            return false;
        }
    }
    return button >= 0 && press(env, identity, static_cast<size_t>(button));
}

std::vector<uint8_t> read_file(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}

}

bool system_dialog(NWOfficialVita *host, SystemDialog &out) {
    out = {};
    EmuEnvState *env = system_ui_env(host);
    return env && read_dialog(*env, out);
}

bool answer_system_dialog(NWOfficialVita *host, uint64_t identity, size_t button) {
    EmuEnvState *env = system_ui_env(host);
    return env && press(*env, identity, button);
}

bool choose_system_dialog_slot(NWOfficialVita *host, uint64_t identity, size_t slot) {
    EmuEnvState *env = system_ui_env(host);
    return env && choose(*env, identity, slot);
}

bool cancel_system_dialog(NWOfficialVita *host, uint64_t identity) {
    EmuEnvState *env = system_ui_env(host);
    return env && cancel(*env, identity);
}

void set_system_dialog_input(NWOfficialVita *host, bool owned) {
    {
        auto &state = pad();
        const std::lock_guard guard(state.lock);
        if (owned != state.owned)
            state.pressed = 0;
        state.owned = owned;
    }
    if (EmuEnvState *env = system_ui_env(host))
        env->ctrl.overlay_input_intercepted.store(owned || system_ui_input_blocked(host), std::memory_order_relaxed);
}

uint32_t take_system_dialog_buttons(NWOfficialVita *) {
    auto &state = pad();
    const std::lock_guard guard(state.lock);
    const uint32_t pressed = state.pressed;
    state.pressed = 0;
    return pressed;
}

void note_pad_buttons(uint32_t buttons) {
    auto &state = pad();
    const std::lock_guard guard(state.lock);
    if (state.owned)
        state.pressed |= buttons & ~state.held;
    state.held = buttons;
}

void watch_trophies(EmuEnvState &env) {
    {
        const std::lock_guard guard(trophies().lock);
        trophies().notices.clear();
    }
    env.np.trophy_state.clear_trophy_unlock_callbacks();
    env.np.trophy_state.add_trophy_unlock_callback([&env](NpTrophyUnlockCallbackData &data) {
        TrophyNotice notice;
        notice.headline = lang::get(lang::str::trophy_earned);
        notice.name = data.trophy_name;
        notice.grade = static_cast<int>(data.trophy_kind);
        notice.icon = data.icon_buf;
        const char *grade = nullptr;
        switch (data.trophy_kind) {
        case np::trophy::SceNpTrophyGrade::SCE_NP_TROPHY_GRADE_PLATINUM: grade = "platinum.png"; break;
        case np::trophy::SceNpTrophyGrade::SCE_NP_TROPHY_GRADE_GOLD: grade = "gold.png"; break;
        case np::trophy::SceNpTrophyGrade::SCE_NP_TROPHY_GRADE_SILVER: grade = "silver.png"; break;
        case np::trophy::SceNpTrophyGrade::SCE_NP_TROPHY_GRADE_BRONZE: grade = "bronze.png"; break;
        default: break;
        }
        if (grade)
            notice.grade_icon = read_file(env.static_assets_path / "icons" / grade);
        auto &queue = trophies();
        const std::lock_guard guard(queue.lock);
        if (queue.notices.size() < 16)
            queue.notices.push_back(std::move(notice));
    });
}

bool next_trophy_notice(NWOfficialVita *host, TrophyNotice &notice) {
    if (!system_ui_env(host))
        return false;
    auto &queue = trophies();
    const std::lock_guard guard(queue.lock);
    if (queue.notices.empty())
        return false;
    notice = std::move(queue.notices.front());
    queue.notices.pop_front();
    return true;
}

bool statistics_settings(NWOfficialVita *host, StatisticsSettings &out) {
    out = {};
    EmuEnvState *env = system_ui_env(host);
    if (!env)
        return false;
    out.frames = env->cfg.performance_overlay;
    out.detail = std::clamp(env->cfg.performance_overlay_detail, 0, 3);
    out.position = std::clamp(env->cfg.performance_overlay_position, 0, 5);
    out.guest_frames = system_ui_guest_frames(host);
    if (env->renderer && env->renderer->show_compile_shaders) {
        out.shaders = true;
        out.shaders_compiled = env->renderer->shaders_count_compiled.load(std::memory_order_relaxed);
        out.shader_notice = lang::get(lang::str::compiling_shaders);
    }
    return true;
}

}
