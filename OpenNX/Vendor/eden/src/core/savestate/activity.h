// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

namespace Core::SaveState {

void NoteVideoDecode();
double SecondsSinceVideoDecode();

void NoteFileOpened(const std::string& host_path, bool writable);
void NoteFileClosed(const std::string& host_path, bool writable);
struct OpenFile {
    std::string path;
    bool writable{};
};
std::vector<OpenFile> OpenFiles();

void NoteFileChange(const std::string& host_path);
double SecondsSinceSaveDataChange();
bool IsSaveDataPath(const std::string& host_path);

void NoteLibraryAppletOpened();
void NoteLibraryAppletClosed();
bool IsLibraryAppletOpen();

}
