// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialPaths.h"
#include <algorithm>
#include <stdexcept>

namespace nwvita::official {
namespace fs = std::filesystem;
static fs::path absolute_path(const char *input) {
    if (!input || !*input)
        throw std::invalid_argument("An absolute storage/assets path is required");
    const fs::path path(input);
    if (!path.is_absolute())
        throw std::invalid_argument("Relative storage/assets paths are refused");
    return fs::weakly_canonical(path);
}
static bool inside(const fs::path &root, const fs::path &path) {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && relative != "." && *relative.begin() != "..";
}
static fs::path owned(const fs::path &root, const fs::path &path) {
    const auto resolved = fs::weakly_canonical(path);
    if (!inside(root, resolved))
        throw std::invalid_argument("Writable Vita path escapes the owned storage root");
    return resolved;
}
StoragePaths StoragePaths::prepare(const char *root, const char *vita, const char *assets) {
    StoragePaths result;
    result.root = absolute_path(root);
    if (result.root == result.root.root_path())
        throw std::invalid_argument("Filesystem root cannot be used as app storage");
    result.vita = owned(result.root, absolute_path(vita));
    result.assets = absolute_path(assets);
    if (!fs::is_directory(result.assets))
        throw std::invalid_argument("Official Vita3K static assets directory is missing");
    result.config = owned(result.root, result.root / "config");
    result.cache = owned(result.root, result.root / "cache");
    result.logs = owned(result.root, result.root / "logs");
    result.shared = owned(result.root, result.root / "shared");
    result.patches = owned(result.root, result.root / "patch");
    result.cheats = owned(result.root, result.root / "cheats");
    for (const auto &path : {result.vita, result.config, result.cache, result.logs,
            result.shared, result.patches, result.cheats})
        fs::create_directories(path);
    for (const auto &path : {result.logs / "shaderlog", result.logs / "texturelog", result.shared / "textures"})
        fs::create_directories(owned(result.root, path));
    return result;
}
bool valid_title_id(const std::string &title) {
    return title.size() == 9 && std::all_of(title.begin(), title.end(), [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    });
}
}
