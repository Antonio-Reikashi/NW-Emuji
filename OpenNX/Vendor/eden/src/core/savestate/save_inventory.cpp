// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <format>

#include "common/cityhash.h"
#include "core/core.h"
#include "core/file_sys/savedata_factory.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/filesystem/save_data_controller.h"
#include "core/savestate/activity.h"
#include "core/savestate/save_inventory.h"

namespace Core::SaveState {

namespace {

constexpr size_t MaxFiles = 1u << 16;
constexpr int MaxDepth = 16;
constexpr int MaxTitleDepth = 4;

u64 HashFile(const FileSys::VfsFile& file) {
    std::vector<u8> buffer(1u << 20);
    u64 hash = 0;
    const u64 size = file.GetSize();
    for (u64 offset = 0; offset < size;) {
        const size_t n = file.Read(buffer.data(), std::min<u64>(buffer.size(), size - offset), offset);
        if (n == 0) {
            break;
        }
        hash = Common::CityHash64WithSeed(reinterpret_cast<const char*>(buffer.data()), n, hash);
        offset += n;
    }
    return hash;
}

void AddFiles(const FileSys::VirtualDir& dir, const std::string& prefix,
              const std::vector<OpenFile>& open, int depth, std::vector<SaveFileRecord>& out) {
    if (dir == nullptr || depth > MaxDepth || out.size() >= MaxFiles) {
        return;
    }
    for (const auto& file : dir->GetFiles()) {
        const std::string name = file->GetName();
        if (name.starts_with('.')) {
            continue;
        }
        SaveFileRecord r;
        r.path = prefix + "/" + name;
        r.size = file->GetSize();
        r.checksum = HashFile(*file);
        r.open = std::any_of(open.begin(), open.end(),
                             [&](const OpenFile& o) { return o.path.ends_with(r.path); });
        out.push_back(std::move(r));
    }
    for (const auto& sub : dir->GetSubdirectories()) {
        AddFiles(sub, prefix + "/" + sub->GetName(), open, depth + 1, out);
    }
}

void FindTitle(const FileSys::VirtualDir& dir, const std::string& prefix, const std::string& title,
               const std::vector<OpenFile>& open, int depth, std::vector<SaveFileRecord>& out) {
    if (dir == nullptr || depth > MaxTitleDepth) {
        return;
    }
    for (const auto& sub : dir->GetSubdirectories()) {
        const std::string path = prefix + "/" + sub->GetName();
        if (sub->GetName() == title) {
            AddFiles(sub, path, open, 0, out);
        } else {
            FindTitle(sub, path, title, open, depth + 1, out);
        }
    }
}

}

std::vector<SaveFileRecord> ListSaveFiles(Core::System& system, u64 title_id) {
    std::vector<SaveFileRecord> out;
    FileSys::VirtualDir space;
    const auto controller = system.GetFileSystemController().OpenSaveDataController();
    if (controller == nullptr ||
        controller->OpenSaveDataSpace(&space, FileSys::SaveDataSpaceId::User).IsError()) {
        return out;
    }
    if (space == nullptr) {
        return out;
    }
    FindTitle(space->GetSubdirectory("save"), "/save", std::format("{:016X}", title_id), OpenFiles(), 0, out);
    std::sort(out.begin(), out.end(),
              [](const SaveFileRecord& a, const SaveFileRecord& b) { return a.path < b.path; });
    return out;
}

void WriteSaveList(StateWriter& w, const std::vector<SaveFileRecord>& files) {
    w.Put<u64>(files.size());
    for (const auto& f : files) {
        w.PutString(f.path);
        w.Put(f.size);
        w.Put(f.checksum);
        w.Put<u8>(f.open);
    }
}

bool ReadSaveList(StateReader& r, std::vector<SaveFileRecord>& files) {
    const u64 count = r.Get<u64>();
    if (count > MaxFiles) {
        return false;
    }
    for (u64 i = 0; r.Ok() && i < count; ++i) {
        SaveFileRecord f;
        f.path = r.GetString();
        f.size = r.Get<u64>();
        f.checksum = r.Get<u64>();
        f.open = r.Get<u8>() != 0;
        files.push_back(std::move(f));
    }
    return r.Ok() && r.AtEnd();
}

SaveComparison CompareSaveFiles(const std::vector<SaveFileRecord>& then,
                                const std::vector<SaveFileRecord>& now) {
    SaveComparison result;
    const auto find = [](const std::vector<SaveFileRecord>& list, const std::string& path) {
        return std::find_if(list.begin(), list.end(),
                            [&](const SaveFileRecord& f) { return f.path == path; });
    };
    for (const auto& t : then) {
        const auto n = find(now, t.path);
        if (n == now.end()) {
            result.changed.push_back(t.path);
            if (t.open && result.unusable.empty()) {
                result.unusable = t.path;
            }
        } else if (n->size != t.size || n->checksum != t.checksum) {
            result.changed.push_back(t.path);
            if (t.open && n->size < t.size && result.unusable.empty()) {
                result.unusable = t.path;
            }
        }
    }
    for (const auto& n : now) {
        if (find(then, n.path) == then.end()) {
            result.changed.push_back(n.path);
        }
    }
    return result;
}

}
