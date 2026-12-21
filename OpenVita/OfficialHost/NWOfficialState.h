// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
#include <string>

struct EmuEnvState;

namespace nwvita::state {

enum class Outcome {
    ok,
    busy,
    mismatch,
    storage,
    failed,
};

struct Result {
    Outcome outcome = Outcome::failed;
    std::string message;
};

const char *revision();

Result save(EmuEnvState &env, const std::string &title_id, const std::string &path,
    const std::function<bool(bool)> &resume_briefly);
Result load(EmuEnvState &env, const std::string &title_id, const std::string &path,
    const std::function<bool(bool)> &resume_briefly);

void finish_writes();

}
