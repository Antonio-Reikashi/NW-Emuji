// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/settings.h"
#include "common/uuid.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/am/applet.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/window_system.h"
#include "core/hle/service/os/process.h"

namespace Service::AM {

namespace {

constexpr u32 LaunchParameterAccountPreselectedUserMagic = 0xC79497CA;

struct LaunchParameterAccountPreselectedUser {
    u32 magic;
    u32 is_account_selected;
    Common::UUID current_user;
    INSERT_PADDING_BYTES(0x70);
};
static_assert(sizeof(LaunchParameterAccountPreselectedUser) == 0x88);

} // namespace

AppletManager::AppletManager(Core::System& system) : m_system(system) {}
AppletManager::~AppletManager() = default;

void AppletManager::CreateAndInsertByFrontendAppletParameters(
    std::unique_ptr<Process> process, const FrontendAppletParameters& params) {
    {
        std::scoped_lock lk{m_lock};
        m_pending_process = std::move(process);
        m_pending_parameters = params;
    }
    m_cv.notify_all();
}

void AppletManager::RequestExit() {
    std::scoped_lock lk{m_lock};
    if (m_window_system) {
        m_window_system->OnExitRequested();
    }
}

void AppletManager::OperationModeChanged() {
    std::scoped_lock lk{m_lock};
    if (m_window_system) {
        m_window_system->OnOperationModeChanged();
    }
}

void AppletManager::SetWindowSystem(WindowSystem* window_system) {
    std::unique_lock lk{m_lock};

    m_window_system = window_system;
    if (!m_window_system) {
        return;
    }

    m_cv.wait(lk, [&] { return m_pending_process != nullptr; });

    const auto& params = m_pending_parameters;
    auto applet = std::make_shared<Applet>(m_system, std::move(m_pending_process),
                                           params.applet_id == AppletId::Application);

    applet->program_id = params.program_id;
    applet->applet_id = params.applet_id;
    applet->type = params.applet_type;
    applet->previous_program_index = params.previous_program_index;

    // Push UserChannel data from previous application
    if (params.launch_type == LaunchType::ApplicationInitiated) {
        applet->user_channel_launch_parameter.swap(m_system.GetUserChannel());
    }

    // TODO: Read whether we need a preselected user from NACP?
    // TODO: This can be done quite easily from loader
    {
        LaunchParameterAccountPreselectedUser lp{};

        lp.magic = LaunchParameterAccountPreselectedUserMagic;
        lp.is_account_selected = 1;

        Account::ProfileManager profile_manager{};
        const auto uuid = profile_manager.GetUser(static_cast<s32>(Settings::values.current_user));
        ASSERT(uuid.has_value() && uuid->IsValid());
        lp.current_user = *uuid;

        std::vector<u8> buffer(sizeof(LaunchParameterAccountPreselectedUser));
        std::memcpy(buffer.data(), &lp, buffer.size());

        applet->preselected_user_launch_parameter.push_back(std::move(buffer));
    }

    applet->lifecycle_manager.SetFocusState(m_system.Kernel(), FocusState::InFocus);
    m_window_system->TrackApplet(applet, true);
    m_window_system->RequestApplicationToGetForeground();

    applet->process->Run();
}

} // namespace Service::AM
