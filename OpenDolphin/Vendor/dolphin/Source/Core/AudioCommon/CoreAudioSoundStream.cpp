// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioCommon/CoreAudioSoundStream.h"

#ifdef IPHONEOS
#include <algorithm>

#include "AudioCommon/CoreAudioSession.h"
#include "AudioCommon/Mixer.h"
#include "Common/Logging/Log.h"

namespace
{
constexpr int UNITY_GAIN = 1 << 15;
constexpr UInt32 CHANNELS = 2;

bool Check(OSStatus status, const char* what)
{
  if (status == noErr)
    return true;
  ERROR_LOG_FMT(AUDIO, "RemoteIO: {} failed ({})", what, static_cast<int>(status));
  return false;
}
}

OSStatus CoreAudioSound::Render(void* context, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                                UInt32, UInt32, AudioBufferList* buffers)
{
  auto* const stream = static_cast<CoreAudioSound*>(context);
  const int gain = stream->m_gain.load(std::memory_order_relaxed);
  for (UInt32 b = 0; b < buffers->mNumberBuffers; ++b)
  {
    AudioBuffer& buffer = buffers->mBuffers[b];
    auto* const samples = static_cast<s16*>(buffer.mData);
    const u32 frames = buffer.mDataByteSize / (CHANNELS * sizeof(s16));
    stream->m_mixer->Mix(samples, frames);
    if (gain == UNITY_GAIN)
      continue;
    for (u32 i = 0; i < frames * CHANNELS; ++i)
      samples[i] = static_cast<s16>((static_cast<int>(samples[i]) * gain) >> 15);
  }
  return noErr;
}

CoreAudioSound::~CoreAudioSound()
{
  CoreAudioSession::Unobserve(m_session);
  std::lock_guard guard(m_lock);
  DestroyUnit();
}

void CoreAudioSound::DestroyUnit()
{
  if (!m_unit)
    return;
  AudioOutputUnitStop(m_unit);
  AudioUnitUninitialize(m_unit);
  AudioComponentInstanceDispose(m_unit);
  m_unit = nullptr;
}

bool CoreAudioSound::CreateUnit()
{
  const AudioComponentDescription description{
      .componentType = kAudioUnitType_Output,
      .componentSubType = kAudioUnitSubType_RemoteIO,
      .componentManufacturer = kAudioUnitManufacturer_Apple,
  };
  AudioComponent component = AudioComponentFindNext(nullptr, &description);
  if (!component || !Check(AudioComponentInstanceNew(component, &m_unit), "open"))
  {
    m_unit = nullptr;
    return false;
  }

  const AudioStreamBasicDescription format{
      .mSampleRate = static_cast<Float64>(m_mixer->GetSampleRate()),
      .mFormatID = kAudioFormatLinearPCM,
      .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
      .mBytesPerPacket = CHANNELS * sizeof(s16),
      .mFramesPerPacket = 1,
      .mBytesPerFrame = CHANNELS * sizeof(s16),
      .mChannelsPerFrame = CHANNELS,
      .mBitsPerChannel = 16,
  };
  const AURenderCallbackStruct render{.inputProc = Render, .inputProcRefCon = this};
  return Check(AudioUnitSetProperty(m_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input,
                                    0, &format, sizeof(format)),
               "stream format") &&
         Check(AudioUnitSetProperty(m_unit, kAudioUnitProperty_SetRenderCallback,
                                    kAudioUnitScope_Input, 0, &render, sizeof(render)),
               "render callback") &&
         Check(AudioUnitInitialize(m_unit), "initialize");
}

bool CoreAudioSound::Init()
{
  {
    std::lock_guard guard(m_lock);
    if (!CreateUnit())
      return false;
  }
  m_session = CoreAudioSession::Observe([this](CoreAudioSession::Event event) {
    std::lock_guard guard(m_lock);
    if (event == CoreAudioSession::Event::Reset)
    {
      DestroyUnit();
      if (!CreateUnit())
        return;
    }
    else if (m_unit)
    {
      AudioOutputUnitStop(m_unit);
    }
    if (m_running && m_unit)
      Check(AudioOutputUnitStart(m_unit), "restart");
  });
  return true;
}

bool CoreAudioSound::SetRunning(bool running)
{
  std::lock_guard guard(m_lock);
  m_running = running;
  if (!m_unit)
    return false;
  if (running)
    return Check(AudioOutputUnitStart(m_unit), "start");
  AudioOutputUnitStop(m_unit);
  return true;
}

void CoreAudioSound::SetVolume(int volume)
{
  m_gain.store(std::clamp(volume, 0, 100) * UNITY_GAIN / 100, std::memory_order_relaxed);
}
#endif
