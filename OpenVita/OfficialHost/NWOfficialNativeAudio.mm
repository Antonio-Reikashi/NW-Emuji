// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdlib>
#include "NWOfficialVitaInternal.h"
#include "NWOfficialAudioRing.h"
#include "NWOfficialRuntimeHooks.h"
#include <string>
#include <audio/state.h>
#include <util/guest_speed.h>
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#include <os/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>
#ifndef NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
#define NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE 0
#endif
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE != 0 && NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE != 1
#error NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE must be zero or one
#endif
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
#include "NWOfficialAudioProgress.h"
#endif

namespace nwvita::official {
AudioDiagnostics audio_diagnostics;
namespace {
constexpr int min_queue_frames = 1024;
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
bool audio_poll_override() {
    static const bool poll = std::getenv("NWVITA_LIGHT_AUDIO_POLL") != nullptr;
    return poll;
}
#endif
struct NativePort final : AudioOutPort {
    AudioQueueRef queue = nullptr;
    int channels;
    int queue_frames;
    size_t pace_samples;
    PCM16Ring pcm;
    std::mutex producer_mutex;
    std::atomic<float> left_gain{1}, right_gain{1};
    std::atomic<bool> paused{false};
    std::atomic<uint64_t> underrun_samples{0};
    std::atomic<uint64_t> queued_samples{0};
    std::atomic<bool> fed{false};
    std::atomic<bool> discard{false};
    std::atomic<int64_t> fast_until{0};
    bool was_fast = false;
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
    NativeAudioProgress progress;
#endif
    NativePort(int channels, int frames, int queue_frames)
        : channels(channels), queue_frames(queue_frames),
          pace_samples(static_cast<size_t>(std::max(2 * queue_frames, frames)) * channels),
          pcm(static_cast<size_t>(std::max({frames * 8, 4096, 4 * queue_frames})) * channels) {}
    ~NativePort() override {
        stopping.store(true, std::memory_order_release);
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
        progress.notify();
#endif
        if (queue) {
            AudioQueueStop(queue, true);
            AudioQueueDispose(queue, true);
        }
    }
};
constexpr size_t fade_frames = 256;
void fade(int16_t *samples, size_t count, int channels, bool rise) {
    const size_t frames = std::min(count / channels, fade_frames);
    for (size_t frame = 0; frame < frames; ++frame)
        for (int channel = 0; channel < channels; ++channel) {
            int16_t &sample = samples[frame * channels + channel];
            sample = static_cast<int16_t>(sample * static_cast<int>(rise ? frame : frames - frame) / static_cast<int>(frames));
        }
    if (!rise) std::fill(samples + frames * channels, samples + count, 0);
}
void render_audio(void *context, AudioQueueRef queue, AudioQueueBufferRef buffer) {
    auto &port = *static_cast<NativePort *>(context);
    if (port.stopping.load(std::memory_order_acquire)) return;
    if (port.discard.exchange(false, std::memory_order_acq_rel)) port.pcm.drop_unread();
    port.queued_samples.fetch_sub(reinterpret_cast<uintptr_t>(buffer->mUserData), std::memory_order_relaxed);
    auto *samples = static_cast<int16_t *>(buffer->mAudioData);
    const size_t count = buffer->mAudioDataBytesCapacity / sizeof(int16_t);
    size_t received = 0;
    if (!port.paused.load(std::memory_order_acquire)) received = port.pcm.read(samples, count);
    std::fill(samples + received, samples + count, 0);
    const bool fast = port.fast_until.load(std::memory_order_relaxed) != 0;
    if (fast) {
        if (received) fade(samples, received, port.channels, false);
        port.pcm.drop_unread();
        port.was_fast = true;
    } else if (port.was_fast && received) {
        fade(samples, received, port.channels, true);
        port.was_fast = false;
    }
    if (!fast && !port.was_fast && !port.paused.load(std::memory_order_relaxed) && received < count && port.fed.load(std::memory_order_relaxed)) {
        port.underrun_samples.fetch_add(count - received, std::memory_order_relaxed);
        audio_diagnostics.underrun_frames.fetch_add((count - received) / port.channels, std::memory_order_relaxed);
    }
    const float left = port.left_gain.load(std::memory_order_relaxed);
    const float right = port.right_gain.load(std::memory_order_relaxed);
    for (size_t index = 0; index < received; ++index) {
        const float gain = port.channels == 2 && index % 2 ? right : left;
        samples[index] = static_cast<int16_t>(std::clamp(samples[index] * gain, -32768.f, 32767.f));
    }
    buffer->mAudioDataByteSize = buffer->mAudioDataBytesCapacity;
    buffer->mUserData = reinterpret_cast<void *>(received);
    port.queued_samples.fetch_add(received, std::memory_order_relaxed);
    AudioQueueEnqueueBuffer(queue, buffer, 0, nullptr);
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
    port.progress.notify();
#endif
}
bool keep_fast_time(NativePort &port, bool add) {
    if (guest_speed.load(std::memory_order_relaxed) == 1) {
        port.fast_until.store(0, std::memory_order_relaxed);
        return false;
    }
    const int64_t length = static_cast<int64_t>(port.len_microseconds) * 1000;
    int64_t until = port.fast_until.load(std::memory_order_relaxed);
    const int64_t now = guest_clock_ns();
    if (!until || now - until > 8 * length) until = now;
    port.fast_until.store(until + (add ? length : 0), std::memory_order_relaxed);
    while (!port.stopping && guest_speed.load(std::memory_order_relaxed) != 1) {
        const int64_t left = until - guest_clock_ns();
        if (left <= 0) break;
        const int64_t host = left / guest_speed.load(std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::nanoseconds(std::clamp<int64_t>(host, 1, 4'000'000)));
    }
    return true;
}
class NativeAudioAdapter final : public AudioAdapter {
    std::mutex ports_mutex;
    std::vector<std::weak_ptr<NativePort>> ports;
    bool paused = false;
public:
    explicit NativeAudioAdapter(AudioState &state) : AudioAdapter(state) {}
    bool init() override {
        NSError *error = nil;
        AVAudioSession *session = AVAudioSession.sharedInstance;
        if (![session setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&error]) {
            audio_diagnostics.fail(static_cast<int32_t>(error.code));
            return false;
        }
        const bool active = [session setActive:YES error:&error];
        audio_diagnostics.session_active.store(active ? 1 : 0, std::memory_order_relaxed);
        if (!active) audio_diagnostics.fail(static_cast<int32_t>(error.code));
        return active;
    }
    static int session_queue_frames(int frequency, int frames) {
        AVAudioSession *session = AVAudioSession.sharedInstance;
        NSError *error = nil;
        const bool active = [session setActive:YES error:&error];
        audio_diagnostics.session_active.store(active ? 1 : 0, std::memory_order_relaxed);
        audio_diagnostics.session_playback.store([session.category isEqualToString:AVAudioSessionCategoryPlayback] ? 1 : 0,
                                                 std::memory_order_relaxed);
        if (!active) {
            audio_diagnostics.fail(static_cast<int32_t>(error.code));
            os_log_error(OS_LOG_DEFAULT, "Native Vita audio session activation failed: %ld", static_cast<long>(error.code));
        }
        const int hardware = static_cast<int>(std::ceil(session.IOBufferDuration * frequency));
        return std::max({frames, min_queue_frames, hardware});
    }
    AudioOutPortPtr open_port(int channels, int frequency, int frames) override {
        const int queue_frames = session_queue_frames(frequency, frames);
        audio_diagnostics.queue_frames.store(queue_frames, std::memory_order_relaxed);
        auto port = std::make_shared<NativePort>(channels, frames, queue_frames);
        port->len_bytes = frames * channels * sizeof(int16_t);
        port->len_microseconds = static_cast<uint64_t>(frames) * 1000000 / frequency;
        AudioStreamBasicDescription description{};
        description.mSampleRate = frequency;
        description.mFormatID = kAudioFormatLinearPCM;
        description.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
        description.mFramesPerPacket = 1;
        description.mChannelsPerFrame = channels;
        description.mBitsPerChannel = 16;
        description.mBytesPerFrame = description.mBytesPerPacket = channels * sizeof(int16_t);
        OSStatus status = AudioQueueNewOutput(&description, render_audio, port.get(), nullptr, nullptr, 0, &port->queue);
        if (status != noErr) {
            audio_diagnostics.fail(status);
            os_log_error(OS_LOG_DEFAULT, "Native Vita AudioQueue output creation failed: %d", static_cast<int>(status));
            return nullptr;
        }
        const UInt32 queue_bytes = static_cast<UInt32>(queue_frames * channels * sizeof(int16_t));
        for (int index = 0; index < 3; ++index) {
            AudioQueueBufferRef buffer = nullptr;
            status = AudioQueueAllocateBuffer(port->queue, queue_bytes, &buffer);
            if (status != noErr) {
                audio_diagnostics.fail(status);
                os_log_error(OS_LOG_DEFAULT, "Native Vita AudioQueue buffer allocation failed: %d", static_cast<int>(status));
                return nullptr;
            }
            std::memset(buffer->mAudioData, 0, queue_bytes);
            buffer->mUserData = nullptr;
            buffer->mAudioDataByteSize = queue_bytes;
            status = AudioQueueEnqueueBuffer(port->queue, buffer, 0, nullptr);
            if (status != noErr) {
                audio_diagnostics.fail(status);
                os_log_error(OS_LOG_DEFAULT, "Native Vita AudioQueue could not queue its initial buffer: %d", static_cast<int>(status));
                return nullptr;
            }
        }
        const std::lock_guard lock(ports_mutex);
        port->paused = paused;
        if (!paused && (status = AudioQueueStart(port->queue, nullptr)) != noErr) {
            audio_diagnostics.fail(status);
            os_log_error(OS_LOG_DEFAULT, "Native Vita AudioQueue start failed: %d", static_cast<int>(status));
            return nullptr;
        }
        ports.emplace_back(port);
        return port;
    }
    void audio_output(AudioOutPort &base, const void *buffer) override {
        auto &port = static_cast<NativePort &>(base);
        const std::lock_guard producer_lock(port.producer_mutex);
        if (!port.queue || port.stopping) return;
        if (keep_fast_time(port, buffer != nullptr)) return;
        if (!buffer) {
            while ((port.pcm.available() || port.queued_samples.load(std::memory_order_relaxed)) && !port.stopping) {
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
                if (audio_poll_override() || port.progress.wait() == audio_progress::WaitResult::failed)
#endif
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return;
        }
        const auto *samples = static_cast<const int16_t *>(buffer);
        const size_t total = port.len_bytes / sizeof(int16_t);
        while (port.pcm.available() >= port.pace_samples && !port.stopping && !port.paused.load(std::memory_order_relaxed)) {
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
            if (audio_poll_override() || port.progress.wait() == audio_progress::WaitResult::failed)
#endif
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        size_t written = 0;
        while (written < total && !port.stopping) {
            written += port.pcm.write(samples + written, total - written);
            if (written < total) {
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
                if (audio_poll_override() || port.progress.wait() == audio_progress::WaitResult::failed)
#endif
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        port.fed.store(true, std::memory_order_relaxed);
    }
    void set_volume(AudioOutPort &base, float volume) override {
        auto &port = static_cast<NativePort &>(base);
        const float mean = (base.left_channel_volume + base.right_channel_volume) / 65536.f;
        const float global = mean > 0.f ? volume / mean : 0.f;
        port.left_gain = global * base.left_channel_volume / 32768.f;
        port.right_gain = global * base.right_channel_volume / 32768.f;
    }
    void switch_state(bool pause) override {
        if (!pause) {
            NSError *error = nil;
            const bool active = [AVAudioSession.sharedInstance setActive:YES error:&error];
            audio_diagnostics.session_active.store(active ? 1 : 0, std::memory_order_relaxed);
            if (!active) {
                audio_diagnostics.fail(static_cast<int32_t>(error.code));
                os_log_error(OS_LOG_DEFAULT, "Native Vita audio session reactivation failed: %ld", static_cast<long>(error.code));
            }
        }
        const std::lock_guard lock(ports_mutex);
        paused = pause;
        for (auto iterator = ports.begin(); iterator != ports.end();) {
            if (auto port = iterator->lock()) {
                port->paused = pause;
                if (port->queue && !port->stopping) {
                    if (pause) AudioQueuePause(port->queue);
                    else if (const OSStatus status = AudioQueueStart(port->queue, nullptr); status != noErr) audio_diagnostics.fail(status);
                }
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
                port->progress.notify();
#endif
                ++iterator;
            } else iterator = ports.erase(iterator);
        }
    }
    int get_rest_sample(AudioOutPort &base) override {
        auto &port = static_cast<NativePort &>(base);
        if (const int64_t until = port.fast_until.load(std::memory_order_relaxed)) {
            const int64_t left = std::max<int64_t>(until - guest_clock_ns(), 0);
            const int64_t length = std::max<int64_t>(static_cast<int64_t>(port.len_microseconds) * 1000, 1);
            return static_cast<int>(left * (port.len_bytes / (port.channels * sizeof(int16_t))) / length);
        }
        return static_cast<int>((port.pcm.available() + port.queued_samples.load(std::memory_order_relaxed)) / port.channels);
    }
    void wake_all_ports() override {
        const std::lock_guard lock(ports_mutex);
        for (const auto &weak : ports) if (auto port = weak.lock()) {
            port->stopping = true;
#if NWVITA_OPT_AUDIO_EVENT_BACKPRESSURE
            port->progress.notify();
#endif
        }
    }
};
}
void discard_queued_audio(AudioOutPort &port) {
    if (auto *native = dynamic_cast<NativePort *>(&port)) native->discard.store(true, std::memory_order_release);
}
std::unique_ptr<AudioAdapter> make_native_audio_adapter(AudioState &state) {
    return std::make_unique<NativeAudioAdapter>(state);
}
}
