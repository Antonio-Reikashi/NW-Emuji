// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "core/savestate/ipc_journal.h"
#include "core/savestate/journal_policy.h"

namespace Core::SaveState {

namespace {


struct Rule {
    std::string_view handler;
    u32 first;
    u32 last;
};

constexpr std::array TransientCommands{
    Rule{"IFile", 0, 6},
    Rule{"IFileSystem", 0, 7},
    Rule{"IFileSystem", 10, 16},
    Rule{"fsp-srv", 21, 37},
    Rule{"fsp-srv", 57, 59},
    Rule{"fsp-srv", 69, 71},
    Rule{"fsp-srv", 1005, 1011},
    Rule{"fsp-srv", 1016, 1016},
    Rule{"IMultiCommitManager", 2, 2},
    Rule{"ISaveDataInfoReader", 0, 0},
    Rule{"IAudioRenderer", 0, 4},
    Rule{"IAudioRenderer", 9, 10},
    Rule{"IAudioRenderer", 13, 13},
    Rule{"IAudioOut", 0, 0},
    Rule{"IAudioOut", 3, 3},
    Rule{"IAudioOut", 5, 11},
    Rule{"IAudioOut", 13, 13},
    Rule{"IAudioDevice", 0, 0},
    Rule{"IAudioDevice", 2, 3},
    Rule{"IAudioDevice", 5, 6},
    Rule{"IAudioDevice", 8, 10},
    Rule{"IAudioDevice", 13, 14},
    Rule{"hid", 80, 80},
    Rule{"hid", 82, 83},
    Rule{"hid", 101, 101},
    Rule{"hid", 108, 108},
    Rule{"hid", 121, 121},
    Rule{"hid", 129, 129},
    Rule{"hid", 131, 131},
    Rule{"hid", 200, 202},
    Rule{"hid", 205, 208},
    Rule{"hid", 211, 212},
    Rule{"hid", 1001, 1001},
    Rule{"ICommonStateGetter", 5, 9},
    Rule{"ICommonStateGetter", 50, 50},
    Rule{"ICommonStateGetter", 55, 55},
    Rule{"ICommonStateGetter", 60, 60},
    Rule{"ICommonStateGetter", 62, 62},
    Rule{"ISelfController", 63, 63},
    Rule{"ISelfController", 65, 65},
    Rule{"ISelfController", 69, 69},
    Rule{"ISelfController", 90, 90},
    Rule{"IApplicationFunctions", 20, 20},
    Rule{"IApplicationFunctions", 25, 28},
    Rule{"ISystemClock", 0, 0},
    Rule{"ISystemClock", 2, 2},
    Rule{"ISteadyClock", 0, 0},
    Rule{"ISteadyClock", 2, 2},
    Rule{"ISteadyClock", 100, 200},
    Rule{"ITimeZoneService", 0, 5},
    Rule{"ITimeZoneService", 100, 202},
    Rule{"time:u", 102, 102},
    Rule{"time:u", 200, 501},
    Rule{"bsd:u", 2, 40},
    Rule{"bsd:s", 2, 40},
    Rule{"bsd:a", 2, 40},
    Rule{"sfdnsres", 0, 15},
    Rule{"ISslConnection", 0, 35},
    Rule{"mm:u", 3, 3},
    Rule{"mm:u", 7, 7},
    Rule{"ILogger", 0, 0},
    Rule{"psm", 0, 0},
    Rule{"IPsmServer", 0, 0},
    Rule{"IRequest", 0, 1},
    Rule{"nifm:u", 12, 18},
    Rule{"IGeneralService", 12, 18},
    Rule{"IHardwareOpusDecoder", 0, 0},
    Rule{"IHardwareOpusDecoder", 2, 2},
    Rule{"IHardwareOpusDecoder", 4, 9},
};

bool IsTransientCommand(std::string_view handler, u32 command) {
    return std::any_of(TransientCommands.begin(), TransientCommands.end(), [&](const Rule& r) {
        return r.handler == handler && command >= r.first && command <= r.last;
    });
}

bool DriverRequestLeavesState(std::span<const u32> message, DriverDevice device) {
    const auto args = RequestArgs(message);
    if (args.size() < 2) {
        return true;
    }
    const u32 group = (args[1] >> 8) & 0xFF;
    const u32 number = args[1] & 0xFF;
    switch (device) {
    case DriverDevice::Memory:
    case DriverDevice::Query:
        return false;
    case DriverDevice::AddressSpace:
        return group == 'A' && (number == 0x01 || number == 0x09);
    case DriverDevice::Channel:
        return !(group == 'H' && (number == 0x08 || number == 0x1B));
    case DriverDevice::Control:
        return !(group == 0x00 && (number < 0x1F || number > 0x21));
    case DriverDevice::Media:
        return group == 'H' || number == 0x07;
    case DriverDevice::Display:
        return false;
    case DriverDevice::Unknown:
        return true;
    }
    return true;
}

bool IsSelfContained(std::string_view handler) {
    constexpr std::array names{
        std::string_view{"IFile"},           std::string_view{"IDirectory"},
        std::string_view{"IFileSystem"},     std::string_view{"IStorage"},
        std::string_view{"IStorageAccessor"}, std::string_view{"ISaveDataInfoReader"},
        std::string_view{"IProfile"},        std::string_view{"IMultiCommitManager"},
        std::string_view{"ISslConnection"},  std::string_view{"IHardwareOpusDecoder"},
    };
    return std::find(names.begin(), names.end(), handler) != names.end();
}

bool OnlyMakesObjects(std::string_view handler, u32 command) {
    if (handler == "fsp-srv") {
        return command == 2 || command == 7 || command == 8 || command == 18 ||
               (command >= 51 && command <= 53) || command == 61 || command == 62 ||
               (command >= 200 && command <= 205) || command == 1200;
    }
    if (handler == "IFileSystem") {
        return command == 8 || command == 9;
    }
    return (handler == "IStorage" && command == 0) || (handler == "acc:u0" && command == 5) ||
           (handler == "ISslContext" && command == 2) || (handler == "sm:" && command == 1) ||
           (handler == "audren:u" && (command == 2 || command == 4)) ||
           (handler == "hwopus" && command <= 6 && command % 2 == 0);
}

using SettingKey = std::tuple<std::string_view, u64, u32, u32>;
std::optional<SettingKey> RepeatedSetting(const JournalEntry& e) {
    if (e.name == "mm:u" && (e.command == 2 || e.command == 6)) {
        const auto args = RequestArgs(e.message);
        return SettingKey{"mm:u", e.target, e.command, args.empty() ? 0 : args[0]};
    }
    if (e.name == "IAudioDevice" && (e.command == 1 || e.command == 7)) {
        return SettingKey{"IAudioDevice", 0, 0, 0};
    }
    return std::nullopt;
}

using ObjectKey = std::pair<u64, u32>;
constexpr u32 WholeSession = 0xFFFFFFFF;

bool IsCommand(const JournalEntry& e) {
    return e.command_type == 4 || e.command_type == 6 || e.command_type >= 16;
}

bool CopiesSession(const JournalEntry& e) {
    return (e.command_type == 5 || e.command_type == 7) && (e.command == 2 || e.command == 4);
}

}

size_t PayloadStart(std::span<const u32> words) {
    if (words.size() < 3 || (words[1] & 0x80000000u) == 0) {
        return 2;
    }
    const u32 desc = words[2];
    return 3 + ((desc & 1) != 0 ? 2 : 0) + ((desc >> 1) & 0xF) + ((desc >> 5) & 0xF);
}

std::span<const u32> RequestArgs(std::span<const u32> message) {
    for (size_t i = PayloadStart(message); i + 4 < message.size(); ++i) {
        if (message[i] == RequestMagic) {
            return message.subspan(i + 4);
        }
    }
    return {};
}

bool ReplyResult(std::span<const u32> message, u32& result) {
    for (size_t i = PayloadStart(message); i + 2 < message.size(); ++i) {
        if (message[i] == ReplyMagic) {
            result = message[i + 2];
            return true;
        }
    }
    return false;
}

void PlaceBuffers(std::span<u32> words, const std::function<u64(u64, u64)>& place) {
    if (words.size() < 2) {
        return;
    }
    const u32 pointers = (words[0] >> 16) & 0xF;
    const u32 mapped = ((words[0] >> 20) & 0xF) + ((words[0] >> 24) & 0xF) + (words[0] >> 28);
    size_t at = PayloadStart(words);
    for (u32 i = 0; i < pointers && at + 2 <= words.size(); ++i, at += 2) {
        u32& head = words[at];
        const u64 address = u64{words[at + 1]} | (u64{(head >> 12) & 0xF} << 32) |
                            (u64{(head >> 6) & 0x7} << 36);
        const u64 size = head >> 16;
        if (address == 0 || size == 0) {
            continue;
        }
        const u64 moved = place(address, size);
        head = (head & ~((0xFu << 12) | (0x7u << 6))) |
               (static_cast<u32>((moved >> 32) & 0xF) << 12) |
               (static_cast<u32>((moved >> 36) & 0x7) << 6);
        words[at + 1] = static_cast<u32>(moved);
    }
    for (u32 i = 0; i < mapped && at + 3 <= words.size(); ++i, at += 3) {
        u32& tail = words[at + 2];
        const u64 address = u64{words[at + 1]} | (u64{tail >> 28} << 32) |
                            (u64{(tail >> 2) & 0x7} << 36);
        const u64 size = u64{words[at]} | (u64{(tail >> 24) & 0xF} << 32);
        if (address == 0 || size == 0) {
            continue;
        }
        const u64 moved = place(address, size);
        tail = (tail & ~((0xFu << 28) | (0x7u << 2))) |
               (static_cast<u32>((moved >> 32) & 0xF) << 28) |
               (static_cast<u32>((moved >> 36) & 0x7) << 2);
        words[at + 1] = static_cast<u32>(moved);
    }
}

DriverDevice DriverDeviceFromName(std::string_view path) {
    if (path.starts_with("/dev/nvhost-as-gpu")) {
        return DriverDevice::AddressSpace;
    }
    if (path.starts_with("/dev/nvhost-ctrl-gpu")) {
        return DriverDevice::Query;
    }
    if (path.starts_with("/dev/nvhost-ctrl")) {
        return DriverDevice::Control;
    }
    if (path.starts_with("/dev/nvhost-gpu")) {
        return DriverDevice::Channel;
    }
    if (path.starts_with("/dev/nvmap")) {
        return DriverDevice::Memory;
    }
    if (path.starts_with("/dev/nvhost-nvdec") || path.starts_with("/dev/nvhost-vic") ||
        path.starts_with("/dev/nvhost-nvjpg")) {
        return DriverDevice::Media;
    }
    if (path.starts_with("/dev/nvdisp")) {
        return DriverDevice::Display;
    }
    return DriverDevice::Unknown;
}

bool LeavesState(std::string_view handler, u32 command, std::span<const u32> message,
                 bool has_output_buffer, DriverDevice device) {
    if (handler.starts_with("nvdrv") && (command == 1 || command == 11 || command == 12)) {
        return DriverRequestLeavesState(message, device);
    }
    if (handler == "IHOSBinderDriver" && (command == 0 || command == 3)) {
        const auto args = RequestArgs(message);
        return !(args.size() >= 2 && (args[1] == 3 || (args[1] >= 7 && args[1] <= 9) || args[1] == 17));
    }
    if (handler == "IStorage") {
        return !((command == 0 && has_output_buffer) || command == 4);
    }
    return !IsTransientCommand(handler, command);
}

bool IsMeasurement(const JournalEntry& e, size_t word) {
    return e.name == "IHardwareOpusDecoder" && e.command >= 4 && e.command <= 9 &&
           (word == 6 || word == 7);
}

void DropTransient(std::vector<JournalEntry>& entries) {
    std::erase_if(entries, [](const JournalEntry& e) {
        return e.kind == JournalEntry::Kind::Request && e.closes_object == 0 &&
               (e.command_type == 4 || e.command_type == 6 || e.command_type >= 16) &&
               IsTransientCommand(e.name, e.command);
    });
}

bool ControlLeavesState(u32 command) {
    return command != 3;
}

void PruneHistory(std::vector<JournalEntry>& entries) {
    std::map<u64, u64> first_of;
    std::map<u64, std::vector<u64>> group;
    const auto first = [&](u64 session) {
        const auto it = first_of.find(session);
        return it == first_of.end() ? session : it->second;
    };
    const auto object = [&](u64 session, u32 id) {
        return id == WholeSession ? ObjectKey{session, id} : ObjectKey{first(session), id};
    };
    for (const auto& e : entries) {
        if (e.kind == JournalEntry::Kind::Request && CopiesSession(e)) {
            for (const u64 copy : e.outputs) {
                first_of[copy] = first(e.target);
                group[first(e.target)].push_back(copy);
            }
        }
    }

    std::set<ObjectKey> closed;
    for (const auto& e : entries) {
        if (e.kind == JournalEntry::Kind::SessionClosed) {
            closed.emplace(e.target, WholeSession);
        } else if (e.closes_object != 0) {
            closed.insert(object(e.target, e.closes_object));
        }
    }
    const auto is_gone = [&](const ObjectKey& key) {
        if (closed.contains(key)) {
            return true;
        }
        const auto it = group.find(key.first);
        return closed.contains(ObjectKey{key.first, WholeSession}) &&
               (key.second == WholeSession || it == group.end() ||
                std::all_of(it->second.begin(), it->second.end(),
                            [&](u64 copy) { return closed.contains({copy, WholeSession}); }));
    };

    std::vector<bool> drop(entries.size());
    std::set<ObjectKey> forgotten;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        if (e.kind != JournalEntry::Kind::Request || e.closes_object != 0) {
            continue;
        }
        const bool only_makes =
            CopiesSession(e) || (IsCommand(e) && OnlyMakesObjects(e.name, e.command));
        const bool outputs_gone =
            std::all_of(e.output_objects.begin(), e.output_objects.end(),
                        [&](u32 id) { return is_gone(object(e.target, id)); }) &&
            std::all_of(e.outputs.begin(), e.outputs.end(), [&](u64 origin) {
                return origin == 0 || is_gone({origin, WholeSession});
            });
        const ObjectKey self = object(e.target, e.target_object != 0 ? e.target_object : WholeSession);
        const bool self_gone = IsSelfContained(e.name) && is_gone(self);
        if (!outputs_gone || (!only_makes && !self_gone)) {
            continue;
        }
        drop[i] = true;
        for (const u32 id : e.output_objects) {
            forgotten.insert(object(e.target, id));
        }
        for (const u64 origin : e.outputs) {
            if (origin != 0) {
                forgotten.emplace(origin, WholeSession);
            }
        }
    }
    std::set<SettingKey> seen;
    for (size_t i = entries.size(); i-- > 0;) {
        const auto& e = entries[i];
        if (drop[i] || e.kind != JournalEntry::Kind::Request || e.closes_object != 0 || !IsCommand(e)) {
            continue;
        }
        if (const auto setting = RepeatedSetting(e)) {
            drop[i] = !seen.insert(*setting).second;
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        std::set<ObjectKey> needed;
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& e = entries[i];
            if (drop[i] || e.kind != JournalEntry::Kind::Request) {
                continue;
            }
            if (e.closes_object != 0) {
                if (!forgotten.contains(object(e.target, e.closes_object))) {
                    needed.emplace(e.target, WholeSession);
                }
                continue;
            }
            needed.emplace(e.target, WholeSession);
            if (e.target_object != 0) {
                needed.insert(object(e.target, e.target_object));
            }
            for (const auto& in : e.input_objects) {
                needed.emplace(in.origin, WholeSession);
            }
        }
        for (size_t i = 0; i < entries.size(); ++i) {
            if (!drop[i]) {
                continue;
            }
            const auto& e = entries[i];
            const bool used =
                std::any_of(e.output_objects.begin(), e.output_objects.end(),
                            [&](u32 id) { return needed.contains(object(e.target, id)); }) ||
                std::any_of(e.outputs.begin(), e.outputs.end(), [&](u64 origin) {
                    return origin != 0 && needed.contains({origin, WholeSession});
                });
            if (used) {
                drop[i] = false;
                changed = true;
                for (const u32 id : e.output_objects) {
                    forgotten.erase(object(e.target, id));
                }
                for (const u64 origin : e.outputs) {
                    forgotten.erase({origin, WholeSession});
                }
            }
        }
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        if (e.kind == JournalEntry::Kind::SessionClosed) {
            drop[i] = forgotten.contains({e.target, WholeSession});
        } else if (e.closes_object != 0) {
            drop[i] = forgotten.contains(object(e.target, e.closes_object));
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!drop[i]) {
            if (kept != i) {
                entries[kept] = std::move(entries[i]);
            }
            ++kept;
        }
    }
    entries.resize(kept);
}

std::string HistoryFault(const std::vector<JournalEntry>& entries, std::set<u64>& known,
                         const std::function<bool(const JournalEntry&, size_t)>& not_needed) {
    for (const auto& e : entries) {
        switch (e.kind) {
        case JournalEntry::Kind::NamedConnect:
            known.insert(e.target);
            break;
        case JournalEntry::Kind::SessionClosed:
            known.erase(e.target);
            break;
        case JournalEntry::Kind::Request:
            if (e.command_type == 2 || e.command_type == 15) {
                break;
            }
            if (!known.contains(e.target)) {
                return std::format("request {} to {} refers to a session that nothing opened", e.seq,
                                   e.name);
            }
            for (size_t i = 0; i < e.input_objects.size(); ++i) {
                if (!known.contains(e.input_objects[i].origin) && !not_needed(e, i)) {
                    return std::format("request {} to {} needs an object that nothing made", e.seq,
                                       e.name);
                }
            }
            for (const u64 made : e.outputs) {
                if (made != 0) {
                    known.insert(made);
                }
            }
            break;
        }
    }
    return {};
}

}
