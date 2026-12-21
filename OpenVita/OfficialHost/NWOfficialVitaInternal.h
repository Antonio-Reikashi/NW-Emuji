// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#include "NWOfficialEnergy.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
namespace renderer { class FrameHost; }
class AudioAdapter;
struct AudioState;
struct AudioOutPort;
namespace nwvita::official {
EnergyCounters energy_counters(NWOfficialVita *);
bool attach_frame_host(NWOfficialVita *, renderer::FrameHost *);
using CaptureDispatch = std::function<bool(NWOfficialCaptureCallback, void *)>;
bool set_capture_dispatch(NWOfficialVita *, CaptureDispatch);
struct AudioDiagnostics {
    std::atomic<uint64_t> underrun_frames{0};
    std::atomic<uint32_t> failures{0};
    std::atomic<int32_t> last_status{0};
    std::atomic<int32_t> queue_frames{0};
    std::atomic<int32_t> session_active{-1};
    std::atomic<int32_t> session_playback{-1};
    void fail(int32_t status) {
        last_status.store(status, std::memory_order_relaxed);
        failures.fetch_add(1, std::memory_order_relaxed);
    }
};
extern AudioDiagnostics audio_diagnostics;
std::unique_ptr<AudioAdapter> make_native_audio_adapter(AudioState &);
void discard_queued_audio(AudioOutPort &port);
bool apple_main_thread();
bool native_motion_poll_allowed(NWOfficialVita *);
void dispatch_import_worker(std::function<void()>);
void dispatch_main_callback(std::function<void()>, bool synchronous);
bool apple_application_active();
std::function<void()> watch_import_background(std::function<void()> cancel);
struct TextEntryState {
    bool active = false;
    bool dialog = false;
    bool multiline = false;
    uint32_t max_length = 0;
    std::u16string text;
};
bool text_entry_state(NWOfficialVita *, TextEntryState &);
bool text_entry_replace(NWOfficialVita *, const std::u16string &text);
bool text_entry_submit(NWOfficialVita *);
}
