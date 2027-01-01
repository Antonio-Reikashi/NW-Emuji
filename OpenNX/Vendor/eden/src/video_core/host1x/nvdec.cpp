// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <type_traits>
#include <variant>
#include "common/assert.h"

#include "common/polyfill_thread.h"
#include "common/settings.h"
#include "common/thread.h"
#include "video_core/host1x/codecs/h264.h"
#include "video_core/host1x/codecs/vp8.h"
#include "video_core/host1x/codecs/vp9.h"
#include "video_core/host1x/host1x.h"
#include "video_core/host1x/nvdec.h"

namespace Tegra::Host1x {

#define NVDEC_REG_INDEX(field_name)                                                                \
    (offsetof(NvdecCommon::NvdecRegisters, field_name) / sizeof(u64))

Nvdec::Nvdec(Host1x& host1x_, s32 id_, u32 syncpt)
    : CDmaPusher{host1x_, id_, "NvdecCommands"}
    , id{id_}
    , syncpoint{syncpt}
{
    LOG_INFO(HW_GPU, "Created nvdec {}", id);
    host1x.frame_queue.Open(id);
    worker = std::jthread([this](std::stop_token stop_token) { WorkerThread(stop_token); });
}

Nvdec::~Nvdec() {
    LOG_INFO(HW_GPU, "Destroying nvdec {}", id);
    worker.request_stop();
    if (worker.joinable()) {
        worker.join();
    }
    host1x.frame_queue.Close(id);
}

void Nvdec::QueueWork(std::function<void()>&& work) {
    {
        std::scoped_lock lock{work_mutex};
        work_queue.push_back(std::move(work));
    }
    work_cv.notify_one();
}

void Nvdec::WorkerThread(std::stop_token stop_token) {
    Common::SetCurrentThreadName("NvdecDecode");
    while (true) {
        std::function<void()> work;
        {
            std::unique_lock lock{work_mutex};
            work_cv.wait(lock, stop_token, [this] { return !work_queue.empty(); });
            if (work_queue.empty()) {
                return;
            }
            work = std::move(work_queue.front());
            work_queue.pop_front();
        }
        work();
    }
}

void Nvdec::IncrementSyncpoint(u32 syncpoint_id) {
    QueueWork([this, syncpoint_id] { CDmaPusher::IncrementSyncpoint(syncpoint_id); });
}

void Nvdec::ProcessMethod(u32 method, u32 argument) {
    regs.reg_array[method] = argument;

    switch (method) {
    case NVDEC_REG_INDEX(set_codec_id):
        CreateDecoder(static_cast<NvdecCommon::VideoCodec>(argument));
        break;
    case NVDEC_REG_INDEX(execute): {
        Execute();
    } break;
    }
}

void Nvdec::CreateDecoder(NvdecCommon::VideoCodec codec) {
    if (std::holds_alternative<std::monostate>(decoder)) {
        LOG_WARNING(HW_GPU, "Creating decoder {} for id {}", codec, id);
        switch (codec) {
        case NvdecCommon::VideoCodec::H264:
            decoder.emplace<Decoders::H264>(host1x, regs, id);
            break;
        case NvdecCommon::VideoCodec::VP8:
            decoder.emplace<Decoders::VP8>(host1x, regs, id);
            break;
        case NvdecCommon::VideoCodec::VP9:
            decoder.emplace<Decoders::VP9>(host1x, regs, id);
            break;
        default:
            break;
        }
        LOG_INFO(HW_GPU, "Created decoder {} for id {}", codec, id);
    }
}

void Nvdec::Execute() {
    if (Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Off) [[unlikely]] {
        // Signalling syncpts too fast can cause games to get stuck as they don't expect a <1ms
        // execution time. Sleep for half of a 60 fps frame just in case.
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        return;
    }
    std::visit(
        [this](auto& codec) {
            if constexpr (std::is_base_of_v<Decoder, std::decay_t<decltype(codec)>>) {
                if (auto frame = codec.Prepare()) {
                    QueueWork([&codec, prepared = std::move(*frame)]() mutable {
                        codec.Decode(std::move(prepared));
                    });
                }
            } else {
                LOG_ERROR(HW_GPU, "Unrecognized codec executed?");
            }
        },
        decoder);
}

} // namespace Tegra::Host1x
