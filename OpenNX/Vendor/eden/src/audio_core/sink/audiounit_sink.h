// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "audio_core/sink/sink.h"

namespace AudioCore::Sink {
class SinkStream;

class AudioUnitSink final : public Sink {
public:
    explicit AudioUnitSink(std::string_view device_id);
    ~AudioUnitSink() override;

    SinkStream* AcquireSinkStream(Host& system, u32 system_channels, const std::string& name,
                                  StreamType type) override;
    void CloseStream(SinkStream* stream) override;
    void CloseStreams() override;
    f32 GetDeviceVolume() const override;
    void SetDeviceVolume(f32 volume) override;
    void SetSystemVolume(f32 volume) override;

private:
    std::vector<SinkStreamPtr> sink_streams;
};

}
