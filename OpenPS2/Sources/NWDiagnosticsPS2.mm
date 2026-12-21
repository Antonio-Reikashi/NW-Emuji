// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWDiagnostics.h"
#import "NWDiagnosticsEngines.h"

#include "pcsx2/PerformanceMetrics.h"
#include "pcsx2/VMManager.h"

namespace {
uint32_t g_historyPos = 0;
bool g_historyPrimed = false;
}

void NWDiagReadPS2(NWDiagPS2Sample *out) {
    *out = NWDiagPS2Sample{};
    if (!VMManager::HasValidVM() || VMManager::GetState() != VMState::Running) {
        g_historyPrimed = false;
        return;
    }
    PerformanceMetrics::WindowSnapshot window;
    if (PerformanceMetrics::TryGetWindowSnapshot(&window)) {
        out->valid = YES;
        out->speed = window.speed;
        out->eeUsage = float(window.ee_usage);
        out->gsUsage = window.gs_usage + (window.has_gs_back_thread ? window.gs_back_usage : 0.0f);
        out->vuUsage = window.vu_usage;
        out->iopUsage = window.has_iop_thread ? window.iop_usage : -1.0f;
        out->gpuUsage = window.has_gpu_timer ? window.gpu_usage : -1.0f;
        out->eeMs = window.ee_ms;
        out->gsMs = window.gs_ms + (window.has_gs_back_thread ? window.gs_back_ms : 0.0f);
        out->gpuMs = window.has_gpu_timer ? window.gpu_ms : -1.0f;
    }
    out->frameNumber = PerformanceMetrics::GetFrameNumber();
    out->internalFPS = PerformanceMetrics::IsInternalFPSValid() ? PerformanceMetrics::GetInternalFPS() : -1.0f;
    const auto &history = PerformanceMetrics::GetFrameTimeHistory();
    const uint32_t size = PerformanceMetrics::NUM_FRAME_TIME_SAMPLES;
    const uint32_t pos = PerformanceMetrics::GetFrameTimeHistoryPos() % size;
    if (g_historyPrimed) {
        const uint32_t fresh = (pos + size - g_historyPos) % size;
        float window_ms[PerformanceMetrics::NUM_FRAME_TIME_SAMPLES];
        for (uint32_t i = 0; i < fresh; i++)
            window_ms[i] = history[(g_historyPos + i) % size];
        out->frames = NWDiagPercentiles(window_ms, int(fresh), &out->p50, &out->p95, &out->maxMs);
    }
    g_historyPos = pos;
    g_historyPrimed = true;
}
