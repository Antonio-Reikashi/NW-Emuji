// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NWTurbo.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace {
std::atomic<bool> s_enabled{false}, s_keeps{false};
std::atomic<double> s_interval{0.1};
std::atomic<uint32_t> s_round{0};

constexpr double kFastestFrame = 1.0 / 60, kUnknownFrame = 1.0 / 30;
constexpr double kLowestRate = 5;
constexpr double kMargin = 1.2;
constexpr double kLongestPress = 0.5;
}

void NWTurboConfigure(bool enabled, double interval, bool keeps)
{
    if (std::isfinite(interval))
        s_interval.store(std::clamp(interval, NW_TURBO_SHORTEST, NW_TURBO_LONGEST), std::memory_order_relaxed);
    const bool turned = s_enabled.exchange(enabled, std::memory_order_relaxed) != enabled;
    if (s_keeps.exchange(keeps, std::memory_order_relaxed) != keeps || turned) NWTurboStop();
}

bool NWTurboEnabled(void) { return s_enabled.load(std::memory_order_relaxed); }

void NWTurboStop(void) { s_round.fetch_add(1, std::memory_order_relaxed); }

bool NWTurboBusy(const NWTurbo *turbo) { return (turbo->held | turbo->repeating | turbo->gap | turbo->tap) != 0; }

uint64_t NWTurboFilter(NWTurbo *turbo, uint64_t held, uint64_t keys, double now, double rate, double poll)
{
    const uint32_t round = s_round.load(std::memory_order_relaxed);
    const bool enabled = NWTurboEnabled();
    if (!enabled || turbo->round != round) {
        turbo->held = turbo->repeating = turbo->up = turbo->gap = turbo->tap = 0;
        turbo->round = round;
        if (!enabled) return held;
    }
    const uint64_t mine = held & keys, pressed = mine & ~turbo->held;
    turbo->held = mine;
    if (!s_keeps.load(std::memory_order_relaxed)) {
        turbo->repeating &= mine;
        turbo->up &= mine;
    }
    if (!NWTurboBusy(turbo)) return held;

    if (std::isfinite(rate) && rate >= kLowestRate) turbo->frame = std::max(1 / rate, kFastestFrame);
    const double frame = turbo->frame > 0 ? turbo->frame : kUnknownFrame;
    const double shortest = poll > 0 ? frame : frame * kMargin;
    const double interval = s_interval.load(std::memory_order_relaxed);
    const double down = std::max(std::min(interval / 2, kLongestPress), shortest);
    const double up = std::max(interval - down, shortest);

    for (uint64_t left = mine | turbo->repeating | turbo->gap | turbo->tap; left; left &= left - 1) {
        const int index = __builtin_ctzll(left);
        const uint64_t bit = uint64_t(1) << index;
        double &due = turbo->due[index];
        if (pressed & bit) {
            if (turbo->repeating & bit) {
                turbo->repeating &= ~bit;
                turbo->up &= ~bit;
                turbo->gap |= bit;
                due = now + shortest;
            } else if (!((turbo->gap | turbo->tap) & bit)) {
                due = now + NW_TURBO_HOLD;
            }
            continue;
        }
        const bool first = !((turbo->repeating | turbo->gap | turbo->tap) & bit);
        if (now + (first ? 0 : poll / 2) < due) continue;
        if (turbo->gap & bit) {
            turbo->gap &= ~bit;
            turbo->tap |= bit;
            due = now + shortest;
        } else if (turbo->tap & bit) {
            turbo->tap &= ~bit;
            due = now + NW_TURBO_HOLD - shortest;
        } else {
            turbo->repeating |= bit;
            turbo->up ^= bit;
            const double length = turbo->up & bit ? up : down;
            due = std::max((first ? now : due) + length, now + shortest);
        }
    }
    return (held & ~mine) | ((mine | turbo->repeating | turbo->tap) & ~(turbo->up | turbo->gap));
}

double NWTurboNext(const NWTurbo *turbo)
{
    double next = 0;
    if (!NWTurboEnabled()) return next;
    for (uint64_t left = turbo->held | turbo->repeating | turbo->gap | turbo->tap; left; left &= left - 1) {
        const double due = turbo->due[__builtin_ctzll(left)];
        if (next == 0 || due < next) next = due;
    }
    return next;
}
