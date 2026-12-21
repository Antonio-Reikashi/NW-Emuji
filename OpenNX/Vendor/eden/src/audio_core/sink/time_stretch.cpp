// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "audio_core/sink/time_stretch.h"

namespace AudioCore::Sink {

namespace {
s16 ToSample(float v) {
    return static_cast<s16>(std::clamp(std::lround(v), long{std::numeric_limits<s16>::min()},
                                       long{std::numeric_limits<s16>::max()}));
}
}

TimeStretch::TimeStretch(u32 channels_, u32 sample_rate) : channels{channels_} {
    hop = std::max<std::size_t>(sample_rate / 100, 16);
    window = hop * 2;
    search = hop / 2;
    hann.resize(window);
    for (std::size_t i = 0; i < window; ++i) {
        hann[i] = 0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) /
                                          static_cast<float>(window));
    }
    Reset();
}

void TimeStretch::Reset() {
    input.clear();
    tail.clear();
    pending.clear();
    position = 0.0;
    produced = 0;
}

bool TimeStretch::Fill(std::size_t frames, const Source& source) {
    const std::size_t have = input.size() / channels;
    if (have >= frames) {
        return true;
    }
    std::vector<s16> chunk((frames - have) * channels);
    const std::size_t got = source(chunk, frames - have);
    for (std::size_t i = 0; i < got * channels; ++i) {
        input.push_back(static_cast<float>(chunk[i]));
    }
    return have + got >= frames;
}

std::size_t TimeStretch::BestOffset(std::size_t nominal) const {
    const std::size_t lo = nominal > search ? nominal - search : 0;
    const std::size_t hi = nominal + search;
    auto mono = [&](std::size_t frame) {
        float sum = 0.0f;
        for (u32 c = 0; c < channels; ++c) {
            sum += input[frame * channels + c];
        }
        return sum;
    };
    std::size_t best = nominal;
    double best_score = -std::numeric_limits<double>::infinity();
    for (std::size_t start = lo; start <= hi; start += 2) {
        double corr = 0.0, energy = 1e-9;
        for (std::size_t i = 0; i < hop; i += 2) {
            const float a = mono(hop + i);
            const float b = mono(start + i);
            corr += double(a) * b;
            energy += double(b) * b;
        }
        const double score = corr / std::sqrt(energy);
        if (score > best_score) {
            best_score = score;
            best = start;
        }
    }
    return best;
}

std::size_t TimeStretch::Render(std::span<s16> output, double rate, const Source& source) {
    rate = std::clamp(rate, 0.25, 1.0);
    const std::size_t frames = output.size() / channels;
    std::size_t consumed = 0;
    auto counting = [&](std::span<s16> out, std::size_t n) {
        const std::size_t got = source(out, n);
        consumed += got;
        return got;
    };

    produced = 0;
    while (produced < frames) {
        if (!pending.empty()) {
            const std::size_t take = std::min(frames - produced, pending.size() / channels);
            for (std::size_t i = 0; i < take * channels; ++i) {
                output[produced * channels + i] = ToSample(pending[i]);
            }
            pending.erase(pending.begin(), pending.begin() + take * channels);
            produced += take;
            continue;
        }
        const std::size_t nominal = static_cast<std::size_t>(std::max(0L, std::lround(position)));
        if (!Fill(std::max(nominal + search + window, 2 * hop), counting)) {
            break;
        }
        pending.assign(hop * channels, 0.0f);
        std::size_t start;
        if (tail.empty()) {
            start = 0;
            for (std::size_t i = 0; i < hop * channels; ++i) {
                pending[i] = input[i];
            }
        } else {
            start = BestOffset(nominal);
            for (std::size_t i = 0; i < hop; ++i) {
                for (u32 c = 0; c < channels; ++c) {
                    pending[i * channels + c] =
                        input[(start + i) * channels + c] * hann[i] + tail[i * channels + c];
                }
            }
        }
        tail.assign(hop * channels, 0.0f);
        for (std::size_t i = 0; i < hop; ++i) {
            for (u32 c = 0; c < channels; ++c) {
                tail[i * channels + c] = input[(start + hop + i) * channels + c] * hann[hop + i];
            }
        }
        input.erase(input.begin(), input.begin() + start * channels);
        position = position + rate * static_cast<double>(hop) - static_cast<double>(start);
    }
    return consumed;
}

std::size_t TimeStretch::Drain(std::span<s16> output) {
    if (!input.empty()) {
        const std::size_t from = tail.empty() ? 0 : hop * channels;
        if (input.size() > from) {
            pending.insert(pending.end(), input.begin() + from, input.end());
        }
        input.clear();
        tail.clear();
        position = 0.0;
    }
    const std::size_t take = std::min(output.size() / channels, pending.size() / channels);
    for (std::size_t i = 0; i < take * channels; ++i) {
        output[i] = ToSample(pending[i]);
    }
    pending.erase(pending.begin(), pending.begin() + take * channels);
    return take;
}

}
