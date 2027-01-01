/*
 * Xbox 360 engine: audio output through an Audio Unit.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#include "x360_core/audio_output.h"

#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

#include "xenia/apu/apu_flags.h"
#include "xenia/apu/conversion.h"
#include "xenia/base/logging.h"
#include "xenia/base/threading.h"

namespace x360core {

using xe::X_RESULT;
using xe::X_STATUS;

AudioControls& audio_controls() {
  static AudioControls controls;
  return controls;
}

namespace {

class UnitAudioDriver;
std::mutex drivers_mutex;
std::vector<UnitAudioDriver*> drivers;

class UnitAudioDriver final : public xe::apu::AudioDriver {
 public:
  UnitAudioDriver(xe::threading::Semaphore* semaphore, uint32_t frequency,
                  uint32_t channels, bool need_format_conversion)
      : semaphore_(semaphore),
        frequency_(frequency),
        channels_(channels),
        convert_(need_format_conversion) {
    channel_samples_ = channels_ == 6 ? 256 : 768;
  }
  ~UnitAudioDriver() override { Shutdown(); }

  bool Initialize() override {
    AudioComponentDescription desc = {};
    desc.componentType = kAudioUnitType_Output;
#if TARGET_OS_IPHONE
    desc.componentSubType = kAudioUnitSubType_RemoteIO;
#else
    desc.componentSubType = kAudioUnitSubType_DefaultOutput;
#endif
    desc.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioComponent component = AudioComponentFindNext(nullptr, &desc);
    if (!component || AudioComponentInstanceNew(component, &unit_) != noErr) {
      XELOGE("Audio: no output unit");
      unit_ = nullptr;
      return false;
    }
    AudioStreamBasicDescription format = {};
    format.mSampleRate = frequency_;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    format.mChannelsPerFrame = 2;
    format.mBitsPerChannel = 32;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = sizeof(float) * 2;
    format.mBytesPerPacket = format.mBytesPerFrame;
    AURenderCallbackStruct callback = {&UnitAudioDriver::Render, this};
    if (AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat,
                             kAudioUnitScope_Input, 0, &format,
                             sizeof(format)) != noErr ||
        AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback,
                             kAudioUnitScope_Input, 0, &callback,
                             sizeof(callback)) != noErr ||
        AudioUnitInitialize(unit_) != noErr) {
      XELOGE("Audio: output unit setup failed");
      AudioComponentInstanceDispose(unit_);
      unit_ = nullptr;
      return false;
    }
    std::lock_guard<std::mutex> lock(drivers_mutex);
    drivers.push_back(this);
    if (!cvars::pause_rest || !audio_controls().paused.load()) {
      Run(true);
    }
    return true;
  }

  void Run(bool on) {
    if (!on) {
      AudioOutputUnitStop(unit_);
    } else if (AudioOutputUnitStart(unit_) != noErr) {
      XELOGE("Audio: output unit did not start");
    }
  }

  void Shutdown() override {
    if (unit_) {
      {
        std::lock_guard<std::mutex> lock(drivers_mutex);
        std::erase(drivers, this);
      }
      AudioOutputUnitStop(unit_);
      AudioUnitUninitialize(unit_);
      AudioComponentInstanceDispose(unit_);
      unit_ = nullptr;
    }
  }

  void SubmitFrame(float* samples) override {
    if (audio_controls().fast.load(std::memory_order_relaxed)) {
      semaphore_->Release(1, nullptr);
      return;
    }
    uint32_t tail = tail_.load(std::memory_order_relaxed);
    if (tail - head_.load(std::memory_order_acquire) >= kSlots) {
      semaphore_->Release(1, nullptr);
      return;
    }
    float* out = slots_[tail % kSlots];
    if (convert_) {
      xe::apu::conversion::sequential_6_BE_to_interleaved_2_LE(
          out, samples, channel_samples_);
    } else if (channels_ == 2) {
      std::memcpy(out, samples, sizeof(float) * 2 * channel_samples_);
    } else {
      DownmixInterleaved6(out, samples, channel_samples_);
    }
    tail_.store(tail + 1, std::memory_order_release);
  }

  void SetVolume(float volume) override {
    volume_.store(volume, std::memory_order_relaxed);
  }

 private:
  static constexpr uint32_t kSlots = 64;
  static constexpr uint32_t kRefillSlots = 4;
  static constexpr uint32_t kMaxSamples = 768 * 2;

  static void DownmixInterleaved6(float* out, const float* in,
                                  uint32_t count) {
    const float side = 0.707106781f, lfe = 0.5f;
    for (uint32_t i = 0; i < count; ++i) {
      const float* s = in + i * 6;
      float c = s[2] * side, l = s[3] * lfe;
      out[i * 2 + 0] = s[0] + (c + (s[4] * side + l));
      out[i * 2 + 1] = s[1] + (c + (s[5] * side + l));
    }
  }

  static OSStatus Render(void* ref, AudioUnitRenderActionFlags* flags,
                         const AudioTimeStamp*, UInt32, UInt32 frame_count,
                         AudioBufferList* buffers) {
    auto* self = static_cast<UnitAudioDriver*>(ref);
    float* out = static_cast<float*>(buffers->mBuffers[0].mData);
    self->Fill(out, frame_count);
    return noErr;
  }

  void Fill(float* out, uint32_t frames) {
    const AudioControls& controls = audio_controls();
    if (controls.paused.load(std::memory_order_relaxed)) {
      std::memset(out, 0, sizeof(float) * 2 * frames);
      return;
    }
    const uint32_t master = std::min<uint32_t>(cvars::volume, 100);
    const float gain = controls.muted.load(std::memory_order_relaxed)
                           ? 0.0f
                           : volume_.load(std::memory_order_relaxed) *
                                 (float(master) / 100.0f);
    const uint32_t frame_samples = channel_samples_;
    const bool fast = controls.fast.load(std::memory_order_relaxed);
    if (!fast && was_fast_ && tail_.load(std::memory_order_acquire) -
                                      head_.load(std::memory_order_relaxed) <
                                  kRefillSlots) {
      std::memset(out, 0, sizeof(float) * 2 * frames);
      return;
    }
    float* const begin = out;
    const uint32_t total = frames;
    FillQueued(out, frames, gain, frame_samples);
    if (fast) {
      if (!was_fast_) {
        Fade(begin, total, false);
      } else {
        std::memset(begin, 0, sizeof(float) * 2 * total);
      }
      uint32_t head = head_.load(std::memory_order_relaxed);
      offset_ = 0;
      while (head != tail_.load(std::memory_order_acquire)) {
        head_.store(++head, std::memory_order_release);
        semaphore_->Release(1, nullptr);
      }
    } else if (was_fast_) {
      Fade(begin, total, true);
    }
    was_fast_ = fast;
  }

  static void Fade(float* out, uint32_t frames, bool rise) {
    const uint32_t ramp = std::min<uint32_t>(frames, 256);
    for (uint32_t i = 0; i < ramp; ++i) {
      const float level = float(rise ? i : ramp - i) / float(ramp);
      out[i * 2] *= level;
      out[i * 2 + 1] *= level;
    }
    if (!rise) {
      std::memset(out + ramp * 2, 0, sizeof(float) * 2 * (frames - ramp));
    }
  }

  void FillQueued(float* out, uint32_t frames, float gain,
                  uint32_t frame_samples) {
    while (frames) {
      uint32_t head = head_.load(std::memory_order_relaxed);
      if (head == tail_.load(std::memory_order_acquire)) {
        std::memset(out, 0, sizeof(float) * 2 * frames);
        return;
      }
      const float* in = slots_[head % kSlots] + offset_ * 2;
      uint32_t take = std::min(frames, frame_samples - offset_);
      for (uint32_t i = 0; i < take * 2; ++i) {
        out[i] = in[i] * gain;
      }
      out += take * 2;
      frames -= take;
      offset_ += take;
      if (offset_ == frame_samples) {
        offset_ = 0;
        head_.store(head + 1, std::memory_order_release);
        semaphore_->Release(1, nullptr);
      }
    }
  }

  xe::threading::Semaphore* semaphore_;
  uint32_t frequency_;
  uint32_t channels_;
  bool convert_;
  uint32_t channel_samples_;
  AudioUnit unit_ = nullptr;
  std::atomic<float> volume_{1.0f};
  std::atomic<uint32_t> head_{0};
  std::atomic<uint32_t> tail_{0};
  uint32_t offset_ = 0;
  bool was_fast_ = false;
  float slots_[kSlots][kMaxSamples];
};

}

void SetAudioPaused(bool paused) {
  std::lock_guard<std::mutex> lock(drivers_mutex);
  audio_controls().paused.store(paused);
  if (!cvars::pause_rest) {
    return;
  }
  for (UnitAudioDriver* driver : drivers) {
    driver->Run(!paused);
  }
}

UnitAudioSystem::UnitAudioSystem(xe::cpu::Processor* processor)
    : AudioSystem(processor) {}
UnitAudioSystem::~UnitAudioSystem() = default;

std::unique_ptr<xe::apu::AudioSystem> UnitAudioSystem::Create(
    xe::cpu::Processor* processor) {
  return std::make_unique<UnitAudioSystem>(processor);
}

xe::X_STATUS UnitAudioSystem::CreateDriver(size_t index,
                                       xe::threading::Semaphore* semaphore,
                                       xe::apu::AudioDriver** out_driver) {
  auto driver = std::make_unique<UnitAudioDriver>(
      semaphore, xe::apu::AudioDriver::kFrameFrequencyDefault,
      xe::apu::AudioDriver::kFrameChannelsDefault, true);
  if (!driver->Initialize()) {
    return X_STATUS_UNSUCCESSFUL;
  }
  *out_driver = driver.release();
  return X_STATUS_SUCCESS;
}

xe::apu::AudioDriver* UnitAudioSystem::CreateDriver(
    xe::threading::Semaphore* semaphore, uint32_t frequency, uint32_t channels,
    bool need_format_conversion) {
  return new UnitAudioDriver(semaphore, frequency, channels,
                             need_format_conversion);
}

}
