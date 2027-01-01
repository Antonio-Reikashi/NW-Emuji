// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace nwsyscodec::h264 {

enum NalType : uint8_t {
    NAL_SLICE = 1,
    NAL_DPA = 2,
    NAL_IDR = 5,
    NAL_SEI = 6,
    NAL_SPS = 7,
    NAL_PPS = 8,
    NAL_AUD = 9,
    NAL_END_SEQUENCE = 10,
    NAL_END_STREAM = 11,
    NAL_FILLER = 12,
    NAL_SPS_EXT = 13,
};

inline uint8_t nal_type(std::span<const uint8_t> nal) { return nal.empty() ? 0 : nal[0] & 0x1f; }
inline uint8_t nal_ref_idc(std::span<const uint8_t> nal) { return nal.empty() ? 0 : (nal[0] >> 5) & 3; }
inline bool is_vcl(uint8_t type) { return type >= NAL_SLICE && type <= NAL_IDR; }

std::vector<std::span<const uint8_t>> split_annexb(std::span<const uint8_t> data);
bool split_length_prefixed(std::span<const uint8_t> data, unsigned length_size,
    std::vector<std::span<const uint8_t>> &out);
bool looks_annexb(std::span<const uint8_t> data);

std::vector<uint8_t> unescape(std::span<const uint8_t> nal, size_t limit = SIZE_MAX);

class BitReader {
public:
    explicit BitReader(std::span<const uint8_t> rbsp) : data(rbsp) {}
    uint32_t u(unsigned bits);
    bool flag() { return u(1) != 0; }
    uint32_t ue();
    int32_t se();
    void skip(size_t bits);
    bool more_rbsp_data() const;
    size_t position() const { return pos; }
    size_t size_bits() const { return data.size() * 8; }
    bool ok() const { return valid; }

private:
    std::span<const uint8_t> data;
    size_t pos = 0;
    bool valid = true;
};

struct Sps {
    uint32_t id = 0;
    uint8_t profile_idc = 0;
    uint8_t constraint_flags = 0;
    uint8_t level_idc = 0;
    uint32_t chroma_format_idc = 1;
    bool separate_colour_plane = false;
    uint32_t bit_depth_luma = 8;
    uint32_t bit_depth_chroma = 8;
    uint32_t log2_max_frame_num = 4;
    uint32_t poc_type = 0;
    uint32_t log2_max_poc_lsb = 4;
    bool delta_pic_order_always_zero = false;
    int32_t offset_for_non_ref_pic = 0;
    int32_t offset_for_top_to_bottom_field = 0;
    std::vector<int32_t> offset_for_ref_frame;
    uint32_t max_num_ref_frames = 0;
    bool gaps_in_frame_num_allowed = false;
    uint32_t mb_width = 0;
    uint32_t mb_height = 0;
    bool frame_mbs_only = true;
    bool mb_adaptive_frame_field = false;
    bool direct_8x8_inference = false;
    uint32_t crop_left = 0, crop_right = 0, crop_top = 0, crop_bottom = 0;

    bool vui = false;
    uint32_t sar_num = 0, sar_den = 0;
    uint8_t aspect_ratio_idc = 0;
    bool video_signal_type = false;
    bool full_range = false;
    uint8_t colour_primaries = 2, transfer = 2, matrix = 2;
    bool timing_info = false;
    uint32_t num_units_in_tick = 0, time_scale = 0;
    bool fixed_frame_rate = false;
    bool nal_hrd = false, vcl_hrd = false;
    uint32_t cpb_removal_delay_length = 24;
    uint32_t dpb_output_delay_length = 24;
    uint32_t time_offset_length = 24;
    bool pic_struct_present = false;
    bool bitstream_restriction = false;
    uint32_t num_reorder_frames = 0;
    uint32_t max_dec_frame_buffering = 0;

    uint32_t coded_width() const { return mb_width * 16; }
    uint32_t coded_height() const { return mb_height * 16; }
    uint32_t display_width() const { return coded_width() - crop_left - crop_right; }
    uint32_t display_height() const { return coded_height() - crop_top - crop_bottom; }
    bool cpb_dpb_delays_present() const { return nal_hrd || vcl_hrd; }
    uint32_t max_dpb_frames() const;
};

struct Pps {
    uint32_t id = 0;
    uint32_t sps_id = 0;
    bool entropy_coding_mode = false;
    bool bottom_field_pic_order_in_frame_present = false;
    bool redundant_pic_cnt_present = false;
    uint32_t num_ref_idx_l0_default = 1;
};

struct SliceHeader {
    uint8_t nal_type = 0;
    uint8_t nal_ref_idc = 0;
    uint32_t first_mb = 0;
    uint32_t slice_type = 0;
    uint32_t pps_id = 0;
    uint32_t frame_num = 0;
    bool field_pic = false;
    bool bottom_field = false;
    uint32_t idr_pic_id = 0;
    uint32_t poc_lsb = 0;
    int32_t delta_poc_bottom = 0;
    int32_t delta_poc[2] = {0, 0};
    bool idr() const { return nal_type == NAL_IDR; }
};

std::optional<Sps> parse_sps(std::span<const uint8_t> nal);
std::optional<Pps> parse_pps(std::span<const uint8_t> nal);

class ParameterSets {
public:
    bool add(std::span<const uint8_t> nal);
    const Sps *sps(uint32_t id) const { return id < sps_.size() && sps_[id] ? &*sps_[id] : nullptr; }
    const Pps *pps(uint32_t id) const { return id < pps_.size() && pps_[id] ? &*pps_[id] : nullptr; }
    const Sps *sps_for_pps(uint32_t pps_id) const;
    const std::vector<uint8_t> &raw_sps(uint32_t id) const { return raw_sps_[id]; }
    void collect(uint32_t sps_id, std::vector<std::span<const uint8_t>> &sps_units,
        std::vector<std::span<const uint8_t>> &pps_units) const;
    void clear();

private:
    std::array<std::optional<Sps>, 32> sps_;
    std::array<std::optional<Pps>, 256> pps_;
    std::array<std::vector<uint8_t>, 32> raw_sps_;
    std::array<std::vector<uint8_t>, 256> raw_pps_;
};

std::optional<SliceHeader> parse_slice_header(std::span<const uint8_t> nal, const ParameterSets &sets);

struct SeiTiming {
    bool buffering_period = false;
    bool picture_timing = false;
    uint32_t cpb_removal_delay = 0;
    uint32_t dpb_output_delay = 0;
    bool has_pic_struct = false;
    uint32_t pic_struct = 0;
    bool recovery_point = false;
};
void parse_sei(std::span<const uint8_t> nal, const Sps *sps, SeiTiming &timing);

class PocState {
public:
    int32_t compute(const SliceHeader &slice, const Sps &sps);
    void reset();

private:
    int32_t prev_poc_msb = 0;
    uint32_t prev_poc_lsb = 0;
    uint32_t prev_frame_num = 0;
    int64_t prev_frame_num_offset = 0;
};

class OutputOrder {
public:
    struct Entry {
        uint64_t id;
        int32_t poc;
        bool key;
    };
    void push(const Entry &entry, bool b_slice, bool restart, const Sps &sps, std::vector<uint64_t> &out);
    void drain(std::vector<uint64_t> &out);
    void reset();
    int reorder_depth() const { return depth; }
    size_t held() const { return delayed.size(); }

private:
    static constexpr int kMaxDpb = 16;
    std::vector<Entry> delayed;
    std::array<int32_t, kMaxDpb> last_pocs = fill_min();
    int depth = 0;
    int64_t next_output_poc = INT32_MIN;
    static std::array<int32_t, kMaxDpb> fill_min();
};

class AccessUnitAssembler {
public:
    struct Unit {
        std::vector<uint8_t> data;
        int64_t pts;
        int64_t dts;
    };
    static constexpr int64_t kNoTimestamp = INT64_MIN;
    void push(std::span<const uint8_t> data, int64_t pts, int64_t dts);
    void take(std::vector<Unit> &out, bool end = false);
    void reset();

private:
    void finish_nal(std::span<const uint8_t> nal, std::vector<Unit> &out);
    std::vector<uint8_t> pending;
    std::vector<uint8_t> unit;
    bool unit_has_vcl = false;
    int64_t unit_pts = kNoTimestamp, unit_dts = kNoTimestamp;
    struct Stamp {
        size_t offset;
        int64_t pts, dts;
    };
    std::vector<Stamp> stamps;
    size_t consumed = 0;
    ParameterSets sets;
    std::optional<SliceHeader> last_slice;
    std::vector<Unit> done;
};

}
