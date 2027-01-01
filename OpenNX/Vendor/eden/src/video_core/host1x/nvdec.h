// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
#include <variant>

#include "common/common_types.h"
#include "video_core/cdma_pusher.h"
#include "video_core/host1x/codecs/decoder.h"
#include "video_core/host1x/codecs/h264.h"
#include "video_core/host1x/codecs/vp8.h"
#include "video_core/host1x/codecs/vp9.h"

namespace Tegra {

namespace Host1x {
class Host1x;
class FrameQueue;

class Nvdec final : public CDmaPusher {
public:
    explicit Nvdec(Host1x& host1x, s32 id, u32 syncpt);
    ~Nvdec();

    /// Writes the method into the state, Invoke Execute() if encountered
    void ProcessMethod(u32 method, u32 arg) override;

    u32 GetSyncpoint() const {
        return syncpoint;
    }

protected:
    void IncrementSyncpoint(u32 syncpoint_id) override;

private:
    /// Create the decoder when the codec id is set
    void CreateDecoder(NvdecCommon::VideoCodec codec);

    void Execute();

    void QueueWork(std::function<void()>&& work);
    void WorkerThread(std::stop_token stop_token);

    NvdecCommon::NvdecRegisters regs{};
    std::variant<
        Decoders::H264,
        Decoders::VP8,
        Decoders::VP9,
        std::monostate
    > decoder = std::monostate{};
    s32 id;
    u32 syncpoint;

    std::mutex work_mutex;
    std::condition_variable_any work_cv;
    std::deque<std::function<void()>> work_queue;
    std::jthread worker;
};

} // namespace Host1x

} // namespace Tegra
