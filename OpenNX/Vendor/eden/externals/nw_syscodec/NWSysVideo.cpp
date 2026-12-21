// SPDX-License-Identifier: GPL-2.0-or-later
#include "NWSysCodec.h"
#include "NWSysEngine.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <unordered_map>

namespace nwsyscodec {

uint8_t *Picture::plane(int index) {
    return const_cast<uint8_t *>(static_cast<const Picture *>(this)->plane(index));
}

const uint8_t *Picture::plane(int index) const {
    const size_t luma = size_t(width) * height;
    if (data.size() < luma * 3 / 2)
        return nullptr;
    switch (index) {
    case 0: return data.data();
    case 1: return data.data() + luma;
    case 2: return layout == PlaneLayout::I420 ? data.data() + luma + luma / 4 : nullptr;
    default: return nullptr;
    }
}

uint32_t Picture::stride(int index) const {
    if (index == 0 || layout == PlaneLayout::NV12)
        return index <= 1 ? width : 0;
    return index <= 2 ? width / 2 : 0;
}

uint32_t Picture::plane_height(int index) const {
    return index == 0 ? height : height / 2;
}

namespace detail {

void fill_picture(Picture &out, const h264::Sps &sps, PlaneLayout layout, const uint8_t *y, size_t y_stride,
    const uint8_t *uv, size_t uv_stride, uint32_t src_width, uint32_t src_height, bool uv_planar,
    const uint8_t *v, size_t v_stride) {
    const uint32_t w = sps.coded_width(), h = sps.coded_height();
    out.layout = layout;
    out.width = w;
    out.height = h;
    out.crop_left = sps.crop_left;
    out.crop_top = sps.crop_top;
    out.display_width = sps.display_width();
    out.display_height = sps.display_height();
    out.full_range = sps.full_range;
    out.interlaced = !sps.frame_mbs_only;
    out.data.resize(size_t(w) * h * 3 / 2);

    uint32_t ox = 0, oy = 0;
    if (src_width < w || src_height < h) {
        if (src_width == sps.display_width() && src_height == sps.display_height()) {
            ox = sps.crop_left;
            oy = sps.crop_top;
        }
    }
    const uint32_t cw = std::min(src_width, w - ox) & ~1u;
    const uint32_t ch = std::min(src_height, h - oy) & ~1u;
    if (!cw || !ch) {
        std::fill(out.data.begin(), out.data.begin() + size_t(w) * h, uint8_t(16));
        std::fill(out.data.begin() + size_t(w) * h, out.data.end(), uint8_t(128));
        return;
    }
    uint8_t *dy = out.data.data();
    for (uint32_t r = 0; r < ch; ++r) {
        uint8_t *row = dy + size_t(oy + r) * w;
        std::memcpy(row + ox, y + size_t(r) * y_stride, cw);
        if (ox)
            std::memset(row, row[ox], ox);
        if (ox + cw < w)
            std::memset(row + ox + cw, row[ox + cw - 1], w - ox - cw);
    }
    for (uint32_t r = 0; r < oy; ++r)
        std::memcpy(dy + size_t(r) * w, dy + size_t(oy) * w, w);
    for (uint32_t r = oy + ch; r < h; ++r)
        std::memcpy(dy + size_t(r) * w, dy + size_t(oy + ch - 1) * w, w);

    const uint32_t cw2 = w / 2, ch2 = h / 2, ox2 = ox / 2, oy2 = oy / 2, sw2 = cw / 2, sh2 = ch / 2;
    uint8_t *chroma = dy + size_t(w) * h;
    if (layout == PlaneLayout::NV12) {
        for (uint32_t r = 0; r < sh2; ++r) {
            uint8_t *row = chroma + size_t(oy2 + r) * w;
            if (!uv_planar) {
                std::memcpy(row + ox2 * 2, uv + size_t(r) * uv_stride, size_t(sw2) * 2);
            } else {
                const uint8_t *cb = uv + size_t(r) * uv_stride, *cr = v + size_t(r) * v_stride;
                for (uint32_t c = 0; c < sw2; ++c) {
                    row[(ox2 + c) * 2] = cb[c];
                    row[(ox2 + c) * 2 + 1] = cr[c];
                }
            }
            for (uint32_t c = 0; c < ox2; ++c) {
                row[c * 2] = row[ox2 * 2];
                row[c * 2 + 1] = row[ox2 * 2 + 1];
            }
            for (uint32_t c = ox2 + sw2; c < cw2; ++c) {
                row[c * 2] = row[(ox2 + sw2 - 1) * 2];
                row[c * 2 + 1] = row[(ox2 + sw2 - 1) * 2 + 1];
            }
        }
        for (uint32_t r = 0; r < oy2; ++r)
            std::memcpy(chroma + size_t(r) * w, chroma + size_t(oy2) * w, w);
        for (uint32_t r = oy2 + sh2; r < ch2; ++r)
            std::memcpy(chroma + size_t(r) * w, chroma + size_t(oy2 + sh2 - 1) * w, w);
    } else {
        uint8_t *pu = chroma, *pv = chroma + size_t(cw2) * ch2;
        for (uint32_t r = 0; r < sh2; ++r) {
            uint8_t *ru = pu + size_t(oy2 + r) * cw2, *rv = pv + size_t(oy2 + r) * cw2;
            if (!uv_planar) {
                const uint8_t *src = uv + size_t(r) * uv_stride;
                for (uint32_t c = 0; c < sw2; ++c) {
                    ru[ox2 + c] = src[c * 2];
                    rv[ox2 + c] = src[c * 2 + 1];
                }
            } else {
                std::memcpy(ru + ox2, uv + size_t(r) * uv_stride, sw2);
                std::memcpy(rv + ox2, v + size_t(r) * v_stride, sw2);
            }
            if (ox2) {
                std::memset(ru, ru[ox2], ox2);
                std::memset(rv, rv[ox2], ox2);
            }
            if (ox2 + sw2 < cw2) {
                std::memset(ru + ox2 + sw2, ru[ox2 + sw2 - 1], cw2 - ox2 - sw2);
                std::memset(rv + ox2 + sw2, rv[ox2 + sw2 - 1], cw2 - ox2 - sw2);
            }
        }
        for (uint8_t *p : {pu, pv}) {
            for (uint32_t r = 0; r < oy2; ++r)
                std::memcpy(p + size_t(r) * cw2, p + size_t(oy2) * cw2, cw2);
            for (uint32_t r = oy2 + sh2; r < ch2; ++r)
                std::memcpy(p + size_t(r) * cw2, p + size_t(oy2 + sh2 - 1) * cw2, cw2);
        }
    }
}

}

namespace {

using namespace h264;

class FrontEnd final : public H264Decoder {
public:
    explicit FrontEnd(const Options &options) : engine(detail::make_video_engine(options.layout)) {}

    bool set_avcc(std::span<const uint8_t> record) override {
        if (record.size() < 7 || record[0] != 1)
            return false;
        length_size = (record[4] & 3) + 1;
        size_t at = 5;
        for (int kind = 0; kind < 2; ++kind) {
            if (at >= record.size())
                return false;
            const unsigned count = kind == 0 ? record[at] & 31 : record[at];
            ++at;
            for (unsigned i = 0; i < count; ++i) {
                if (at + 2 > record.size())
                    return false;
                const size_t size = (size_t(record[at]) << 8) | record[at + 1];
                at += 2;
                if (at + size > record.size())
                    return false;
                if (sets.add(record.subspan(at, size)))
                    configured = false;
                at += size;
            }
        }
        return true;
    }

    bool decode(std::span<const uint8_t> data, int64_t pts, int64_t dts) override {
        timing = {};
        if (!engine || data.empty())
            return false;
        nals.clear();
        if (length_size && !split_length_prefixed(data, length_size, nals))
            nals.clear();
        if (nals.empty())
            nals = split_annexb(data);
        if (nals.empty())
            return false;

        pictures.clear();
        seis.clear();
        for (const auto &nal : nals) {
            const uint8_t type = nal_type(nal);
            if (type == NAL_SPS || type == NAL_PPS) {
                if (sets.add(nal))
                    configured = false;
            } else if (type == NAL_SEI) {
                seis.push_back(nal);
            } else if (is_vcl(type)) {
                const auto slice = parse_slice_header(nal, sets);
                if (!slice)
                    continue;
                if (pictures.empty() || slice->first_mb == 0)
                    pictures.push_back({*slice, {}});
                pictures.back().nals.push_back(nal);
            }
        }
        if (pictures.empty())
            return true;

        const Sps *first_sps = sets.sps_for_pps(pictures.front().header.pps_id);
        timing.vcl = true;
        timing.key = pictures.front().header.idr();
        if (first_sps) {
            SeiTiming sei;
            for (const auto &nal : seis)
                parse_sei(nal, first_sps, sei);
            timing.picture_timing = sei.picture_timing;
            timing.buffering_period = sei.buffering_period;
            timing.cpb_removal_delay = sei.cpb_removal_delay;
            timing.dpb_output_delay = sei.dpb_output_delay;
            timing.key = timing.key || sei.recovery_point;
            const auto &first = pictures.front().header;
            if (first.field_pic)
                timing.pic_struct = first.bottom_field ? 2 : 1;
            else if (sei.has_pic_struct)
                timing.pic_struct = sei.pic_struct;
        }

        bool ok = true;
        bool first_picture = true;
        for (auto &picture : pictures) {
            const SliceHeader &h = picture.header;
            const Pps *pps = sets.pps(h.pps_id);
            const Sps *sps = pps ? sets.sps(pps->sps_id) : nullptr;
            if (!sps) {
                ok = false;
                continue;
            }
            if (!configured || active_sps != pps->sps_id) {
                std::vector<std::span<const uint8_t>> sps_units, pps_units;
                sets.collect(pps->sps_id, sps_units, pps_units);
                if (!engine->configure(sps_units, pps_units, *sps)) {
                    ok = false;
                    continue;
                }
                configured = true;
                active_sps = pps->sps_id;
                stream = *sps;
                have_stream = true;
            }

            const bool second_field = h.field_pic && last_field && !last_field->second &&
                last_field->bottom != h.bottom_field && last_field->frame_num == h.frame_num && !h.idr();
            const int32_t poc = poc_state.compute(h, *sps);

            build_samples(picture.nals);
            if (second_field) {
                last_field->second = true;
                engine->submit(length_prefixed, annexb, last_field->tag, false);
                continue;
            }
            const uint64_t tag = next_tag++;
            Meta meta;
            meta.pts = first_picture ? pts : kNoTimestamp;
            meta.dts = first_picture ? dts : kNoTimestamp;
            meta.key = h.idr() || (first_picture && timing.key);
            first_picture = false;
            if (!engine->submit(length_prefixed, annexb, tag, h.idr())) {
                ok = false;
                last_field.reset();
                continue;
            }
            metas[tag] = meta;
            if (h.field_pic)
                last_field = Field{tag, h.bottom_field, h.frame_num, false};
            else
                last_field.reset();
            const uint32_t max_frame_num = 1u << sps->log2_max_frame_num;
            const bool gap = have_frame_num && h.frame_num != prev_frame_num &&
                h.frame_num != (prev_frame_num + 1) % max_frame_num && !sps->gaps_in_frame_num_allowed;
            prev_frame_num = h.frame_num;
            have_frame_num = true;
            order.push({tag, poc, h.idr()}, h.slice_type == 1, h.idr() || gap, *sps, due_tags);
        }
        resolve();
        return ok;
    }

    void drain() override {
        order.drain(due_tags);
        if (engine)
            engine->finish();
        resolve(true);
        last_field.reset();
    }

    void flush() override {
        order.reset();
        poc_state.reset();
        have_frame_num = false;
        if (engine)
            engine->reset();
        metas.clear();
        due_tags.clear();
        ready.clear();
        last_field.reset();
        timing = {};
    }

    bool receive(Picture &picture) override {
        resolve();
        if (ready.empty())
            return false;
        picture = std::move(ready.front());
        ready.pop_front();
        return true;
    }

    size_t pending() const override { return ready.size(); }

    bool info(StreamInfo &out) const override {
        if (!have_stream)
            return false;
        const Sps &s = stream;
        out.coded_width = s.coded_width();
        out.coded_height = s.coded_height();
        out.display_width = s.display_width();
        out.display_height = s.display_height();
        out.crop_left = s.crop_left;
        out.crop_top = s.crop_top;
        out.profile = s.profile_idc;
        out.level = s.level_idc;
        out.max_ref_frames = s.max_num_ref_frames;
        out.full_range = s.full_range;
        out.sar_num = s.sar_num;
        out.sar_den = s.sar_den;
        if (s.aspect_ratio_idc && s.aspect_ratio_idc < 17) {
            static constexpr uint16_t table[17][2] = {{0, 1}, {1, 1}, {12, 11}, {10, 11}, {16, 11}, {40, 33},
                {24, 11}, {20, 11}, {32, 11}, {80, 33}, {18, 11}, {15, 11}, {64, 33}, {160, 99}, {4, 3},
                {3, 2}, {2, 1}};
            out.sar_num = table[s.aspect_ratio_idc][0];
            out.sar_den = table[s.aspect_ratio_idc][1];
        }
        if (s.timing_info) {
            out.frame_rate_num = s.time_scale;
            out.frame_rate_den = s.num_units_in_tick * 2;
        }
        return true;
    }

    const AccessUnitTiming &last_timing() const override { return timing; }

private:
    struct PictureUnits {
        SliceHeader header;
        std::vector<std::span<const uint8_t>> nals;
    };
    struct Meta {
        int64_t pts = kNoTimestamp, dts = kNoTimestamp;
        bool key = false;
    };
    struct Field {
        uint64_t tag;
        bool bottom;
        uint32_t frame_num;
        bool second;
    };

    void build_samples(const std::vector<std::span<const uint8_t>> &units) {
        length_prefixed.clear();
        annexb.clear();
        for (const auto &nal : units) {
            const uint32_t size = static_cast<uint32_t>(nal.size());
            const uint8_t prefix[4] = {uint8_t(size >> 24), uint8_t(size >> 16), uint8_t(size >> 8), uint8_t(size)};
            static constexpr uint8_t start[4] = {0, 0, 0, 1};
            length_prefixed.insert(length_prefixed.end(), prefix, prefix + 4);
            length_prefixed.insert(length_prefixed.end(), nal.begin(), nal.end());
            annexb.insert(annexb.end(), start, start + 4);
            annexb.insert(annexb.end(), nal.begin(), nal.end());
        }
    }

    void resolve(bool final = false) {
        while (!due_tags.empty()) {
            const uint64_t tag = due_tags.front();
            Picture picture;
            const auto result = engine->take(tag, picture);
            if (result == detail::Take::NotYet && !final)
                break;
            due_tags.erase(due_tags.begin());
            auto meta = metas.find(tag);
            if (result == detail::Take::Ready) {
                if (meta != metas.end()) {
                    picture.pts = meta->second.pts;
                    picture.dts = meta->second.dts;
                    picture.key = meta->second.key;
                }
                ready.push_back(std::move(picture));
            } else {
                engine->discard(tag);
            }
            if (meta != metas.end())
                metas.erase(meta);
        }
    }

    std::unique_ptr<detail::VideoEngine> engine;
    ParameterSets sets;
    PocState poc_state;
    OutputOrder order;
    unsigned length_size = 0;
    bool configured = false;
    uint32_t active_sps = UINT32_MAX;
    Sps stream;
    bool have_stream = false;
    uint64_t next_tag = 1;
    uint32_t prev_frame_num = 0;
    bool have_frame_num = false;
    std::unordered_map<uint64_t, Meta> metas;
    std::vector<uint64_t> due_tags;
    std::deque<Picture> ready;
    std::optional<Field> last_field;
    AccessUnitTiming timing;
    std::vector<std::span<const uint8_t>> nals, seis;
    std::vector<PictureUnits> pictures;
    std::vector<uint8_t> length_prefixed, annexb;
};

}

std::unique_ptr<H264Decoder> H264Decoder::create(const Options &options) {
    auto decoder = std::make_unique<FrontEnd>(options);
    return decoder;
}

struct H264StreamSplitter::State {
    h264::AccessUnitAssembler assembler;
};

H264StreamSplitter::H264StreamSplitter() : state(std::make_unique<State>()) {}
H264StreamSplitter::~H264StreamSplitter() = default;

void H264StreamSplitter::push(std::span<const uint8_t> data, int64_t pts, int64_t dts) {
    state->assembler.push(data, pts, dts);
}

void H264StreamSplitter::take(std::vector<Unit> &out, bool end) {
    std::vector<h264::AccessUnitAssembler::Unit> units;
    state->assembler.take(units, end);
    for (auto &u : units)
        out.push_back({std::move(u.data), u.pts, u.dts});
}

void H264StreamSplitter::reset() {
    state->assembler.reset();
}

}
