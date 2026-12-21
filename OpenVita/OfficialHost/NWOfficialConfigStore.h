// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialConfig.h"
#include <config/state.h>
#include <filesystem>
#include <string>
namespace nwvita::official {
class ConfigStore {
    std::filesystem::path root;
public:
    explicit ConfigStore(std::filesystem::path configRoot) : root(std::move(configRoot)) {}
    NWOfficialConfigValues get(const std::string &title) const;
    void set(const std::string &title, NWOfficialConfigKey key, double value);
    void reset_game(const std::string &title);
    void load(Config &out, const std::string &title) const;
};
int region_language(const std::string &title_id, const std::string &content_id, int configured);
bool apply_region_language(Config::CurrentConfig &current, const std::string &title_id, const std::string &content_id);
}
