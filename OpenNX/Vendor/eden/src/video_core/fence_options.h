// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

namespace VideoCommon::FenceOptions {

inline std::atomic<bool> deferred_download_flushes{false};

inline void SetDeferredDownloadFlushes(bool enabled) {
    deferred_download_flushes.store(enabled, std::memory_order_relaxed);
}

inline bool DeferredDownloadFlushes() {
    return deferred_download_flushes.load(std::memory_order_relaxed);
}

}
