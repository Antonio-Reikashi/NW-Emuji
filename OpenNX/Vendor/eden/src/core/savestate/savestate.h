// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "common/common_types.h"

namespace Core {
class System;
}

namespace Core::SaveState {

struct ProcessLayout;

enum class StateErrorKind {
    Other,
    Busy,
    VideoPlaying,
    AppletOpen,
    NetworkInUse,
    Unsupported,
    WrongGame,
    OtherGameVersion,
    OtherVersion,
    Damaged,
    Storage,
    NoSpace,
    GameSaving,
    SaveDataMissing,
};

struct StateError {
    StateErrorKind kind{StateErrorKind::Other};
    std::string message;
};

struct LoadReport {
    std::vector<std::string> changed_saves;
    bool other_language{};
    bool other_dock_mode{};
    s64 created_at{};
    u64 milliseconds{};
};

struct SaveReport {
    u64 paused_ms{};
    u64 total_ms{};
    u64 bytes{};
};

struct SaveControl {
    const std::atomic<bool>* cancel{};
    std::function<void()> resume;
};

bool SaveState(Core::System& system, const std::filesystem::path& path, SaveReport& report,
               StateError& error, const SaveControl& control = {});

class PendingLoad;
struct PendingLoadDeleter {
    void operator()(PendingLoad* p) const;
};
using PendingLoadPtr = std::unique_ptr<PendingLoad, PendingLoadDeleter>;

bool IsCurrentState(const std::filesystem::path& path, StateError& error);

bool CanBeLoaded(const std::filesystem::path& path, StateError& error);

PendingLoadPtr OpenState(const std::filesystem::path& path, StateError& error);

bool FitsRunningGame(Core::System& system, const PendingLoad& pending, StateError& error);

bool CheckSaveData(Core::System& system, const PendingLoad& pending, LoadReport& report,
                   StateError& error);

void BeginLoad(Core::System& system, PendingLoad& pending);

bool FinishLoad(Core::System& system, PendingLoad& pending, LoadReport& report, StateError& error);

}
