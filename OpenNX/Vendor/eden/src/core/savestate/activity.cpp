// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <utility>

#include "core/savestate/activity.h"

namespace Core::SaveState {

namespace {
std::atomic<long long> g_last_decode_ns{0};
std::atomic<int> g_open_applets{0};
std::atomic<long long> g_last_save_change_ns{0};
std::mutex g_files_mutex;
std::map<std::pair<std::string, bool>, int> g_files;

long long NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
}

void NoteVideoDecode() {
    g_last_decode_ns.store(NowNs(), std::memory_order_relaxed);
}

double SecondsSinceVideoDecode() {
    const long long last = g_last_decode_ns.load(std::memory_order_relaxed);
    return last == 0 ? 1e9 : static_cast<double>(NowNs() - last) / 1e9;
}

bool IsSaveDataPath(const std::string& host_path) {
    return host_path.find("/user/save/") != std::string::npos;
}

void NoteFileOpened(const std::string& host_path, bool writable) {
    std::scoped_lock lk{g_files_mutex};
    ++g_files[{host_path, writable}];
}

void NoteFileClosed(const std::string& host_path, bool writable) {
    std::scoped_lock lk{g_files_mutex};
    if (const auto it = g_files.find({host_path, writable}); it != g_files.end() && --it->second == 0) {
        g_files.erase(it);
    }
}

std::vector<OpenFile> OpenFiles() {
    std::scoped_lock lk{g_files_mutex};
    std::vector<OpenFile> out;
    for (const auto& [key, count] : g_files) {
        out.push_back({key.first, key.second});
    }
    return out;
}

void NoteFileChange(const std::string& host_path) {
    if (IsSaveDataPath(host_path)) {
        g_last_save_change_ns.store(NowNs(), std::memory_order_relaxed);
    }
}

double SecondsSinceSaveDataChange() {
    const long long last = g_last_save_change_ns.load(std::memory_order_relaxed);
    return last == 0 ? 1e9 : static_cast<double>(NowNs() - last) / 1e9;
}

void NoteLibraryAppletOpened() {
    g_open_applets.fetch_add(1, std::memory_order_relaxed);
}

void NoteLibraryAppletClosed() {
    g_open_applets.fetch_sub(1, std::memory_order_relaxed);
}

bool IsLibraryAppletOpen() {
    return g_open_applets.load(std::memory_order_relaxed) > 0;
}

}
