// SPDX-License-Identifier: GPL-2.0-or-later
#include "NWSysCodec.h"
#include "NWH264Syntax.h"

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavcodec/parser.h"
#include "libavutil/channel_layout.h"
#include "libavutil/frame.h"
}

#include <climits>
#include <cstring>
#include <map>
#include <memory>

namespace {

using namespace nwsyscodec;

struct VideoState {
    std::unique_ptr<H264Decoder> decoder;
    std::map<int64_t, int64_t> durations;
    bool drained = false;
};

struct VideoPriv {
    VideoState *state;
};

int video_init(AVCodecContext *avctx) {
    auto *priv = static_cast<VideoPriv *>(avctx->priv_data);
    priv->state = new VideoState;
    H264Decoder::Options options;
    options.layout = PlaneLayout::I420;
    priv->state->decoder = H264Decoder::create(options);
    if (!priv->state->decoder)
        return AVERROR(ENOMEM);
    if (avctx->extradata && avctx->extradata_size > 0) {
        std::span<const uint8_t> extra(avctx->extradata, static_cast<size_t>(avctx->extradata_size));
        if (extra[0] == 1)
            priv->state->decoder->set_avcc(extra);
        else
            priv->state->decoder->decode(extra);
    }
    avctx->pix_fmt = AV_PIX_FMT_YUV420P;
    avctx->ticks_per_frame = 2;
    return 0;
}

int video_close(AVCodecContext *avctx) {
    auto *priv = static_cast<VideoPriv *>(avctx->priv_data);
    delete priv->state;
    priv->state = nullptr;
    return 0;
}

void video_flush(AVCodecContext *avctx) {
    auto *priv = static_cast<VideoPriv *>(avctx->priv_data);
    if (!priv->state)
        return;
    priv->state->decoder->flush();
    priv->state->durations.clear();
    priv->state->drained = false;
}

void update_context(AVCodecContext *avctx, const StreamInfo &info) {
    avctx->width = static_cast<int>(info.display_width);
    avctx->height = static_cast<int>(info.display_height);
    avctx->coded_width = static_cast<int>(info.coded_width);
    avctx->coded_height = static_cast<int>(info.coded_height);
    avctx->refs = static_cast<int>(info.max_ref_frames);
    avctx->profile = info.profile;
    avctx->level = info.level;
    avctx->pix_fmt = info.full_range ? AV_PIX_FMT_YUVJ420P : AV_PIX_FMT_YUV420P;
    if (info.sar_num && info.sar_den)
        avctx->sample_aspect_ratio = AVRational{static_cast<int>(info.sar_num), static_cast<int>(info.sar_den)};
    if (info.frame_rate_num && info.frame_rate_den)
        av_reduce(&avctx->framerate.num, &avctx->framerate.den, info.frame_rate_num, info.frame_rate_den, 1 << 30);
}

int video_decode(AVCodecContext *avctx, void *data, int *got_frame, AVPacket *packet) {
    auto *priv = static_cast<VideoPriv *>(avctx->priv_data);
    auto *frame = static_cast<AVFrame *>(data);
    *got_frame = 0;
    VideoState &state = *priv->state;
    if (packet->size > 0) {
        state.decoder->decode({packet->data, static_cast<size_t>(packet->size)},
            packet->pts == AV_NOPTS_VALUE ? kNoTimestamp : packet->pts,
            packet->dts == AV_NOPTS_VALUE ? kNoTimestamp : packet->dts);
        if (packet->pts != AV_NOPTS_VALUE && packet->duration)
            state.durations[packet->pts] = packet->duration;
        state.drained = false;
    } else if (!state.drained) {
        state.decoder->drain();
        state.drained = true;
    }
    StreamInfo info;
    if (state.decoder->info(info))
        update_context(avctx, info);

    Picture picture;
    if (!state.decoder->receive(picture))
        return packet->size;

    av_frame_unref(frame);
    frame->format = picture.full_range ? AV_PIX_FMT_YUVJ420P : AV_PIX_FMT_YUV420P;
    frame->width = static_cast<int>(picture.display_width);
    frame->height = static_cast<int>(picture.display_height);
    if (av_frame_get_buffer(frame, 32) < 0)
        return AVERROR(ENOMEM);
    for (int plane = 0; plane < 3; ++plane) {
        const uint32_t shift = plane ? 1 : 0;
        const uint32_t rows = picture.display_height >> shift, cols = picture.display_width >> shift;
        const uint8_t *src = picture.plane(plane) + size_t(picture.crop_top >> shift) * picture.stride(plane) +
            (picture.crop_left >> shift);
        for (uint32_t r = 0; r < rows; ++r)
            std::memcpy(frame->data[plane] + size_t(r) * frame->linesize[plane], src + size_t(r) * picture.stride(plane), cols);
    }
    frame->pkt_pts = picture.pts == kNoTimestamp ? AV_NOPTS_VALUE : picture.pts;
    frame->pts = frame->pkt_pts;
    auto duration = state.durations.find(picture.pts);
    if (duration != state.durations.end()) {
        av_frame_set_pkt_duration(frame, duration->second);
        state.durations.erase(state.durations.begin(), std::next(duration));
    }
    frame->key_frame = picture.key;
    frame->pict_type = picture.key ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    frame->sample_aspect_ratio = avctx->sample_aspect_ratio;
    frame->color_range = picture.full_range ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    *got_frame = 1;
    return packet->size;
}

struct AudioPriv {
    AacDecoder *decoder;
};

int audio_init(AVCodecContext *avctx) {
    auto *priv = static_cast<AudioPriv *>(avctx->priv_data);
    AacConfig config;
    if (avctx->extradata && avctx->extradata_size > 0)
        config.asc.assign(avctx->extradata, avctx->extradata + avctx->extradata_size);
    config.sample_rate = avctx->sample_rate > 0 ? static_cast<uint32_t>(avctx->sample_rate) : 44100;
    config.channels = avctx->channels > 0 ? static_cast<uint32_t>(avctx->channels) : 2;
    config.measure_raw_frames = true;
    priv->decoder = AacDecoder::create(config).release();
    if (!priv->decoder)
        return AVERROR(ENOMEM);
    avctx->sample_fmt = AV_SAMPLE_FMT_S16;
    return 0;
}

int audio_close(AVCodecContext *avctx) {
    auto *priv = static_cast<AudioPriv *>(avctx->priv_data);
    delete priv->decoder;
    priv->decoder = nullptr;
    return 0;
}

void audio_flush(AVCodecContext *avctx) {
    auto *priv = static_cast<AudioPriv *>(avctx->priv_data);
    if (priv->decoder)
        priv->decoder->flush();
}

int audio_decode(AVCodecContext *avctx, void *data, int *got_frame, AVPacket *packet) {
    auto *priv = static_cast<AudioPriv *>(avctx->priv_data);
    auto *frame = static_cast<AVFrame *>(data);
    *got_frame = 0;
    if (!packet->size)
        return 0;
    std::vector<int16_t> pcm;
    size_t consumed = 0;
    if (!priv->decoder->decode({packet->data, static_cast<size_t>(packet->size)}, pcm, consumed))
        return AVERROR_INVALIDDATA;
    const int channels = static_cast<int>(priv->decoder->channels());
    const int rate = static_cast<int>(priv->decoder->sample_rate());
    if (channels <= 0 || pcm.empty())
        return static_cast<int>(consumed);
    avctx->channels = channels;
    avctx->channel_layout = av_get_default_channel_layout(channels);
    avctx->sample_rate = rate;
    avctx->sample_fmt = AV_SAMPLE_FMT_S16;
    frame->nb_samples = static_cast<int>(pcm.size() / channels);
    frame->format = AV_SAMPLE_FMT_S16;
    av_frame_set_channels(frame, channels);
    frame->channel_layout = avctx->channel_layout;
    frame->sample_rate = rate;
    if (av_frame_get_buffer(frame, 0) < 0)
        return AVERROR(ENOMEM);
    std::memcpy(frame->data[0], pcm.data(), pcm.size() * sizeof(int16_t));
    *got_frame = 1;
    return static_cast<int>(consumed);
}

struct ParserState {
    h264::ParameterSets sets;
    uint32_t scan = 0xffffffff;
    bool await_header = false;
    bool await_first_mb = false;
    bool frame_has_vcl = false;

    void reset_scan() {
        scan = 0xffffffff;
        await_header = await_first_mb = frame_has_vcl = false;
    }

    int find_frame_end(const uint8_t *buf, int size) {
        for (int i = 0; i < size; ++i) {
            const uint8_t b = buf[i];
            if (await_first_mb) {
                await_first_mb = false;
                if (b & 0x80) {
                    if (frame_has_vcl) {
                        reset_scan();
                        return i - 4;
                    }
                    frame_has_vcl = true;
                }
            } else if (await_header) {
                await_header = false;
                const uint8_t type = b & 0x1f;
                if ((type >= 6 && type <= 9) || (type >= 14 && type <= 18)) {
                    if (frame_has_vcl) {
                        reset_scan();
                        return i - 3;
                    }
                } else if (type == 1 || type == 2 || type == 5) {
                    await_first_mb = true;
                }
            }
            scan = (scan << 8) | b;
            if ((scan & 0xffffff) == 1)
                await_header = true;
        }
        return END_NOT_FOUND;
    }

    void parse_frame(AVCodecParserContext *s, AVCodecContext *avctx, const uint8_t *buf, int size) {
        s->pict_type = AV_PICTURE_TYPE_I;
        s->key_frame = 0;
        s->picture_structure = AV_PICTURE_STRUCTURE_UNKNOWN;
        h264::SeiTiming sei;
        std::vector<std::span<const uint8_t>> seis;
        std::optional<h264::SliceHeader> slice;
        for (const auto &nal : h264::split_annexb({buf, static_cast<size_t>(size)})) {
            const uint8_t type = h264::nal_type(nal);
            if (type == h264::NAL_SPS || type == h264::NAL_PPS) {
                sets.add(nal);
            } else if (type == h264::NAL_SEI) {
                seis.push_back(nal);
            } else if (h264::is_vcl(type)) {
                slice = h264::parse_slice_header(nal, sets);
                break;
            }
        }
        const h264::Sps *sps = slice ? sets.sps_for_pps(slice->pps_id) : nullptr;
        for (const auto &nal : seis)
            h264::parse_sei(nal, sps, sei);
        if (sei.picture_timing) {
            s->dts_sync_point = sei.buffering_period ? 1 : 0;
            s->dts_ref_dts_delta = static_cast<int>(sei.cpb_removal_delay);
            s->pts_dts_delta = static_cast<int>(sei.dpb_output_delay);
        } else {
            s->dts_sync_point = INT_MIN;
            s->dts_ref_dts_delta = INT_MIN;
            s->pts_dts_delta = INT_MIN;
        }
        if (!slice || !sps)
            return;
        static constexpr AVPictureType types[5] = {AV_PICTURE_TYPE_P, AV_PICTURE_TYPE_B, AV_PICTURE_TYPE_I,
            AV_PICTURE_TYPE_SP, AV_PICTURE_TYPE_SI};
        s->pict_type = types[slice->slice_type % 5];
        const h264::Pps *pps = sets.pps(slice->pps_id);
        if (slice->idr() || sei.recovery_point ||
            (sps->max_num_ref_frames <= 1 && pps && pps->num_ref_idx_l0_default <= 1 && s->pict_type == AV_PICTURE_TYPE_I))
            s->key_frame = 1;
        s->coded_width = static_cast<int>(sps->coded_width());
        s->coded_height = static_cast<int>(sps->coded_height());
        s->width = static_cast<int>(sps->display_width());
        s->height = static_cast<int>(sps->display_height());
        s->format = sps->chroma_format_idc == 1 && sps->bit_depth_luma == 8 ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_NONE;
        avctx->profile = sps->profile_idc;
        avctx->level = sps->level_idc;
        const bool frame = !slice->field_pic;
        const uint32_t pic_struct = sei.has_pic_struct ? sei.pic_struct : 0;
        if (sps->pic_struct_present && sei.has_pic_struct) {
            static constexpr int repeat[9] = {1, 0, 0, 1, 1, 2, 2, 3, 5};
            s->repeat_pict = repeat[pic_struct];
        } else {
            s->repeat_pict = frame ? 1 : 0;
        }
        if (frame) {
            s->picture_structure = AV_PICTURE_STRUCTURE_FRAME;
            if (sps->pic_struct_present && sei.has_pic_struct) {
                s->field_order = (pic_struct == 3 || pic_struct == 5) ? AV_FIELD_TT
                    : (pic_struct == 4 || pic_struct == 6)            ? AV_FIELD_BB
                                                                      : AV_FIELD_PROGRESSIVE;
            } else {
                s->field_order = slice->delta_poc_bottom > 0 ? AV_FIELD_TT
                    : slice->delta_poc_bottom < 0            ? AV_FIELD_BB
                                                             : AV_FIELD_PROGRESSIVE;
            }
        } else {
            s->picture_structure = slice->bottom_field ? AV_PICTURE_STRUCTURE_BOTTOM_FIELD : AV_PICTURE_STRUCTURE_TOP_FIELD;
            s->field_order = AV_FIELD_UNKNOWN;
        }
    }
};

struct ParserPriv {
    ParseContext pc;
    ParserState *state;
};

int parser_init(AVCodecParserContext *s) {
    auto *priv = static_cast<ParserPriv *>(s->priv_data);
    priv->state = new ParserState;
    return 0;
}

int parser_parse(AVCodecParserContext *s, AVCodecContext *avctx, const uint8_t **out, int *out_size,
    const uint8_t *buf, int buf_size) {
    auto *priv = static_cast<ParserPriv *>(s->priv_data);
    ParserState &state = *priv->state;
    int next;
    if (s->flags & PARSER_FLAG_COMPLETE_FRAMES) {
        next = buf_size;
    } else {
        next = state.find_frame_end(buf, buf_size);
        if (ff_combine_frame(&priv->pc, next, &buf, &buf_size) < 0) {
            *out = nullptr;
            *out_size = 0;
            return buf_size;
        }
        if (next < 0 && next != END_NOT_FOUND)
            state.find_frame_end(&priv->pc.buffer[priv->pc.last_index + next], -next);
    }
    state.parse_frame(s, avctx, buf, buf_size);
    *out = buf;
    *out_size = buf_size;
    return next;
}

void parser_close(AVCodecParserContext *s) {
    auto *priv = static_cast<ParserPriv *>(s->priv_data);
    delete priv->state;
    priv->state = nullptr;
    ff_parse_close(s);
}

AVCodec h264_decoder;
AVCodec aac_decoder;
AVCodecParser h264_parser;

bool register_codecs() {
    h264_decoder.name = "h264";
    h264_decoder.long_name = "H.264 (system decoder)";
    h264_decoder.type = AVMEDIA_TYPE_VIDEO;
    h264_decoder.id = AV_CODEC_ID_H264;
    h264_decoder.capabilities = AV_CODEC_CAP_DELAY;
    h264_decoder.priv_data_size = sizeof(VideoPriv);
    h264_decoder.init = video_init;
    h264_decoder.close = video_close;
    h264_decoder.decode = video_decode;
    h264_decoder.flush = video_flush;
    avcodec_register(&h264_decoder);

    aac_decoder.name = "aac";
    aac_decoder.long_name = "AAC (system decoder)";
    aac_decoder.type = AVMEDIA_TYPE_AUDIO;
    aac_decoder.id = AV_CODEC_ID_AAC;
    aac_decoder.priv_data_size = sizeof(AudioPriv);
    aac_decoder.init = audio_init;
    aac_decoder.close = audio_close;
    aac_decoder.decode = audio_decode;
    aac_decoder.flush = audio_flush;
    avcodec_register(&aac_decoder);

    h264_parser.codec_ids[0] = AV_CODEC_ID_H264;
    h264_parser.priv_data_size = sizeof(ParserPriv);
    h264_parser.parser_init = parser_init;
    h264_parser.parser_parse = parser_parse;
    h264_parser.parser_close = parser_close;
    av_register_codec_parser(&h264_parser);
    return true;
}

}

bool NWRegisterSystemCodecs() {
    static const bool registered = register_codecs();
    return registered;
}

static const bool system_codecs_ready = NWRegisterSystemCodecs();
