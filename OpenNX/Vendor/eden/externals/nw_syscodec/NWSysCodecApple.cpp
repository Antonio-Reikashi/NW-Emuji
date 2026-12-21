// SPDX-License-Identifier: GPL-2.0-or-later
#include "NWSysCodec.h"
#include "NWSysEngine.h"
#include "NWAacSyntaxInternal.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace nwsyscodec {
namespace detail {
namespace {

template <typename T>
struct CFHolder {
    T ref = nullptr;
    CFHolder() = default;
    CFHolder(const CFHolder &) = delete;
    CFHolder &operator=(const CFHolder &) = delete;
    ~CFHolder() { reset(); }
    void reset(T value = nullptr) {
        if (ref)
            CFRelease(ref);
        ref = value;
    }
};

class ToolboxVideo final : public VideoEngine {
public:
    explicit ToolboxVideo(PlaneLayout layout) : layout(layout) {}
    ~ToolboxVideo() override { close_session(); }

    bool configure(std::span<const std::span<const uint8_t>> sps_units, std::span<const std::span<const uint8_t>> pps_units,
        const h264::Sps &active) override {
        if (sps_units.empty() || pps_units.empty())
            return false;
        std::vector<const uint8_t *> pointers;
        std::vector<size_t> sizes;
        for (const auto &unit : sps_units) {
            pointers.push_back(unit.data());
            sizes.push_back(unit.size());
        }
        for (const auto &unit : pps_units) {
            pointers.push_back(unit.data());
            sizes.push_back(unit.size());
        }
        CMVideoFormatDescriptionRef description = nullptr;
        OSStatus status = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, pointers.size(),
            pointers.data(), sizes.data(), 4, &description);
        if (status != noErr || !description)
            return false;
        const bool range_changed = sps.full_range != active.full_range;
        sps = active;
        if (session && !range_changed && VTDecompressionSessionCanAcceptFormatDescription(session, description)) {
            if (!format.ref || !CMFormatDescriptionEqual(format.ref, description))
                reopen_at_idr = true;
            format.reset(description);
            return true;
        }
        format.reset(description);
        return open_session();
    }

    bool submit(std::span<const uint8_t> sample, std::span<const uint8_t>, uint64_t tag, bool idr) override {
        if (reopen_at_idr && idr)
            close_session();
        if (!session && !open_session())
            return false;
        CMBlockBufferRef block = nullptr;
        OSStatus status = CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, sample.size(),
            kCFAllocatorDefault, nullptr, 0, sample.size(), kCMBlockBufferAssureMemoryNowFlag, &block);
        if (status != noErr)
            return false;
        CFHolder<CMBlockBufferRef> block_holder;
        block_holder.reset(block);
        if (CMBlockBufferReplaceDataBytes(sample.data(), block, 0, sample.size()) != noErr)
            return false;
        CMSampleBufferRef buffer = nullptr;
        const size_t size = sample.size();
        status = CMSampleBufferCreateReady(kCFAllocatorDefault, block, format.ref, 1, 0, nullptr, 1, &size, &buffer);
        if (status != noErr || !buffer)
            return false;
        CFHolder<CMSampleBufferRef> buffer_holder;
        buffer_holder.reset(buffer);

        VTDecodeInfoFlags info = 0;
        status = VTDecompressionSessionDecodeFrame(session, buffer, 0, reinterpret_cast<void *>(tag), &info);
        if (status == kVTInvalidSessionErr) {
            if (!open_session())
                return false;
            status = VTDecompressionSessionDecodeFrame(session, buffer, 0, reinterpret_cast<void *>(tag), &info);
        }
        VTDecompressionSessionWaitForAsynchronousFrames(session);
        if (status != noErr) {
            done.erase(tag);
            return false;
        }
        return true;
    }

    Take take(uint64_t tag, Picture &out) override {
        auto it = done.find(tag);
        if (it == done.end())
            return Take::Gone;
        out = std::move(it->second);
        done.erase(it);
        return Take::Ready;
    }

    void discard(uint64_t tag) override { done.erase(tag); }

    void finish() override {
        if (session)
            VTDecompressionSessionWaitForAsynchronousFrames(session);
    }

    void reset() override {
        done.clear();
        close_session();
    }

private:
    static void output(void *self_ref, void *frame_ref, OSStatus status, VTDecodeInfoFlags, CVImageBufferRef image,
        CMTime, CMTime) {
        auto *self = static_cast<ToolboxVideo *>(self_ref);
        const uint64_t tag = reinterpret_cast<uint64_t>(frame_ref);
        if (status != noErr || !image)
            return;
        CVPixelBufferRef pixels = image;
        if (CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess)
            return;
        const OSType format = CVPixelBufferGetPixelFormatType(pixels);
        if (CVPixelBufferGetPlaneCount(pixels) == 2 &&
            (format == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)) {
            Picture &picture = self->done[tag];
            fill_picture(picture, self->sps, self->layout,
                static_cast<const uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pixels, 0)),
                CVPixelBufferGetBytesPerRowOfPlane(pixels, 0),
                static_cast<const uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pixels, 1)),
                CVPixelBufferGetBytesPerRowOfPlane(pixels, 1),
                static_cast<uint32_t>(CVPixelBufferGetWidthOfPlane(pixels, 0)),
                static_cast<uint32_t>(CVPixelBufferGetHeightOfPlane(pixels, 0)));
        }
        CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    }

    bool open_session() {
        close_session();
        reopen_at_idr = false;
        if (!format.ref)
            return false;
        const OSType pixel_format = sps.full_range ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange
                                                   : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        CFHolder<CFNumberRef> number;
        number.reset(CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &pixel_format));
        const void *keys[] = {kCVPixelBufferPixelFormatTypeKey};
        const void *values[] = {number.ref};
        CFHolder<CFDictionaryRef> attributes;
        attributes.reset(CFDictionaryCreate(kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
            &kCFTypeDictionaryValueCallBacks));
        VTDecompressionOutputCallbackRecord callback{output, this};
        VTDecompressionSessionRef created = nullptr;
        const OSStatus status = VTDecompressionSessionCreate(kCFAllocatorDefault, format.ref, nullptr,
            attributes.ref, &callback, &created);
        if (status != noErr || !created)
            return false;
        session = created;
        return true;
    }

    void close_session() {
        if (session) {
            VTDecompressionSessionWaitForAsynchronousFrames(session);
            VTDecompressionSessionInvalidate(session);
            CFRelease(session);
            session = nullptr;
        }
    }

    PlaneLayout layout;
    h264::Sps sps;
    CFHolder<CMVideoFormatDescriptionRef> format;
    VTDecompressionSessionRef session = nullptr;
    bool reopen_at_idr = false;
    std::unordered_map<uint64_t, Picture> done;
};

}

std::unique_ptr<VideoEngine> make_video_engine(PlaneLayout layout) {
    return std::make_unique<ToolboxVideo>(layout);
}

}

namespace {

std::vector<uint8_t> esds_cookie(std::span<const uint8_t> asc) {
    std::vector<uint8_t> out;
    auto descriptor = [&](uint8_t tag, size_t size) {
        out.push_back(tag);
        for (int i = 3; i > 0; --i)
            out.push_back(static_cast<uint8_t>((size >> (7 * i)) | 0x80));
        out.push_back(static_cast<uint8_t>(size & 0x7f));
    };
    descriptor(0x03, 3 + 5 + 13 + 5 + asc.size());
    out.insert(out.end(), {0, 0, 0});
    descriptor(0x04, 13 + 5 + asc.size());
    out.push_back(0x40);
    out.push_back(0x15);
    out.insert(out.end(), {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    descriptor(0x05, asc.size());
    out.insert(out.end(), asc.begin(), asc.end());
    return out;
}

constexpr OSStatus kNoMoreInput = 'nwin';

class ToolboxAac final : public AacDecoder {
public:
    explicit ToolboxAac(const AacConfig &config) : config(config) {
        if (!config.asc.empty()) {
            open(config.asc);
        } else if (config.sample_rate && config.channels) {
            uint32_t rate = config.sample_rate;
            if (config.sbr && rate > 24000)
                rate /= 2;
            open(make_asc(2, rate, std::min<uint32_t>(config.channels, 7), config.sbr));
        }
    }
    ~ToolboxAac() override { close(); }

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
            if (!converter)
                return false;
            size_t length = data.size();
            if (config.measure_raw_frames && probe) {
                const size_t measured = aac_frame_end(data.size(), [&](size_t prefix) {
                    AudioConverterReset(probe);
                    return run(probe, data.first(prefix), probe_pcm) > 0;
                });
                if (measured)
                    length = measured;
            }
            raw = data.first(length);
            consumed = length;
        }
        if (!converter || raw.empty())
            return false;

        const UInt32 out_frames = run(converter, raw, pcm);
        if (!out_frames) {
            pcm.clear();
            return false;
        }
        frames = out_frames;
        return true;
    }

    void flush() override {
        if (converter)
            AudioConverterReset(converter);
    }

    uint32_t sample_rate() const override { return static_cast<uint32_t>(output_format.mSampleRate); }
    uint32_t channels() const override { return output_format.mChannelsPerFrame; }
    uint32_t frame_samples() const override { return frames; }

private:
    UInt32 run(AudioConverterRef target, std::span<const uint8_t> raw, std::vector<int16_t> &pcm) {
        input = raw;
        packet = {0, 0, static_cast<UInt32>(raw.size())};
        const UInt32 channels = output_format.mChannelsPerFrame;
        UInt32 out_frames = std::max<UInt32>(frames_per_packet, 1024);
        pcm.resize(size_t(out_frames) * channels);
        AudioBufferList list;
        list.mNumberBuffers = 1;
        list.mBuffers[0].mNumberChannels = channels;
        list.mBuffers[0].mDataByteSize = static_cast<UInt32>(pcm.size() * sizeof(int16_t));
        list.mBuffers[0].mData = pcm.data();
        const OSStatus status = AudioConverterFillComplexBuffer(target, feed, this, &out_frames, &list, nullptr);
        input = {};
        if ((status != noErr && status != kNoMoreInput) || out_frames == 0) {
            if (status != noErr && status != kNoMoreInput)
                AudioConverterReset(target);
            return 0;
        }
        pcm.resize(size_t(out_frames) * channels);
        return out_frames;
    }

    static OSStatus feed(AudioConverterRef, UInt32 *packets, AudioBufferList *data,
        AudioStreamPacketDescription **description, void *user) {
        auto *self = static_cast<ToolboxAac *>(user);
        if (self->input.empty()) {
            *packets = 0;
            return kNoMoreInput;
        }
        data->mNumberBuffers = 1;
        data->mBuffers[0].mNumberChannels = self->output_format.mChannelsPerFrame;
        data->mBuffers[0].mDataByteSize = static_cast<UInt32>(self->input.size());
        data->mBuffers[0].mData = const_cast<uint8_t *>(self->input.data());
        if (description)
            *description = &self->packet;
        *packets = 1;
        self->input = {};
        return noErr;
    }

    bool open(const std::vector<uint8_t> &asc) {
        close();
        if (!parse_asc(asc, info))
            return false;
        const auto cookie = esds_cookie(asc);
        AudioStreamBasicDescription in{};
        in.mFormatID = info.sbr ? kAudioFormatMPEG4AAC_HE : kAudioFormatMPEG4AAC;
        UInt32 size = sizeof(in);
        if (info.sbr || AudioFormatGetProperty(kAudioFormatProperty_FormatInfo, static_cast<UInt32>(cookie.size()),
                            cookie.data(), &size, &in) != noErr) {
            in = {};
            in.mFormatID = info.sbr ? kAudioFormatMPEG4AAC_HE : kAudioFormatMPEG4AAC;
            in.mSampleRate = info.output_rate;
            in.mChannelsPerFrame = info.channel_config ? info.channel_config : 2;
            in.mFramesPerPacket = info.sbr ? 2048 : 1024;
        }
        AudioStreamBasicDescription out{};
        out.mFormatID = kAudioFormatLinearPCM;
        out.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
        out.mSampleRate = in.mSampleRate;
        out.mChannelsPerFrame = in.mChannelsPerFrame;
        out.mBitsPerChannel = 16;
        out.mBytesPerFrame = 2 * in.mChannelsPerFrame;
        out.mFramesPerPacket = 1;
        out.mBytesPerPacket = out.mBytesPerFrame;
        auto create = [&]() -> AudioConverterRef {
            AudioConverterRef created = nullptr;
            if (AudioConverterNew(&in, &out, &created) != noErr || !created)
                return nullptr;
            AudioConverterSetProperty(created, kAudioConverterDecompressionMagicCookie,
                static_cast<UInt32>(cookie.size()), cookie.data());
            return created;
        };
        converter = create();
        if (!converter)
            return false;
        if (config.measure_raw_frames)
            probe = create();
        output_format = out;
        frames_per_packet = in.mFramesPerPacket ? in.mFramesPerPacket : 1024;
        current_asc = asc;
        return true;
    }

    void close() {
        if (converter) {
            AudioConverterDispose(converter);
            converter = nullptr;
        }
        if (probe) {
            AudioConverterDispose(probe);
            probe = nullptr;
        }
        current_asc.clear();
    }

    AacConfig config;
    AscInfo info;
    AudioConverterRef converter = nullptr;
    AudioConverterRef probe = nullptr;
    std::vector<int16_t> probe_pcm;
    AudioStreamBasicDescription output_format{};
    UInt32 frames_per_packet = 1024;
    std::vector<uint8_t> current_asc;
    std::span<const uint8_t> input;
    AudioStreamPacketDescription packet{};
    uint32_t frames = 0;
};

}

std::unique_ptr<AacDecoder> AacDecoder::create(const AacConfig &config) {
    return std::make_unique<ToolboxAac>(config);
}

}
