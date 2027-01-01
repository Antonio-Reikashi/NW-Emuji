// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

enum class DiskMasherResult { Good, Damaged, Protected, NotADisk };

DiskMasherResult unpackDiskMasher(const uint8_t *data, size_t size, std::vector<uint8_t> &disk);
