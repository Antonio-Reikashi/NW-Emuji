// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialPackageStore.h"
#include "NWOfficialPaths.h"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <stdexcept>
#include <system_error>

namespace nwvita::official {
namespace fs = std::filesystem;
static void clone_tree(const fs::path &source, const fs::path &destination, const ImportControl &control) {
    control.check();
    if (!fs::is_directory(source) || fs::is_symlink(fs::symlink_status(source)))
        throw std::invalid_argument("Package generation root must be a real directory");
    fs::create_directories(destination);
    for (const auto &entry : fs::recursive_directory_iterator(source)) {
        control.check();
        const auto relative = entry.path().lexically_relative(source);
        const auto target = destination / relative;
        const auto status = entry.symlink_status();
        if (fs::is_directory(status)) fs::create_directory(target);
        else if (fs::is_regular_file(status)) fs::create_hard_link(entry.path(), target);
        else throw std::invalid_argument("Package generations refuse symbolic links and special files");
    }
}
static bool valid_content_id(const std::string &content, const std::string &title) {
    if (content.size() != 36 || content.substr(7, 9) != title) return false;
    for (unsigned char character : content)
        if (!(character >= 'A' && character <= 'Z') && !(character >= '0' && character <= '9') && character != '-' && character != '_') return false;
    return true;
}
void commit_package_generation(const fs::path &live, const fs::path &imported, const fs::path &next,
    const std::string &title, const std::string &content, const ImportControl &control) {
    control.check();
    if (!valid_title_id(title) || !valid_content_id(content, title))
        throw std::invalid_argument("Package title and content identifiers do not match");
    if (fs::exists(next)) throw std::invalid_argument("Next package generation already exists");
    const auto live_root = fs::canonical(live);
    const auto imported_root = fs::canonical(imported);
    const auto next_root = fs::weakly_canonical(next);
    const auto nested = [](const fs::path &parent, const fs::path &child) {
        const auto relative = child.lexically_relative(parent);
        return !relative.empty() && (relative == "." || *relative.begin() != "..");
    };
    if (nested(live_root, imported_root) || nested(imported_root, live_root)
        || nested(live_root, next_root) || nested(imported_root, next_root))
        throw std::invalid_argument("Imported and installed package roots must differ");
    clone_tree(live, next, control);
    const auto imported_app = imported / "app" / title;
    const auto imported_license = imported / "license" / title / (content + ".rif");
    if (!fs::is_regular_file(imported_app / "eboot.bin") || !fs::is_regular_file(imported_app / "sce_sys" / "param.sfo")
        || !fs::is_regular_file(imported_license) || fs::is_symlink(fs::symlink_status(imported_license))
        || !nested(imported_root, fs::canonical(imported_license)))
        throw std::invalid_argument("Verified package title/metadata/license files are missing");
    const auto replacement = next.parent_path() / "replacement-app";
    if (fs::exists(replacement)) throw std::invalid_argument("Package replacement staging already exists");
    clone_tree(imported_app, replacement, control);
    fs::create_directories(next / "app");
    fs::remove_all(next / "app" / title);
    fs::rename(replacement, next / "app" / title);
    const auto license_dir = next / "license" / title;
    fs::create_directories(license_dir);
    const auto license = license_dir / (content + ".rif");
    fs::remove(license);
    fs::create_hard_link(imported_license, license);
#if defined(__APPLE__)
    control.check();
    if (control.begin_commit && !control.begin_commit()) throw ImportCancelled{};
    if (renameatx_np(AT_FDCWD, next.c_str(), AT_FDCWD, live.c_str(), RENAME_SWAP) != 0)
        throw std::system_error(errno, std::generic_category(), "Atomic Vita package generation exchange failed");
#else
    throw std::runtime_error("Atomic Vita package generation exchange requires Apple renameatx_np");
#endif
}
}
