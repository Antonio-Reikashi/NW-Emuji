// SPDX-License-Identifier: GPL-2.0-or-later
#include "NWSysCodec.h"
#include "NWAacSyntaxInternal.h"
#include "NWH264Syntax.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace nwsyscodec {

static constexpr std::array<uint32_t, 13> kRates = {
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350,
};

uint32_t sample_rate_index(uint32_t rate) {
    uint32_t best = 4;
    uint32_t best_diff = UINT32_MAX;
    for (uint32_t i = 0; i < kRates.size(); ++i) {
        const uint32_t diff = rate > kRates[i] ? rate - kRates[i] : kRates[i] - rate;
        if (diff < best_diff) {
            best = i;
            best_diff = diff;
        }
    }
    return best;
}

bool parse_adts(std::span<const uint8_t> data, AdtsHeader &h) {
    if (data.size() < 7 || data[0] != 0xff || (data[1] & 0xf6) != 0xf0)
        return false;
    const bool protection_absent = data[1] & 1;
    h.object_type = ((data[2] >> 6) & 3) + 1;
    h.sample_rate_index = (data[2] >> 2) & 15;
    if (h.sample_rate_index >= kRates.size())
        return false;
    h.sample_rate = kRates[h.sample_rate_index];
    h.channel_config = ((data[2] & 1) << 2) | (data[3] >> 6);
    h.frame_length = ((data[3] & 3u) << 11) | (uint32_t(data[4]) << 3) | (data[5] >> 5);
    h.raw_blocks = data[6] & 3;
    h.header_length = protection_absent ? 7 : 9;
    return h.frame_length >= h.header_length;
}

namespace {
class BitWriter {
public:
    void put(uint32_t value, unsigned bits) {
        while (bits--) {
            if ((count & 7) == 0)
                bytes.push_back(0);
            if ((value >> bits) & 1)
                bytes.back() |= static_cast<uint8_t>(0x80 >> (count & 7));
            ++count;
        }
    }
    std::vector<uint8_t> bytes;
    size_t count = 0;
};

void put_rate(BitWriter &w, uint32_t rate) {
    const uint32_t index = sample_rate_index(rate);
    if (kRates[index] == rate) {
        w.put(index, 4);
    } else {
        w.put(15, 4);
        w.put(rate, 24);
    }
}
}

std::vector<uint8_t> make_asc(uint32_t object_type, uint32_t sample_rate, uint32_t channel_config, bool sbr) {
    BitWriter w;
    if (sbr) {
        w.put(5, 5);
        put_rate(w, sample_rate);
        w.put(channel_config, 4);
        put_rate(w, sample_rate * 2);
        w.put(object_type, 5);
    } else {
        w.put(object_type, 5);
        put_rate(w, sample_rate);
        w.put(channel_config, 4);
    }
    w.put(0, 3);
    return w.bytes;
}

bool parse_asc(std::span<const uint8_t> asc, AscInfo &info) {
    h264::BitReader b(asc);
    auto object_type = [&] {
        uint32_t aot = b.u(5);
        if (aot == 31)
            aot = 32 + b.u(6);
        return aot;
    };
    auto rate = [&](uint32_t &index) {
        index = b.u(4);
        if (index == 15) {
            const uint32_t r = b.u(24);
            index = sample_rate_index(r);
            return r;
        }
        return index < kRates.size() ? kRates[index] : 0u;
    };
    info = {};
    info.object_type = object_type();
    info.sample_rate = rate(info.sample_rate_index);
    info.channel_config = b.u(4);
    info.output_rate = info.sample_rate;
    if (info.object_type == 5 || info.object_type == 29) {
        info.sbr = true;
        uint32_t ext_index = 0;
        info.output_rate = rate(ext_index);
        info.object_type = object_type();
    } else if (info.object_type == 2 && asc.size() * 8 >= b.position() + 3 + 16) {
        b.u(3);
        if (b.u(11) == 0x2b7 && object_type() == 5 && b.u(1)) {
            uint32_t ext_index = 0;
            const uint32_t ext_rate = rate(ext_index);
            if (b.ok() && ext_rate) {
                info.sbr = true;
                info.output_rate = ext_rate;
            }
        }
        if (!b.ok()) {
            info.sbr = false;
            info.output_rate = info.sample_rate;
        }
        return info.sample_rate != 0;
    }
    return b.ok() && info.sample_rate && info.object_type;
}

size_t aac_frame_end(size_t size, const std::function<bool(size_t)> &decodes) {
    if (!size || !decodes(size))
        return 0;
    size_t low = 1, high = size;
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        if (decodes(mid))
            high = mid;
        else
            low = mid + 1;
    }
    return low;
}

}
