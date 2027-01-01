// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "common.hpp"

namespace nwzx {

struct Mixer {
    static constexpr int kTaps = 16, kPhases = 64, kLength = 2048;
    static constexpr u32 kRate = 48000;
    int64_t pending[kLength + kTaps];
    int64_t sum, slow;
    u32 clock, fraction;
    int16_t output[kLength];
    unsigned count;

    void start(u32 hz);
    void step(u32 t, int delta);
    void finish(u32 frame);
    template <class S> void sync(S &s) {
        for (int n = 0; n < 2 * kTaps + 8; n++) s(pending[n]);
        s(sum);
        s(slow);
        s(fraction);
        if (S::loading) {
            std::fill(pending + 2 * kTaps + 8, pending + kLength + kTaps, 0);
            fraction %= clock;
            constexpr int64_t limit = int64_t(1) << 40;
            for (auto &x : pending) x = std::clamp(x, -limit, limit);
            sum = std::clamp(sum, -limit, limit);
            slow = std::clamp(slow, -limit, limit);
            count = 0;
        }
    }
};

struct Tone {
    u8 reg[16];
    u8 selected;
    u32 left[3], noiseLeft, envelopeLeft;
    u8 level;
    u32 shift;
    u8 position;
    bool stopped;
    u32 next;
    int current;

    void reset();
    void run(u32 t, Mixer &m);
    void write(u32 t, u8 v, Mixer &m);
    u8 read() const;
    void setAll(const u8 *regs, u8 select);
    template <class S> void sync(S &s) {
        s.bytes(reg, 16);
        s(selected);
        for (auto &x : left) s(x);
        s(noiseLeft);
        s(envelopeLeft);
        s(level);
        s(shift);
        s(position);
        s(stopped);
        s(next);
        s(current);
        if (S::loading) {
            selected &= 15;
            position &= 15;
            for (auto &x : left) x = std::clamp(x, 1u, 8192u);
            noiseLeft = std::clamp(noiseLeft, 1u, 128u);
            envelopeLeft = std::clamp(envelopeLeft, 1u, 262144u);
            next = std::min(next, 4096u);
            current = mix();
        }
    }

private:
    u32 tonePeriod(int n) const { return std::max(1u, u32(reg[n * 2] | (reg[n * 2 + 1] & 15) << 8)); }
    u32 noisePeriod() const { return 2 * std::max(1, reg[6] & 31); }
    u32 envelopePeriod() const { return 2 * std::max(1, reg[11] | reg[12] << 8); }
    int envelope() const;
    int mix() const;
};

}
