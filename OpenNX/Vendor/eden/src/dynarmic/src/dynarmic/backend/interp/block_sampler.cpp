// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/block_sampler.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifdef __APPLE__
#    include <pthread/qos.h>
#endif

#include "common/logging.h"
#include "dynarmic/backend/interp/code_cache.h"
#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/common/atomic.h"

namespace Dynarmic::Backend::Interp {

namespace {

constexpr auto sample_period = std::chrono::milliseconds{1};
constexpr s64 report_period_ns = 10'000'000'000;
constexpr std::size_t reported_blocks = 5;
constexpr std::size_t reported_words = 8;
constexpr double longest_part_ms = 5;
constexpr std::size_t concentrated_blocks = 20;

std::mutex& engines_mutex = *new std::mutex;
std::vector<State*>& engines = *new std::vector<State*>;

void StartSampling() {
    static std::once_flag started;
    std::call_once(started, [] {
        std::thread{[] {
#ifdef __APPLE__
            pthread_setname_np("BlockSampler");
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
            while (true) {
                std::this_thread::sleep_for(sample_period);
                std::lock_guard lock{engines_mutex};
                for (State* s : engines) {
                    Atomic::Or(&s->halt_word, sample_request);
                }
            }
        }}.detach();
    });
}

s64 NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}

BlockSampler::BlockSampler(State& s) : state{s} {
    StartSampling();
    std::lock_guard lock{engines_mutex};
    engines.push_back(&state);
}

BlockSampler::~BlockSampler() {
    std::lock_guard lock{engines_mutex};
    std::erase(engines, &state);
}

void BlockSampler::Record(u64 fpcr_for_report) {
    Entry& entry = blocks[state.pc];
    const s64 now = NowNs();
    const s64 slept_ns = state.poll.slept_ns;
    const double part = last_ns == 0 ? 0 : std::clamp(static_cast<double>(now - last_ns - (slept_ns - last_slept_ns)) / 1e6, 0.0, longest_part_ms);
    last_ns = now;
    last_slept_ns = slept_ns;
    entry.ms += part;
    entry.link = state.reg[state.a32 ? 14 : 30];
    awake_ms += part;
    if (start_ns == 0) {
        start_ns = now;
    } else if (now - start_ns >= report_period_ns) {
        WriteHostFPCR(fpcr_for_report);
        Report();
        WriteHostFPCR(state.fpcr);
        blocks.clear();
        awake_ms = 0;
        start_ns = NowNs();
    }
}

void BlockSampler::Report() {
    std::vector<std::pair<u64, Entry>> top(blocks.begin(), blocks.end());
    const std::size_t count = std::min(top.size(), reported_blocks);
    const std::size_t sorted = std::min(top.size(), concentrated_blocks);
    std::partial_sort(top.begin(), top.begin() + static_cast<std::ptrdiff_t>(sorted), top.end(),
                      [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
    const double all = std::max(awake_ms, 1e-9);
    double concentrated = 0;
    for (std::size_t i = 0; i < sorted; i++) {
        concentrated += top[i].second.ms;
    }
    std::string line;
    for (std::size_t i = 0; i < count; i++) {
        const auto& [pc, entry] = top[i];
        const u64 address = state.a32 ? static_cast<u32>(pc) : pc;
        std::format_to(std::back_inserter(line), " | {:x} {:.1f}% lr={:x}", address, 100.0 * entry.ms / all, entry.link);
        for (std::size_t word = 0; word < reported_words; word++) {
            const std::optional<u32> code = state.cb->MemoryReadCode(address + word * 4);
            if (!code) {
                break;
            }
            std::format_to(std::back_inserter(line), " {:08x}", *code);
        }
    }
    LOG_WARNING(Core_ARM, "NWCPU blocks core={} awake_ms={:.0f} distinct={} top20={:.1f}%{}", state.conf->processor_id, awake_ms,
                top.size(), 100.0 * concentrated / all, line);
}

}
