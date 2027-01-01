// SPDX-License-Identifier: GPL-2.0-or-later
#include "NWH264Syntax.h"

#include <algorithm>
#include <climits>
#include <cstring>

namespace nwsyscodec::h264 {

static size_t find_start_code(std::span<const uint8_t> data, size_t from, size_t &code_size) {
    for (size_t i = from; i + 3 <= data.size(); ++i) {
        if (data[i + 2] > 1) {
            i += 2;
            continue;
        }
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            code_size = (i > 0 && data[i - 1] == 0) ? 4 : 3;
            return i - (code_size - 3);
        }
    }
    return SIZE_MAX;
}

bool looks_annexb(std::span<const uint8_t> data) {
    return (data.size() >= 3 && data[0] == 0 && data[1] == 0 && data[2] == 1) ||
        (data.size() >= 4 && data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1);
}

std::vector<std::span<const uint8_t>> split_annexb(std::span<const uint8_t> data) {
    std::vector<std::span<const uint8_t>> out;
    size_t code = 0;
    size_t start = find_start_code(data, 0, code);
    while (start != SIZE_MAX) {
        const size_t begin = start + code;
        size_t next_code = 0;
        size_t next = find_start_code(data, begin, next_code);
        size_t end = next == SIZE_MAX ? data.size() : next;
        size_t trimmed = end;
        while (trimmed > begin && data[trimmed - 1] == 0)
            --trimmed;
        if (trimmed > begin)
            out.push_back(data.subspan(begin, trimmed - begin));
        start = next;
        code = next_code;
    }
    return out;
}

bool split_length_prefixed(std::span<const uint8_t> data, unsigned length_size,
    std::vector<std::span<const uint8_t>> &out) {
    out.clear();
    if (length_size < 1 || length_size > 4)
        return false;
    while (data.size() >= length_size) {
        size_t size = 0;
        for (unsigned i = 0; i < length_size; ++i)
            size = (size << 8) | data[i];
        data = data.subspan(length_size);
        if (size > data.size())
            return false;
        if (size)
            out.push_back(data.first(size));
        data = data.subspan(size);
    }
    return data.empty();
}

std::vector<uint8_t> unescape(std::span<const uint8_t> nal, size_t limit) {
    std::vector<uint8_t> out;
    out.reserve(std::min(nal.size(), limit));
    unsigned zeros = 0;
    for (size_t i = 0; i < nal.size() && out.size() < limit; ++i) {
        const uint8_t b = nal[i];
        if (zeros >= 2 && b == 3) {
            zeros = 0;
            continue;
        }
        zeros = b == 0 ? zeros + 1 : 0;
        out.push_back(b);
    }
    return out;
}

uint32_t BitReader::u(unsigned bits) {
    uint32_t value = 0;
    while (bits--) {
        if (pos >= data.size() * 8) {
            valid = false;
            return 0;
        }
        value = (value << 1) | ((data[pos >> 3] >> (7 - (pos & 7))) & 1);
        ++pos;
    }
    return value;
}

uint32_t BitReader::ue() {
    unsigned zeros = 0;
    while (valid && u(1) == 0) {
        if (++zeros > 31) {
            valid = false;
            return 0;
        }
    }
    if (!valid)
        return 0;
    if (zeros == 0)
        return 0;
    return static_cast<uint32_t>((uint64_t(1) << zeros) - 1 + u(zeros));
}

int32_t BitReader::se() {
    const uint32_t code = ue();
    return code & 1 ? static_cast<int32_t>((code + 1) / 2) : -static_cast<int32_t>(code / 2);
}

void BitReader::skip(size_t bits) {
    pos += bits;
    if (pos > data.size() * 8) {
        pos = data.size() * 8;
        valid = false;
    }
}

bool BitReader::more_rbsp_data() const {
    if (!valid || pos >= data.size() * 8)
        return false;
    size_t last = data.size();
    while (last > 0 && data[last - 1] == 0)
        --last;
    if (last == 0)
        return false;
    const uint8_t byte = data[last - 1];
    unsigned trailing = 0;
    while (!((byte >> trailing) & 1))
        ++trailing;
    const size_t stop = (last - 1) * 8 + (7 - trailing);
    return pos < stop;
}

static void skip_scaling_list(BitReader &b, unsigned size) {
    int last = 8, next = 8;
    for (unsigned i = 0; i < size; ++i) {
        if (next != 0)
            next = (last + b.se() + 256) % 256;
        last = next == 0 ? last : next;
    }
}

static void read_hrd(BitReader &b, Sps &sps) {
    const uint32_t cpb_count = b.ue() + 1;
    if (cpb_count > 32) {
        b.skip(SIZE_MAX / 2);
        return;
    }
    b.u(4);
    b.u(4);
    for (uint32_t i = 0; i < cpb_count; ++i) {
        b.ue();
        b.ue();
        b.u(1);
    }
    b.u(5);
    sps.cpb_removal_delay_length = b.u(5) + 1;
    sps.dpb_output_delay_length = b.u(5) + 1;
    sps.time_offset_length = b.u(5);
}

static void read_vui(BitReader &b, Sps &sps) {
    sps.vui = true;
    if (b.flag()) {
        sps.aspect_ratio_idc = static_cast<uint8_t>(b.u(8));
        if (sps.aspect_ratio_idc == 255) {
            sps.sar_num = b.u(16);
            sps.sar_den = b.u(16);
        }
    }
    if (b.flag())
        b.u(1);
    if (b.flag()) {
        sps.video_signal_type = true;
        b.u(3);
        sps.full_range = b.flag();
        if (b.flag()) {
            sps.colour_primaries = static_cast<uint8_t>(b.u(8));
            sps.transfer = static_cast<uint8_t>(b.u(8));
            sps.matrix = static_cast<uint8_t>(b.u(8));
        }
    }
    if (b.flag()) {
        b.ue();
        b.ue();
    }
    if (b.flag()) {
        sps.num_units_in_tick = b.u(32);
        sps.time_scale = b.u(32);
        sps.fixed_frame_rate = b.flag();
        sps.timing_info = b.ok() && sps.num_units_in_tick && sps.time_scale;
    }
    sps.nal_hrd = b.flag();
    if (sps.nal_hrd)
        read_hrd(b, sps);
    sps.vcl_hrd = b.flag();
    if (sps.vcl_hrd)
        read_hrd(b, sps);
    if (sps.nal_hrd || sps.vcl_hrd)
        b.u(1);
    sps.pic_struct_present = b.flag();
    if (!b.ok()) {
        sps.pic_struct_present = false;
        return;
    }
    const bool restriction = b.flag();
    if (restriction) {
        b.u(1);
        b.ue();
        b.ue();
        b.ue();
        b.ue();
        const uint32_t reorder = b.ue();
        const uint32_t buffering = b.ue();
        if (b.ok()) {
            sps.bitstream_restriction = true;
            sps.num_reorder_frames = std::min<uint32_t>(reorder, 16);
            sps.max_dec_frame_buffering = std::min<uint32_t>(buffering, 16);
        }
    }
}

std::optional<Sps> parse_sps(std::span<const uint8_t> nal) {
    if (nal_type(nal) != NAL_SPS || nal.size() < 4)
        return {};
    const auto rbsp = unescape(nal.subspan(1));
    BitReader b(rbsp);
    Sps sps;
    sps.profile_idc = static_cast<uint8_t>(b.u(8));
    sps.constraint_flags = static_cast<uint8_t>(b.u(8));
    sps.level_idc = static_cast<uint8_t>(b.u(8));
    sps.id = b.ue();
    if (sps.id > 31)
        return {};
    switch (sps.profile_idc) {
    case 100: case 110: case 122: case 244: case 44: case 83: case 86:
    case 118: case 128: case 138: case 139: case 134: case 135:
        sps.chroma_format_idc = b.ue();
        if (sps.chroma_format_idc > 3)
            return {};
        if (sps.chroma_format_idc == 3)
            sps.separate_colour_plane = b.flag();
        sps.bit_depth_luma = b.ue() + 8;
        sps.bit_depth_chroma = b.ue() + 8;
        b.u(1);
        if (b.flag()) {
            const unsigned lists = sps.chroma_format_idc == 3 ? 12 : 8;
            for (unsigned i = 0; i < lists; ++i)
                if (b.flag())
                    skip_scaling_list(b, i < 6 ? 16 : 64);
        }
        break;
    default:
        break;
    }
    sps.log2_max_frame_num = b.ue() + 4;
    if (sps.log2_max_frame_num > 16)
        return {};
    sps.poc_type = b.ue();
    if (sps.poc_type == 0) {
        sps.log2_max_poc_lsb = b.ue() + 4;
        if (sps.log2_max_poc_lsb > 16)
            return {};
    } else if (sps.poc_type == 1) {
        sps.delta_pic_order_always_zero = b.flag();
        sps.offset_for_non_ref_pic = b.se();
        sps.offset_for_top_to_bottom_field = b.se();
        const uint32_t cycle = b.ue();
        if (cycle > 255)
            return {};
        sps.offset_for_ref_frame.resize(cycle);
        for (auto &offset : sps.offset_for_ref_frame)
            offset = b.se();
    } else if (sps.poc_type != 2) {
        return {};
    }
    sps.max_num_ref_frames = b.ue();
    sps.gaps_in_frame_num_allowed = b.flag();
    sps.mb_width = b.ue() + 1;
    const uint32_t map_units = b.ue() + 1;
    sps.frame_mbs_only = b.flag();
    if (!sps.frame_mbs_only)
        sps.mb_adaptive_frame_field = b.flag();
    sps.mb_height = map_units * (sps.frame_mbs_only ? 1 : 2);
    if (sps.mb_width > 1024 || sps.mb_height > 1024)
        return {};
    sps.direct_8x8_inference = b.flag();
    if (b.flag()) {
        const uint32_t left = b.ue(), right = b.ue(), top = b.ue(), bottom = b.ue();
        const bool monochrome = sps.chroma_format_idc == 0 || sps.separate_colour_plane;
        const uint32_t unit_x = monochrome ? 1 : (sps.chroma_format_idc == 3 ? 1 : 2);
        const uint32_t unit_y = (monochrome ? 1 : (sps.chroma_format_idc == 1 ? 2 : 1)) * (sps.frame_mbs_only ? 1 : 2);
        sps.crop_left = left * unit_x;
        sps.crop_right = right * unit_x;
        sps.crop_top = top * unit_y;
        sps.crop_bottom = bottom * unit_y;
        if (sps.crop_left + sps.crop_right >= sps.coded_width() ||
            sps.crop_top + sps.crop_bottom >= sps.coded_height())
            sps.crop_left = sps.crop_right = sps.crop_top = sps.crop_bottom = 0;
    }
    if (!b.ok())
        return {};
    if (b.flag()) {
        BitReader vui = b;
        read_vui(vui, sps);
    }
    return sps;
}

uint32_t Sps::max_dpb_frames() const {
    static constexpr std::pair<uint8_t, uint32_t> limits[] = {
        {9, 396}, {10, 396}, {11, 900}, {12, 2376}, {13, 2376}, {20, 2376}, {21, 4752}, {22, 8100},
        {30, 8100}, {31, 18000}, {32, 20480}, {40, 32768}, {41, 32768}, {42, 34816},
        {50, 110400}, {51, 184320}, {52, 184320}, {60, 696320}, {61, 696320}, {62, 696320},
    };
    uint8_t level = level_idc;
    if (level == 11 && (constraint_flags & 0x10) && profile_idc != 100 && profile_idc != 110 &&
        profile_idc != 122 && profile_idc != 244)
        level = 9;
    const uint32_t mbs = mb_width * mb_height;
    for (const auto &[idc, dpb] : limits) {
        if (idc == level && mbs)
            return std::min<uint32_t>(dpb / mbs, 16);
    }
    return 16;
}

std::optional<Pps> parse_pps(std::span<const uint8_t> nal) {
    if (nal_type(nal) != NAL_PPS || nal.size() < 2)
        return {};
    const auto rbsp = unescape(nal.subspan(1), 64);
    BitReader b(rbsp);
    Pps pps;
    pps.id = b.ue();
    pps.sps_id = b.ue();
    if (pps.id > 255 || pps.sps_id > 31)
        return {};
    pps.entropy_coding_mode = b.flag();
    pps.bottom_field_pic_order_in_frame_present = b.flag();
    const uint32_t slice_groups = b.ue() + 1;
    if (slice_groups > 1) {
        const uint32_t map_type = b.ue();
        if (map_type == 0) {
            for (uint32_t i = 0; i < slice_groups; ++i)
                b.ue();
        } else if (map_type == 2) {
            for (uint32_t i = 0; i + 1 < slice_groups; ++i) {
                b.ue();
                b.ue();
            }
        } else if (map_type >= 3 && map_type <= 5) {
            b.u(1);
            b.ue();
        } else if (map_type == 6) {
            const uint32_t units = b.ue() + 1;
            unsigned bits = 0;
            while ((1u << bits) < slice_groups)
                ++bits;
            b.skip(size_t(units) * bits);
        }
    }
    pps.num_ref_idx_l0_default = b.ue() + 1;
    b.ue();
    b.u(1);
    b.u(2);
    b.se();
    b.se();
    b.se();
    b.u(1);
    b.u(1);
    pps.redundant_pic_cnt_present = b.flag();
    if (!b.ok())
        return {};
    return pps;
}

bool ParameterSets::add(std::span<const uint8_t> nal) {
    const std::vector<uint8_t> bytes(nal.begin(), nal.end());
    if (nal_type(nal) == NAL_SPS) {
        auto sps = parse_sps(nal);
        if (!sps)
            return false;
        if (raw_sps_[sps->id] == bytes)
            return false;
        raw_sps_[sps->id] = bytes;
        sps_[sps->id] = std::move(sps);
        return true;
    }
    if (nal_type(nal) == NAL_PPS) {
        auto pps = parse_pps(nal);
        if (!pps)
            return false;
        if (raw_pps_[pps->id] == bytes)
            return false;
        raw_pps_[pps->id] = bytes;
        pps_[pps->id] = std::move(pps);
        return true;
    }
    return false;
}

const Sps *ParameterSets::sps_for_pps(uint32_t pps_id) const {
    const Pps *p = pps(pps_id);
    return p ? sps(p->sps_id) : nullptr;
}

void ParameterSets::collect(uint32_t sps_id, std::vector<std::span<const uint8_t>> &sps_units,
    std::vector<std::span<const uint8_t>> &pps_units) const {
    sps_units.clear();
    pps_units.clear();
    if (sps_id < raw_sps_.size() && !raw_sps_[sps_id].empty())
        sps_units.emplace_back(raw_sps_[sps_id]);
    for (size_t i = 0; i < pps_.size(); ++i) {
        if (pps_[i] && pps_[i]->sps_id == sps_id)
            pps_units.emplace_back(raw_pps_[i]);
    }
}

void ParameterSets::clear() {
    for (auto &s : sps_)
        s.reset();
    for (auto &p : pps_)
        p.reset();
    for (auto &r : raw_sps_)
        r.clear();
    for (auto &r : raw_pps_)
        r.clear();
}

std::optional<SliceHeader> parse_slice_header(std::span<const uint8_t> nal, const ParameterSets &sets) {
    if (!is_vcl(nal_type(nal)) || nal.size() < 2)
        return {};
    if (nal_type(nal) == NAL_DPA)
        return {};
    const auto rbsp = unescape(nal.subspan(1), 48);
    BitReader b(rbsp);
    SliceHeader s;
    s.nal_type = nal_type(nal);
    s.nal_ref_idc = nal_ref_idc(nal);
    s.first_mb = b.ue();
    s.slice_type = b.ue() % 5;
    s.pps_id = b.ue();
    const Pps *pps = sets.pps(s.pps_id);
    const Sps *sps = pps ? sets.sps(pps->sps_id) : nullptr;
    if (!sps || !b.ok())
        return {};
    if (sps->separate_colour_plane)
        b.u(2);
    s.frame_num = b.u(sps->log2_max_frame_num);
    if (!sps->frame_mbs_only) {
        s.field_pic = b.flag();
        if (s.field_pic)
            s.bottom_field = b.flag();
    }
    if (s.idr())
        s.idr_pic_id = b.ue();
    if (sps->poc_type == 0) {
        s.poc_lsb = b.u(sps->log2_max_poc_lsb);
        if (pps->bottom_field_pic_order_in_frame_present && !s.field_pic)
            s.delta_poc_bottom = b.se();
    } else if (sps->poc_type == 1 && !sps->delta_pic_order_always_zero) {
        s.delta_poc[0] = b.se();
        if (pps->bottom_field_pic_order_in_frame_present && !s.field_pic)
            s.delta_poc[1] = b.se();
    }
    if (!b.ok())
        return {};
    return s;
}

void parse_sei(std::span<const uint8_t> nal, const Sps *sps, SeiTiming &timing) {
    if (nal_type(nal) != NAL_SEI)
        return;
    const auto rbsp = unescape(nal.subspan(1));
    size_t at = 0;
    while (at + 2 <= rbsp.size()) {
        uint32_t type = 0, size = 0;
        while (at < rbsp.size() && rbsp[at] == 0xff) {
            type += 255;
            ++at;
        }
        if (at >= rbsp.size())
            return;
        type += rbsp[at++];
        while (at < rbsp.size() && rbsp[at] == 0xff) {
            size += 255;
            ++at;
        }
        if (at >= rbsp.size())
            return;
        size += rbsp[at++];
        if (size > rbsp.size() - at)
            return;
        BitReader b(std::span<const uint8_t>(rbsp).subspan(at, size));
        if (type == 0) {
            b.ue();
            timing.buffering_period = true;
        } else if (type == 1 && sps) {
            if (sps->cpb_dpb_delays_present()) {
                timing.cpb_removal_delay = b.u(sps->cpb_removal_delay_length);
                timing.dpb_output_delay = b.u(sps->dpb_output_delay_length);
                timing.picture_timing = b.ok();
            }
            if (sps->pic_struct_present) {
                const uint32_t pic_struct = b.u(4);
                if (b.ok() && pic_struct <= 8) {
                    timing.has_pic_struct = true;
                    timing.pic_struct = pic_struct;
                }
            }
        } else if (type == 6) {
            b.ue();
            timing.recovery_point = b.ok();
        }
        at += size;
        if (at < rbsp.size() && rbsp[at] == 0x80)
            break;
    }
}

void PocState::reset() {
    prev_poc_msb = 0;
    prev_poc_lsb = 0;
    prev_frame_num = 0;
    prev_frame_num_offset = 0;
}

int32_t PocState::compute(const SliceHeader &slice, const Sps &sps) {
    const int64_t max_frame_num = int64_t(1) << sps.log2_max_frame_num;
    int64_t top = 0, bottom = 0;
    if (sps.poc_type == 0) {
        if (slice.idr()) {
            prev_poc_msb = 0;
            prev_poc_lsb = 0;
        }
        const int32_t max_lsb = 1 << sps.log2_max_poc_lsb;
        const int32_t lsb = static_cast<int32_t>(slice.poc_lsb);
        const int32_t prev_lsb = static_cast<int32_t>(prev_poc_lsb);
        int32_t msb = prev_poc_msb;
        if (lsb < prev_lsb && prev_lsb - lsb >= max_lsb / 2)
            msb = prev_poc_msb + max_lsb;
        else if (lsb > prev_lsb && lsb - prev_lsb > max_lsb / 2)
            msb = prev_poc_msb - max_lsb;
        if (!slice.field_pic) {
            top = int64_t(msb) + lsb;
            bottom = top + slice.delta_poc_bottom;
        } else {
            top = bottom = int64_t(msb) + lsb;
        }
        if (slice.nal_ref_idc) {
            prev_poc_msb = msb;
            prev_poc_lsb = slice.poc_lsb;
        }
    } else {
        int64_t frame_num_offset = 0;
        if (!slice.idr())
            frame_num_offset = prev_frame_num > slice.frame_num ? prev_frame_num_offset + max_frame_num : prev_frame_num_offset;
        if (sps.poc_type == 1) {
            const int64_t cycle = static_cast<int64_t>(sps.offset_for_ref_frame.size());
            int64_t abs_frame_num = cycle ? frame_num_offset + slice.frame_num : 0;
            if (!slice.nal_ref_idc && abs_frame_num > 0)
                --abs_frame_num;
            int64_t expected = 0;
            if (abs_frame_num > 0) {
                int64_t delta_per_cycle = 0;
                for (int32_t offset : sps.offset_for_ref_frame)
                    delta_per_cycle += offset;
                const int64_t cycle_count = (abs_frame_num - 1) / cycle;
                const int64_t in_cycle = (abs_frame_num - 1) % cycle;
                expected = cycle_count * delta_per_cycle;
                for (int64_t i = 0; i <= in_cycle; ++i)
                    expected += sps.offset_for_ref_frame[i];
            }
            if (!slice.nal_ref_idc)
                expected += sps.offset_for_non_ref_pic;
            if (!slice.field_pic) {
                top = expected + slice.delta_poc[0];
                bottom = top + sps.offset_for_top_to_bottom_field + slice.delta_poc[1];
            } else if (!slice.bottom_field) {
                top = bottom = expected + slice.delta_poc[0];
            } else {
                top = bottom = expected + sps.offset_for_top_to_bottom_field + slice.delta_poc[0];
            }
        } else {
            int64_t temp = 0;
            if (!slice.idr())
                temp = 2 * (frame_num_offset + slice.frame_num) - (slice.nal_ref_idc ? 0 : 1);
            top = bottom = temp;
        }
        prev_frame_num = slice.frame_num;
        prev_frame_num_offset = frame_num_offset;
    }
    const int64_t poc = std::min(top, bottom);
    return static_cast<int32_t>(std::clamp<int64_t>(poc, INT32_MIN / 2, INT32_MAX / 2));
}

std::array<int32_t, OutputOrder::kMaxDpb> OutputOrder::fill_min() {
    std::array<int32_t, kMaxDpb> a;
    a.fill(INT32_MIN);
    return a;
}

void OutputOrder::reset() {
    delayed.clear();
    last_pocs = fill_min();
    depth = 0;
    next_output_poc = INT32_MIN;
}

void OutputOrder::push(const Entry &entry, bool b_slice, bool restart, const Sps &sps, std::vector<uint64_t> &out) {
    if (restart)
        last_pocs = fill_min();
    if (sps.bitstream_restriction)
        depth = std::max<int>(depth, static_cast<int>(sps.num_reorder_frames));

    int i = 0;
    for (;; ++i) {
        if (i == kMaxDpb || entry.poc < last_pocs[i]) {
            if (i)
                last_pocs[i - 1] = entry.poc;
            break;
        } else if (i) {
            last_pocs[i - 1] = last_pocs[i];
        }
    }
    int out_of_order = kMaxDpb - i;
    if (b_slice || (last_pocs[kMaxDpb - 2] > INT32_MIN &&
                       int64_t(last_pocs[kMaxDpb - 1]) - last_pocs[kMaxDpb - 2] > 2))
        out_of_order = std::max(out_of_order, 1);
    bool reset = false;
    if (out_of_order == kMaxDpb) {
        for (int j = 1; j < kMaxDpb; ++j)
            last_pocs[j] = INT32_MIN;
        last_pocs[0] = entry.poc;
        reset = true;
    } else if (depth < out_of_order && !sps.bitstream_restriction) {
        depth = out_of_order;
    }

    Entry cur = entry;
    cur.key = cur.key || reset;
    delayed.push_back(cur);
    if (delayed.size() > kMaxDpb + 1) {
        out.push_back(delayed.front().id);
        delayed.erase(delayed.begin());
    }

    size_t out_idx = 0;
    for (size_t j = 1; j < delayed.size() && !delayed[j].key; ++j) {
        if (delayed[j].poc < delayed[out_idx].poc)
            out_idx = j;
    }
    if (depth == 0 && delayed.front().key)
        next_output_poc = INT32_MIN;
    const Entry chosen = delayed[out_idx];
    const bool too_late = chosen.poc < next_output_poc;
    const bool due = static_cast<int>(delayed.size()) > depth;
    if (too_late || due)
        delayed.erase(delayed.begin() + static_cast<ptrdiff_t>(out_idx));
    if (!too_late && due) {
        out.push_back(chosen.id);
        if (out_idx == 0 && !delayed.empty() && delayed.front().key)
            next_output_poc = INT32_MIN;
        else
            next_output_poc = chosen.poc;
    }
}

void OutputOrder::drain(std::vector<uint64_t> &out) {
    while (!delayed.empty()) {
        size_t out_idx = 0;
        for (size_t j = 1; j < delayed.size() && !delayed[j].key; ++j) {
            if (delayed[j].poc < delayed[out_idx].poc)
                out_idx = j;
        }
        out.push_back(delayed[out_idx].id);
        delayed.erase(delayed.begin() + static_cast<ptrdiff_t>(out_idx));
    }
    last_pocs = fill_min();
    next_output_poc = INT32_MIN;
}

void AccessUnitAssembler::reset() {
    pending.clear();
    unit.clear();
    unit_has_vcl = false;
    unit_pts = unit_dts = kNoTimestamp;
    stamps.clear();
    consumed = 0;
    sets.clear();
    last_slice.reset();
    done.clear();
}

void AccessUnitAssembler::push(std::span<const uint8_t> data, int64_t pts, int64_t dts) {
    if (data.empty())
        return;
    if (pts != kNoTimestamp || dts != kNoTimestamp)
        stamps.push_back({consumed + pending.size(), pts, dts});
    pending.insert(pending.end(), data.begin(), data.end());

    size_t code = 0;
    size_t start = find_start_code(pending, 0, code);
    if (start == SIZE_MAX) {
        return;
    }
    size_t processed = start;
    for (;;) {
        size_t next_code = 0;
        const size_t next = find_start_code(pending, start + code, next_code);
        if (next == SIZE_MAX)
            break;
        size_t end = next;
        std::span<const uint8_t> nal(pending.data() + start + code, end - start - code);
        while (!nal.empty() && nal.back() == 0)
            nal = nal.first(nal.size() - 1);
        const size_t nal_offset = consumed + start;
        if (!nal.empty()) {
            const bool begins_unit = [&] {
                const uint8_t type = nal_type(nal);
                if (!unit_has_vcl)
                    return false;
                if (type == NAL_AUD || type == NAL_SPS || type == NAL_PPS || type == NAL_SEI ||
                    (type >= 14 && type <= 18))
                    return true;
                if (is_vcl(type)) {
                    const auto slice = parse_slice_header(nal, sets);
                    return slice && slice->first_mb == 0;
                }
                return false;
            }();
            if (begins_unit && !unit.empty()) {
                done.push_back({std::move(unit), unit_pts, unit_dts});
                unit.clear();
                unit_has_vcl = false;
                unit_pts = unit_dts = kNoTimestamp;
            }
            if (unit.empty()) {
                for (auto it = stamps.rbegin(); it != stamps.rend(); ++it) {
                    if (it->offset <= nal_offset + code + 1) {
                        unit_pts = it->pts;
                        unit_dts = it->dts;
                        stamps.erase(stamps.begin(), it.base());
                        break;
                    }
                }
            }
            finish_nal(nal, done);
        }
        start = next;
        code = next_code;
        processed = start;
    }
    consumed += processed;
    pending.erase(pending.begin(), pending.begin() + static_cast<ptrdiff_t>(processed));
    for (auto &stamp : stamps)
        stamp.offset = std::max(stamp.offset, consumed);
}

void AccessUnitAssembler::finish_nal(std::span<const uint8_t> nal, std::vector<Unit> &) {
    const uint8_t type = nal_type(nal);
    if (type == NAL_SPS || type == NAL_PPS)
        sets.add(nal);
    if (is_vcl(type))
        unit_has_vcl = true;
    static constexpr uint8_t start[] = {0, 0, 0, 1};
    unit.insert(unit.end(), start, start + 4);
    unit.insert(unit.end(), nal.begin(), nal.end());
}

void AccessUnitAssembler::take(std::vector<Unit> &out, bool end) {
    if (end) {
        size_t code = 0;
        const size_t start = find_start_code(pending, 0, code);
        if (start != SIZE_MAX) {
            std::span<const uint8_t> nal(pending.data() + start + code, pending.size() - start - code);
            while (!nal.empty() && nal.back() == 0)
                nal = nal.first(nal.size() - 1);
            if (!nal.empty()) {
                const uint8_t type = nal_type(nal);
                bool begins = unit_has_vcl && (type == NAL_AUD || type == NAL_SPS || type == NAL_PPS || type == NAL_SEI);
                if (unit_has_vcl && is_vcl(type)) {
                    const auto slice = parse_slice_header(nal, sets);
                    begins = slice && slice->first_mb == 0;
                }
                if (begins && !unit.empty()) {
                    done.push_back({std::move(unit), unit_pts, unit_dts});
                    unit.clear();
                    unit_has_vcl = false;
                    unit_pts = unit_dts = kNoTimestamp;
                    if (!stamps.empty()) {
                        unit_pts = stamps.back().pts;
                        unit_dts = stamps.back().dts;
                    }
                }
                finish_nal(nal, done);
            }
        }
        pending.clear();
        stamps.clear();
        if (!unit.empty() && unit_has_vcl)
            done.push_back({std::move(unit), unit_pts, unit_dts});
        unit.clear();
        unit_has_vcl = false;
        unit_pts = unit_dts = kNoTimestamp;
    }
    for (auto &u : done)
        out.push_back(std::move(u));
    done.clear();
}

}
