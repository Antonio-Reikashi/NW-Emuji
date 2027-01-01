// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <string>

namespace nwvita::official {
struct StoragePaths {
    std::filesystem::path root, vita, assets, config, cache, logs, shared, patches, cheats;
    static StoragePaths prepare(const char *root, const char *vita, const char *assets);
};
bool valid_title_id(const std::string &title);
}
