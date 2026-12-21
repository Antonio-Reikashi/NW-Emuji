// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>

#include "common/assert.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "video_core/host1x/codecs/decoder.h"
#include "video_core/host1x/host1x.h"
#include "video_core/memory_manager.h"

namespace Tegra {

Decoder::Decoder(Host1x::Host1x& host1x_, s32 id_, const Host1x::NvdecCommon::NvdecRegisters& regs_)
    : host1x(host1x_)
    , regs{regs_}
    , id{id_}
{}

Decoder::~Decoder() = default;

void Decoder::SetFrameDimensions(s32 width, s32 height) {
    if (width <= 0 || height <= 0) {
        frame_dimensions.reset();
        return;
    }
    frame_dimensions = FFmpeg::FrameDimensions{width, height};
}

std::optional<Decoder::PreparedFrame> Decoder::Prepare() {
    if (!initialized) {
        return std::nullopt;
    }

    const auto packet_data = ComposeFrame();
    PreparedFrame frame{
        .packet{packet_data.begin(), packet_data.end()},
        .offsets{},
        .dimensions = GetFrameDimensions(),
    };
    frame.offsets.hidden = vp9_hidden_frame;
    frame.offsets.interlaced = IsInterlaced();
    if (frame.offsets.interlaced) {
        std::tie(frame.offsets.luma, frame.offsets.luma_bottom, std::ignore, std::ignore) =
            GetInterlacedOffsets();
    } else {
        std::tie(frame.offsets.luma, std::ignore) = GetProgressiveOffsets();
    }
    return frame;
}

void Decoder::Decode(PreparedFrame&& prepared) {
    const auto start = std::chrono::steady_clock::now();
    SCOPE_EXIT {
        host1x.frame_queue.NoteDecode(
            id, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                    .count());
    };
    // Send assembled bitstream to decoder.
    if (!decode_api.SendPacket(prepared.packet, prepared.offsets, prepared.dimensions)) {
        return;
    }

    auto push = [&](u64 luma, std::shared_ptr<FFmpeg::Frame> frame) {
        if (UsingDecodeOrder()) {
            host1x.frame_queue.PushDecodeOrder(id, luma, std::move(frame));
        } else {
            host1x.frame_queue.PushPresentOrder(id, luma, std::move(frame));
        }
    };

    while (auto result = decode_api.ReceiveFrame()) {
        auto& [frame, frame_offsets] = *result;
        if (!frame) {
            continue;
        }
        if (frame_offsets.interlaced) {
            auto frame_copy = frame;
            push(frame_offsets.luma, std::move(frame));
            push(frame_offsets.luma_bottom, std::move(frame_copy));
        } else {
            push(frame_offsets.luma, std::move(frame));
        }
    }
}

} // namespace Tegra
