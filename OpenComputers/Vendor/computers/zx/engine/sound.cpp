// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sound.hpp"
#include <cmath>

namespace nwzx {

struct StepTable {
    int32_t v[Mixer::kPhases][Mixer::kTaps];
    StepTable() {
        for (int p = 0; p < Mixer::kPhases; p++) {
            double w[Mixer::kTaps], total = 0;
            for (int n = 0; n < Mixer::kTaps; n++) {
                double x = n - (Mixer::kTaps / 2 - 1) - double(p) / Mixer::kPhases;
                double y = x * 0.9 * M_PI;
                double window = 0.5 + 0.5 * std::cos(M_PI * std::clamp(x / (Mixer::kTaps / 2), -1.0, 1.0));
                w[n] = (std::fabs(y) < 1e-9 ? 1 : std::sin(y) / y) * window;
                total += w[n];
            }
            int32_t rest = 32768;
            for (int n = 0; n < Mixer::kTaps; n++) {
                v[p][n] = int32_t(std::lround(w[n] / total * 32768));
                rest -= v[p][n];
            }
            v[p][Mixer::kTaps / 2] += rest;
        }
    }
};
static const StepTable kStep;

void Mixer::start(u32 hz) {
    clock = hz;
    fraction = 0;
    sum = slow = 0;
    count = 0;
    std::fill(std::begin(pending), std::end(pending), 0);
}

void Mixer::step(u32 t, int delta) {
    u64 at = fraction + u64(t) * kRate;
    u32 index = u32(at / clock);
    if (index >= kLength) return;
    const int32_t *w = kStep.v[(at % clock) * kPhases / clock];
    int64_t *p = pending + index;
    for (int n = 0; n < kTaps; n++) p[n] += int64_t(w[n]) * delta;
}

void Mixer::finish(u32 frame) {
    u64 total = fraction + u64(frame) * kRate;
    count = std::min(u32(total / clock), u32(kLength - 64));
    fraction = u32(total % clock);
    for (unsigned n = 0; n < count; n++) {
        sum += pending[n];
        int64_t x = sum >> 7;
        slow += (x - slow) >> 9;
        output[n] = int16_t(std::clamp<int64_t>((x - slow) >> 8, -32768, 32767));
    }
    unsigned rest = unsigned(kLength + kTaps) - count;
    memmove(pending, pending + count, rest * sizeof *pending);
    memset(pending + rest, 0, count * sizeof *pending);
}

static constexpr int kVolume[16] = {0, 65, 94, 137, 200, 296, 419, 698, 823, 1332, 1899, 2423, 3201, 4130, 5236, 6500};

void Tone::reset() {
    memset(reg, 0, sizeof reg);
    reg[7] = 0xFF;
    selected = 0;
    for (auto &x : left) x = 1;
    noiseLeft = envelopeLeft = 2;
    level = 0;
    shift = 1;
    position = 0;
    stopped = false;
    next = 16;
    current = 0;
}

int Tone::envelope() const {
    u8 shape = reg[13] & 15;
    bool attack = shape & 4;
    if (stopped) {
        if (!(shape & 8)) return 0;
        return (attack != bool(shape & 2)) ? 15 : 0;
    }
    bool up = attack != bool(level & 0x10);
    return up ? position : 15 - position;
}

int Tone::mix() const {
    int total = 0;
    bool noise = shift & 1;
    for (int n = 0; n < 3; n++) {
        bool on = ((level >> n & 1) | (reg[7] >> n & 1)) && (noise || (reg[7] >> (n + 3) & 1));
        if (!on) continue;
        u8 v = reg[8 + n];
        total += kVolume[(v & 16) ? envelope() : v & 15];
    }
    return total;
}

void Tone::run(u32 t, Mixer &m) {
    while (next <= t) {
        u32 jump = (t - next) / 16 + 1;
        jump = std::min({jump, left[0], left[1], left[2], noiseLeft, envelopeLeft});
        u32 at = next + (jump - 1) * 16;
        next = at + 16;
        for (int n = 0; n < 3; n++) {
            if ((left[n] -= jump) == 0) {
                left[n] = tonePeriod(n);
                level ^= u8(1 << n);
            }
        }
        if ((noiseLeft -= jump) == 0) {
            noiseLeft = noisePeriod();
            shift = shift >> 1 | ((shift ^ shift >> 3) & 1) << 16;
        }
        if ((envelopeLeft -= jump) == 0) {
            envelopeLeft = envelopePeriod();
            if (!stopped && ++position == 16) {
                position = 0;
                u8 shape = reg[13] & 15;
                if (!(shape & 8) || (shape & 1)) stopped = true;
                else if (shape & 2) level ^= 0x10;
            }
        }
        int now = mix();
        if (now != current) {
            m.step(at, now - current);
            current = now;
        }
    }
}

void Tone::write(u32 t, u8 v, Mixer &m) {
    run(t, m);
    auto adjust = [](u32 &counter, u32 before, u32 after) {
        u32 passed = before > counter ? before - counter : 0;
        counter = after > passed ? after - passed : 1;
    };
    u8 r = selected;
    if (r < 6) {
        u32 before = tonePeriod(r / 2);
        reg[r] = v;
        adjust(left[r / 2], before, tonePeriod(r / 2));
    } else if (r == 6) {
        u32 before = noisePeriod();
        reg[r] = v;
        adjust(noiseLeft, before, noisePeriod());
    } else if (r == 11 || r == 12) {
        u32 before = envelopePeriod();
        reg[r] = v;
        adjust(envelopeLeft, before, envelopePeriod());
    } else {
        reg[r] = v;
        if (r == 13) {
            position = 0;
            stopped = false;
            level &= u8(~0x10);
            envelopeLeft = envelopePeriod();
        }
    }
    int now = mix();
    if (now != current) {
        m.step(t, now - current);
        current = now;
    }
}

u8 Tone::read() const {
    static constexpr u8 mask[16] = {255, 15, 255, 15, 255, 15, 31, 255, 31, 31, 31, 255, 255, 15, 255, 255};
    if (selected >= 14 && !(reg[7] & (selected == 14 ? 0x40 : 0x80))) return 0xFF;
    return reg[selected] & mask[selected];
}

void Tone::setAll(const u8 *regs, u8 select) {
    memcpy(reg, regs, 16);
    selected = select & 15;
    for (int n = 0; n < 3; n++) left[n] = tonePeriod(n);
    noiseLeft = noisePeriod();
    envelopeLeft = envelopePeriod();
    position = 0;
    stopped = false;
    level &= 7;
}

}
