// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <span>

#include <AudioToolbox/AudioToolbox.h>

#include "audio_core/common/common.h"
#include "audio_core/host.h"
#include "audio_core/sink/audiounit_sink.h"
#include "audio_core/sink/sink_stream.h"
#include "common/logging.h"

namespace AudioCore::Sink {

namespace {

class AudioUnitSinkStream final : public SinkStream {
public:
    AudioUnitSinkStream(u32 device_channels_, u32 system_channels_, StreamType type_, Host& system_)
        : SinkStream{system_, type_} {
        system_channels = system_channels_;
        device_channels = device_channels_;
        if (type == StreamType::In) {
            return;
        }

        AudioComponentDescription description{};
        description.componentType = kAudioUnitType_Output;
        description.componentSubType = kAudioUnitSubType_RemoteIO;
        description.componentManufacturer = kAudioUnitManufacturer_Apple;
        AudioComponent component = AudioComponentFindNext(nullptr, &description);
        if (component == nullptr || AudioComponentInstanceNew(component, &unit) != noErr) {
            LOG_CRITICAL(Audio_Sink, "No output unit available");
            unit = nullptr;
            return;
        }

        AudioStreamBasicDescription format{};
        format.mSampleRate = TargetSampleRate;
        format.mFormatID = kAudioFormatLinearPCM;
        format.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
        format.mChannelsPerFrame = device_channels;
        format.mBitsPerChannel = 16;
        format.mBytesPerFrame = 2 * device_channels;
        format.mFramesPerPacket = 1;
        format.mBytesPerPacket = format.mBytesPerFrame;

        AURenderCallbackStruct callback{&AudioUnitSinkStream::Render, this};
        if (AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0,
                                 &format, sizeof(format)) != noErr ||
            AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback,
                                 kAudioUnitScope_Input, 0, &callback, sizeof(callback)) != noErr ||
            AudioUnitInitialize(unit) != noErr) {
            LOG_CRITICAL(Audio_Sink, "Cannot configure the output unit");
            AudioComponentInstanceDispose(unit);
            unit = nullptr;
            return;
        }
        LOG_WARNING(Service_Audio, "Output unit opened: {} Hz, {} channels (system channels {})",
                    TargetSampleRate, device_channels, system_channels);
    }

    ~AudioUnitSinkStream() override {
        Finalize();
    }

    void Finalize() override {
        if (unit == nullptr) {
            return;
        }
        Stop();
        AudioUnitUninitialize(unit);
        AudioComponentInstanceDispose(unit);
        unit = nullptr;
    }

    void Start(bool resume = false) override {
        if (unit == nullptr || !paused) {
            return;
        }
        paused = false;
        const OSStatus status = AudioOutputUnitStart(unit);
        if (status != noErr) {
            LOG_ERROR(Audio_Sink, "The output unit did not start ({})", static_cast<int>(status));
        } else {
            LOG_WARNING(Audio_Sink, "Output unit started");
        }
    }

    void Stop() override {
        if (unit == nullptr || paused) {
            return;
        }
        SignalPause();
        AudioOutputUnitStop(unit);
    }

private:
    static OSStatus Render(void* user, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32,
                           UInt32 frames, AudioBufferList* buffers) {
        auto* self = static_cast<AudioUnitSinkStream*>(user);
        if (buffers == nullptr || buffers->mNumberBuffers == 0) {
            return noErr;
        }
        AudioBuffer& buffer = buffers->mBuffers[0];
        const std::size_t channels = self->GetDeviceChannels();
        const std::size_t samples = std::size_t(frames) * channels;
        if (buffer.mData == nullptr || buffer.mDataByteSize < samples * sizeof(s16)) {
            return noErr;
        }
        self->ProcessAudioOutAndRender(std::span<s16>{static_cast<s16*>(buffer.mData), samples},
                                       frames);
        return noErr;
    }

    AudioUnit unit{};
};

}

AudioUnitSink::AudioUnitSink(std::string_view) {
    device_channels = 2;
}

AudioUnitSink::~AudioUnitSink() = default;

SinkStream* AudioUnitSink::AcquireSinkStream(Host& system, u32 system_channels_, const std::string&,
                                             StreamType type) {
    system_channels = system_channels_;
    SinkStreamPtr& stream = sink_streams.emplace_back(
        std::make_unique<AudioUnitSinkStream>(device_channels, system_channels, type, system));
    stream->SetDeviceVolume(device_volume);
    return stream.get();
}

void AudioUnitSink::CloseStream(SinkStream* stream) {
    for (std::size_t i = 0; i < sink_streams.size(); ++i) {
        if (sink_streams[i].get() == stream) {
            sink_streams.erase(sink_streams.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
}

void AudioUnitSink::CloseStreams() {
    sink_streams.clear();
}

f32 AudioUnitSink::GetDeviceVolume() const {
    return device_volume;
}

void AudioUnitSink::SetDeviceVolume(f32 volume) {
    device_volume = volume;
    for (auto& stream : sink_streams) {
        stream->SetDeviceVolume(volume);
    }
}

void AudioUnitSink::SetSystemVolume(f32 volume) {
    for (auto& stream : sink_streams) {
        stream->SetSystemVolume(volume);
    }
}

}
