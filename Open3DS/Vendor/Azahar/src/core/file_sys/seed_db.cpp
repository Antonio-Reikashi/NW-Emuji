// Copyright 2018-2025 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <fmt/format.h>
#include "common/file_util.h"
#include "common/logging/log.h"
#include "core/file_sys/seed_db.h"

namespace FileSys {

bool SeedDB::Load() {
    seeds.clear();
    return true;
}

bool SeedDB::Save() {
    return false;
}

void SeedDB::Add(const Seed& seed) {
    seeds.push_back(seed);
}

bool SeedDB::Delete(u64 title_id) {
    auto it = std::find_if(seeds.begin(), seeds.end(),
                           [title_id](const auto& seed) { return seed.title_id == title_id; });
    if (it == seeds.end()) {
        return false;
    }
    seeds.erase(it);
    return true;
}

std::size_t SeedDB::GetCount() const {
    return seeds.size();
}

auto SeedDB::FindSeedByTitleID(u64 title_id) const {
    return std::find_if(seeds.begin(), seeds.end(),
                        [title_id](const auto& seed) { return seed.title_id == title_id; });
}

bool AddSeed(const Seed& seed) {
    // TODO: does this skip/replace if the SeedDB contains a seed for seed.title_id?
    SeedDB db;
    if (!db.Load()) {
        LOG_ERROR(Service_FS, "Failed to load seed database");
        return false;
    }
    db.Add(seed);
    if (!db.Save()) {
        LOG_ERROR(Service_FS, "Failed to save seed database");
        return false;
    }
    return true;
}

std::optional<Seed::Data> GetSeed(u64 title_id) {
    SeedDB db;
    if (!db.Load()) {
        return std::nullopt;
    }
    const auto found_seed_iter{db.FindSeedByTitleID(title_id)};
    if (found_seed_iter != db.seeds.end()) {
        return found_seed_iter->data;
    }
    return std::nullopt;
}

bool DeleteSeed(u64 title_id) {
    SeedDB db;
    if (!db.Load()) {
        LOG_ERROR(Service_FS, "Failed to load seed database");
        return false;
    }
    bool found = db.Delete(title_id);
    if (found) {
        if (!db.Save()) {
            LOG_ERROR(Service_FS, "Failed to save seed database");
        }
    }
    return found;
}

u32 GetSeedCount() {
    SeedDB db;
    if (!db.Load()) {
        return 0;
    }
    return static_cast<u32>(db.GetCount());
}

} // namespace FileSys
