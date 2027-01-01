// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <string>
#include "NWOfficialImportOperation.h"
namespace nwvita::official {
void commit_package_generation(const std::filesystem::path &live_ux0,
    const std::filesystem::path &imported_ux0, const std::filesystem::path &next_ux0,
    const std::string &title_id, const std::string &content_id, const ImportControl &control = {});
}
