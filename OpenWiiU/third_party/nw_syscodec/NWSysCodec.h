// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nwsyscodec {

inline constexpr int64_t kNoTimestamp = INT64_MIN;

enum class PlaneLayout {
    NV12,
    I420,
};

struct Picture {
    PlaneLayout layout = PlaneLayout::NV12;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t crop_left = 0, crop_top = 0;
    uint32_t display_width = 0, display_height = 0;
    bool full_range = false;
    std::vector<uint8_t> data;
    int64_t pts = kNoTimestamp;
    int64_t dts = kNoTimestamp;
    bool key = false;
    bool interlaced = false;

    uint8_t *plane(int index);
    const uint8_t *plane(int index) const;
    uint32_t stride(int index) const;
    uint32_t plane_height(int index) const;
};

struct StreamInfo {
    uint32_t coded_width = 0, coded_height = 0;
    uint32_t display_width = 0, display_height = 0;
    uint32_t crop_left = 0, crop_top = 0;
    uint32_t sar_num = 0, sar_den = 0;
    uint8_t profile = 0, level = 0;
    uint32_t max_ref_frames = 0;
    uint32_t frame_rate_num = 0, frame_rate_den = 0;
    bool full_range = false;
};

struct AccessUnitTiming {
    bool picture_timing = false;
    bool buffering_period = false;
    bool key = false;
    uint32_t cpb_removal_delay = 0;
    uint32_t dpb_output_delay = 0;
    uint32_t pic_struct = 0;
    bool vcl = false;
};

class H264Decoder {
public:
    struct Options {
        PlaneLayout layout = PlaneLayout::NV12;
    };
    static std::unique_ptr<H264Decoder> create(const Options &options);
    static std::unique_ptr<H264Decoder> create() { return create(Options{}); }
    virtual ~H264Decoder() = default;

    virtual bool set_avcc(std::span<const uint8_t> record) = 0;
    virtual bool decode(std::span<const uint8_t> data, int64_t pts = kNoTimestamp, int64_t dts = kNoTimestamp) = 0;
    virtual void drain() = 0;
    virtual void flush() = 0;
    virtual bool receive(Picture &picture) = 0;
    virtual size_t pending() const = 0;
    virtual bool info(StreamInfo &info) const = 0;
    virtual const AccessUnitTiming &last_timing() const = 0;
};

class H264StreamSplitter {
public:
    H264StreamSplitter();
    ~H264StreamSplitter();
    void push(std::span<const uint8_t> data, int64_t pts = kNoTimestamp, int64_t dts = kNoTimestamp);
    struct Unit {
        std::vector<uint8_t> data;
        int64_t pts;
        int64_t dts;
    };
    void take(std::vector<Unit> &out, bool end = false);
    void reset();

private:
    struct State;
    std::unique_ptr<State> state;
};

struct AacConfig {
    std::vector<uint8_t> asc;
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    bool sbr = false;
    bool measure_raw_frames = false;
};

struct AdtsHeader {
    uint32_t object_type = 0;
    uint32_t sample_rate_index = 0;
    uint32_t sample_rate = 0;
    uint32_t channel_config = 0;
    uint32_t frame_length = 0;
    uint32_t header_length = 0;
    uint32_t raw_blocks = 0;
};
bool parse_adts(std::span<const uint8_t> data, AdtsHeader &header);
std::vector<uint8_t> make_asc(uint32_t object_type, uint32_t sample_rate, uint32_t channel_config, bool sbr = false);
uint32_t sample_rate_index(uint32_t sample_rate);

class AacDecoder {
public:
    static std::unique_ptr<AacDecoder> create(const AacConfig &config);
    virtual ~AacDecoder() = default;
    virtual bool decode(std::span<const uint8_t> data, std::vector<int16_t> &pcm, size_t &consumed) = 0;
    virtual void flush() = 0;
    virtual uint32_t sample_rate() const = 0;
    virtual uint32_t channels() const = 0;
    virtual uint32_t frame_samples() const = 0;
};

}
