// SPDX-License-Identifier: GPL-2.0-or-later
#include "NWSysCodec.h"
#include "NWSysEngine.h"
#include "NWAacSyntaxInternal.h"

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <unordered_map>

namespace nwsyscodec {
namespace {

constexpr int32_t kColorYUV420Planar = 19;
constexpr int32_t kColorYUV420SemiPlanar = 21;
constexpr int32_t kColorYUV420Flexible = 0x7F420888;

AMediaCodec *create_codec(const char *const *names, const char *mime) {
    for (const char *const *name = names; *name; ++name) {
        if (AMediaCodec *codec = AMediaCodec_createCodecByName(*name))
            return codec;
    }
    return AMediaCodec_createDecoderByType(mime);
}

int32_t get_int(AMediaFormat *format, const char *key, int32_t fallback) {
    int32_t value = 0;
    return AMediaFormat_getInt32(format, key, &value) ? value : fallback;
}

}

namespace detail {
namespace {

class MediaCodecVideo final : public VideoEngine {
public:
    explicit MediaCodecVideo(PlaneLayout layout) : layout(layout) {}
    ~MediaCodecVideo() override { close(); }

    bool configure(std::span<const std::span<const uint8_t>> sps_units, std::span<const std::span<const uint8_t>> pps_units,
        const h264::Sps &active) override {
        if (sps_units.empty() || pps_units.empty())
            return false;
        std::vector<uint8_t> csd0, csd1;
        static constexpr uint8_t start[4] = {0, 0, 0, 1};
        for (const auto &unit : sps_units) {
            csd0.insert(csd0.end(), start, start + 4);
            csd0.insert(csd0.end(), unit.begin(), unit.end());
        }
        for (const auto &unit : pps_units) {
            csd1.insert(csd1.end(), start, start + 4);
            csd1.insert(csd1.end(), unit.begin(), unit.end());
        }
        sps = active;
        if (codec && csd0 == current_csd0 && csd1 == current_csd1)
            return true;
        if (codec && current_width == active.coded_width() && current_height == active.coded_height()) {
            current_csd0 = csd0;
            current_csd1 = csd1;
            pending_config = csd0;
            pending_config.insert(pending_config.end(), csd1.begin(), csd1.end());
            return true;
        }
        close();
        static const char *const names[] = {"c2.android.avc.decoder", "OMX.google.h264.decoder", nullptr};
        codec = create_codec(names, "video/avc");
        if (!codec)
            return false;
        AMediaFormat *format = AMediaFormat_new();
        AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, "video/avc");
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, static_cast<int32_t>(active.coded_width()));
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, static_cast<int32_t>(active.coded_height()));
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_COLOR_FORMAT, kColorYUV420Flexible);
        AMediaFormat_setBuffer(format, "csd-0", csd0.data(), csd0.size());
        AMediaFormat_setBuffer(format, "csd-1", csd1.data(), csd1.size());
        const bool ok = AMediaCodec_configure(codec, format, nullptr, nullptr, 0) == AMEDIA_OK &&
            AMediaCodec_start(codec) == AMEDIA_OK;
        AMediaFormat_delete(format);
        if (!ok) {
            close();
            return false;
        }
        current_csd0 = std::move(csd0);
        current_csd1 = std::move(csd1);
        current_width = active.coded_width();
        current_height = active.coded_height();
        stride = static_cast<int32_t>(current_width);
        slice_height = static_cast<int32_t>(current_height);
        color = kColorYUV420Planar;
        return true;
    }

    bool submit(std::span<const uint8_t>, std::span<const uint8_t> annexb, uint64_t tag, bool) override {
        if (!codec)
            return false;
        std::vector<uint8_t> data;
        std::span<const uint8_t> input = annexb;
        if (!pending_config.empty()) {
            data = std::move(pending_config);
            pending_config.clear();
            data.insert(data.end(), annexb.begin(), annexb.end());
            input = data;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        ssize_t index = -1;
        while ((index = AMediaCodec_dequeueInputBuffer(codec, 2000)) < 0) {
            drain_output(0);
            if (std::chrono::steady_clock::now() > deadline)
                return false;
        }
        size_t capacity = 0;
        uint8_t *buffer = AMediaCodec_getInputBuffer(codec, static_cast<size_t>(index), &capacity);
        if (!buffer || capacity < input.size()) {
            AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, 0, 0, 0);
            return false;
        }
        std::memcpy(buffer, input.data(), input.size());
        if (AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, input.size(), tag, 0) != AMEDIA_OK)
            return false;
        submitted.push_back(tag);
        drain_output(0);
        return true;
    }

    Take take(uint64_t tag, Picture &out) override {
        if (!codec)
            return Take::Gone;
        for (int attempt = 0; attempt < 10; ++attempt) {
            auto it = done.find(tag);
            if (it != done.end()) {
                out = std::move(it->second);
                done.erase(it);
                forget(tag);
                return Take::Ready;
            }
            if (lost(tag))
                return Take::Gone;
            drain_output(3000);
        }
        return lost(tag) ? Take::Gone : Take::NotYet;
    }

    void discard(uint64_t tag) override {
        done.erase(tag);
        forget(tag);
    }

    void finish() override {
        if (!codec)
            return;
        ssize_t index = AMediaCodec_dequeueInputBuffer(codec, 50000);
        if (index >= 0) {
            AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, 0, 0,
                AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
            eos = false;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            while (!eos && std::chrono::steady_clock::now() < deadline)
                drain_output(5000);
        }
        AMediaCodec_flush(codec);
        submitted.clear();
    }

    void reset() override {
        if (codec)
            AMediaCodec_flush(codec);
        done.clear();
        submitted.clear();
        pending_config.clear();
    }

private:
    void forget(uint64_t tag) {
        auto it = std::find(submitted.begin(), submitted.end(), tag);
        if (it != submitted.end())
            submitted.erase(it);
    }

    bool lost(uint64_t tag) const {
        auto it = std::find(submitted.begin(), submitted.end(), tag);
        if (it == submitted.end())
            return true;
        size_t later_done = 0;
        for (const auto &[t, picture] : done)
            later_done += t > tag;
        return later_done > 16;
    }

    void drain_output(int64_t timeout_us) {
        for (;;) {
            AMediaCodecBufferInfo info;
            const ssize_t index = AMediaCodec_dequeueOutputBuffer(codec, &info, timeout_us);
            timeout_us = 0;
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                AMediaFormat *format = AMediaCodec_getOutputFormat(codec);
                color = get_int(format, AMEDIAFORMAT_KEY_COLOR_FORMAT, color);
                stride = get_int(format, AMEDIAFORMAT_KEY_STRIDE, get_int(format, AMEDIAFORMAT_KEY_WIDTH, stride));
                slice_height = get_int(format, "slice-height", get_int(format, AMEDIAFORMAT_KEY_HEIGHT, slice_height));
                AMediaFormat_delete(format);
                continue;
            }
            if (index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
                continue;
            if (index < 0)
                return;
            if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)
                eos = true;
            size_t size = 0;
            const uint8_t *buffer = AMediaCodec_getOutputBuffer(codec, static_cast<size_t>(index), &size);
            if (buffer && info.size > 0) {
                const uint8_t *base = buffer + info.offset;
                const size_t y_stride = static_cast<size_t>(std::max(stride, 1));
                const size_t rows = static_cast<size_t>(std::max(slice_height, 1));
                const uint64_t tag = static_cast<uint64_t>(info.presentationTimeUs);
                Picture &picture = done[tag];
                if (color == kColorYUV420SemiPlanar) {
                    fill_picture(picture, sps, layout, base, y_stride, base + y_stride * rows, y_stride,
                        current_width, current_height);
                } else {
                    const uint8_t *u = base + y_stride * rows;
                    const uint8_t *v = u + (y_stride / 2) * ((rows + 1) / 2);
                    fill_picture(picture, sps, layout, base, y_stride, u, y_stride / 2, current_width, current_height,
                        true, v, y_stride / 2);
                }
            }
            AMediaCodec_releaseOutputBuffer(codec, static_cast<size_t>(index), false);
        }
    }

    void close() {
        if (codec) {
            AMediaCodec_stop(codec);
            AMediaCodec_delete(codec);
            codec = nullptr;
        }
        done.clear();
        submitted.clear();
        current_csd0.clear();
        current_csd1.clear();
        pending_config.clear();
        current_width = current_height = 0;
    }

    PlaneLayout layout;
    h264::Sps sps;
    AMediaCodec *codec = nullptr;
    std::vector<uint8_t> current_csd0, current_csd1, pending_config;
    uint32_t current_width = 0, current_height = 0;
    int32_t color = kColorYUV420Planar, stride = 0, slice_height = 0;
    std::unordered_map<uint64_t, Picture> done;
    std::deque<uint64_t> submitted;
    bool eos = false;
};

}

std::unique_ptr<VideoEngine> make_video_engine(PlaneLayout layout) {
    return std::make_unique<MediaCodecVideo>(layout);
}

}

namespace {

class MediaCodecAac final : public AacDecoder {
public:
    explicit MediaCodecAac(const AacConfig &config) : config(config) {
        if (!config.asc.empty()) {
            open(config.asc);
        } else if (config.sample_rate && config.channels) {
            uint32_t rate = config.sample_rate;
            if (config.sbr && rate > 24000)
                rate /= 2;
            open(make_asc(2, rate, std::min<uint32_t>(config.channels, 7), config.sbr));
        }
    }
    ~MediaCodecAac() override { close(); }

    bool decode(std::span<const uint8_t> data, std::vector<int16_t> &pcm, size_t &consumed) override {
        consumed = 0;
        pcm.clear();
        frames = 0;
        std::span<const uint8_t> raw = data;
        AdtsHeader adts;
        if (parse_adts(data, adts)) {
            if (adts.frame_length > data.size())
                return false;
            const auto asc = make_asc(adts.object_type, adts.sample_rate, adts.channel_config,
                config.sbr && adts.sample_rate <= 24000);
            if (asc != current_asc && !open(asc))
                return false;
            raw = data.subspan(adts.header_length, adts.frame_length - adts.header_length);
            consumed = adts.frame_length;
        } else {
            if (!codec)
                return false;
            size_t length = data.size();
            if (config.measure_raw_frames && probe) {
                const size_t measured = aac_frame_end(data.size(), [&](size_t prefix) {
                    return probe_decodes(data.first(prefix));
                });
                if (measured)
                    length = measured;
            }
            raw = data.first(length);
            consumed = length;
        }
        if (!codec || raw.empty())
            return false;

        ssize_t index = AMediaCodec_dequeueInputBuffer(codec, 100000);
        if (index < 0)
            return false;
        size_t capacity = 0;
        uint8_t *buffer = AMediaCodec_getInputBuffer(codec, static_cast<size_t>(index), &capacity);
        if (!buffer || capacity < raw.size()) {
            AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, 0, 0, 0);
            return false;
        }
        std::memcpy(buffer, raw.data(), raw.size());
        AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, raw.size(), counter++, 0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (queued.empty() && std::chrono::steady_clock::now() < deadline)
            drain(5000);
        if (queued.empty())
            return true;
        pcm = std::move(queued.front());
        queued.pop_front();
        frames = static_cast<uint32_t>(pcm.size() / std::max<uint32_t>(out_channels, 1));
        return true;
    }

    void flush() override {
        if (codec)
            AMediaCodec_flush(codec);
        queued.clear();
    }

    uint32_t sample_rate() const override { return out_rate; }
    uint32_t channels() const override { return out_channels; }
    uint32_t frame_samples() const override { return frames; }

private:
    bool probe_decodes(std::span<const uint8_t> prefix) {
        AMediaCodec_flush(probe);
        const ssize_t index = AMediaCodec_dequeueInputBuffer(probe, 20000);
        if (index < 0)
            return false;
        size_t capacity = 0;
        uint8_t *buffer = AMediaCodec_getInputBuffer(probe, static_cast<size_t>(index), &capacity);
        if (!buffer || capacity < prefix.size()) {
            AMediaCodec_queueInputBuffer(probe, static_cast<size_t>(index), 0, 0, 0, 0);
            return false;
        }
        std::memcpy(buffer, prefix.data(), prefix.size());
        if (AMediaCodec_queueInputBuffer(probe, static_cast<size_t>(index), 0, prefix.size(), 0, 0) != AMEDIA_OK)
            return false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
        while (std::chrono::steady_clock::now() < deadline) {
            AMediaCodecBufferInfo buffer_info;
            const ssize_t out = AMediaCodec_dequeueOutputBuffer(probe, &buffer_info, 2000);
            if (out == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED || out == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED ||
                out == AMEDIACODEC_INFO_TRY_AGAIN_LATER)
                continue;
            if (out < 0)
                return false;
            const bool produced = buffer_info.size > 0;
            AMediaCodec_releaseOutputBuffer(probe, static_cast<size_t>(out), false);
            return produced;
        }
        return false;
    }

    void drain(int64_t timeout_us) {
        for (;;) {
            AMediaCodecBufferInfo buffer_info;
            const ssize_t index = AMediaCodec_dequeueOutputBuffer(codec, &buffer_info, timeout_us);
            timeout_us = 0;
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                AMediaFormat *format = AMediaCodec_getOutputFormat(codec);
                out_rate = static_cast<uint32_t>(get_int(format, AMEDIAFORMAT_KEY_SAMPLE_RATE, static_cast<int32_t>(out_rate)));
                out_channels = static_cast<uint32_t>(get_int(format, AMEDIAFORMAT_KEY_CHANNEL_COUNT, static_cast<int32_t>(out_channels)));
                AMediaFormat_delete(format);
                continue;
            }
            if (index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
                continue;
            if (index < 0)
                return;
            size_t size = 0;
            const uint8_t *buffer = AMediaCodec_getOutputBuffer(codec, static_cast<size_t>(index), &size);
            if (buffer && buffer_info.size > 0) {
                std::vector<int16_t> pcm(static_cast<size_t>(buffer_info.size) / sizeof(int16_t));
                std::memcpy(pcm.data(), buffer + buffer_info.offset, pcm.size() * sizeof(int16_t));
                queued.push_back(std::move(pcm));
            }
            AMediaCodec_releaseOutputBuffer(codec, static_cast<size_t>(index), false);
        }
    }

    bool open(const std::vector<uint8_t> &asc) {
        close();
        if (!parse_asc(asc, info))
            return false;
        const uint32_t channels = info.channel_config ? std::min<uint32_t>(info.channel_config, 6) : 2;
        auto create = [&]() -> AMediaCodec * {
            static const char *const names[] = {"c2.android.aac.decoder", "OMX.google.aac.decoder", nullptr};
            AMediaCodec *created = create_codec(names, "audio/mp4a-latm");
            if (!created)
                return nullptr;
            AMediaFormat *format = AMediaFormat_new();
            AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, "audio/mp4a-latm");
            AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_SAMPLE_RATE, static_cast<int32_t>(info.sample_rate));
            AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_CHANNEL_COUNT, static_cast<int32_t>(channels));
            AMediaFormat_setInt32(format, "is-adts", 0);
            AMediaFormat_setBuffer(format, "csd-0", asc.data(), asc.size());
            const bool ok = AMediaCodec_configure(created, format, nullptr, nullptr, 0) == AMEDIA_OK &&
                AMediaCodec_start(created) == AMEDIA_OK;
            AMediaFormat_delete(format);
            if (!ok) {
                AMediaCodec_delete(created);
                return nullptr;
            }
            return created;
        };
        codec = create();
        if (!codec) {
            close();
            return false;
        }
        if (config.measure_raw_frames)
            probe = create();
        out_rate = info.output_rate;
        out_channels = channels;
        current_asc = asc;
        return true;
    }

    void close() {
        for (AMediaCodec **c : {&codec, &probe}) {
            if (*c) {
                AMediaCodec_stop(*c);
                AMediaCodec_delete(*c);
                *c = nullptr;
            }
        }
        current_asc.clear();
        queued.clear();
    }

    AacConfig config;
    AscInfo info;
    AMediaCodec *codec = nullptr;
    AMediaCodec *probe = nullptr;
    std::vector<uint8_t> current_asc;
    std::deque<std::vector<int16_t>> queued;
    uint32_t out_rate = 0, out_channels = 0, frames = 0;
    uint64_t counter = 0;
};

}

std::unique_ptr<AacDecoder> AacDecoder::create(const AacConfig &config) {
    return std::make_unique<MediaCodecAac>(config);
}

}
