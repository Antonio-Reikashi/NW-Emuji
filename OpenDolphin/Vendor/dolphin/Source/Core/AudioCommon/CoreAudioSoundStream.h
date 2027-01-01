// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <mutex>

#ifdef IPHONEOS
#include <AudioUnit/AudioUnit.h>
#endif

#include "AudioCommon/SoundStream.h"

class CoreAudioSound final : public SoundStream
{
#ifdef IPHONEOS
public:
  ~CoreAudioSound() override;
  bool Init() override;
  bool SetRunning(bool running) override;
  void SetVolume(int volume) override;

  static bool IsValid() { return true; }

private:
  static OSStatus Render(void* context, AudioUnitRenderActionFlags* flags,
                         const AudioTimeStamp* time, UInt32 bus, UInt32 frame_count,
                         AudioBufferList* buffers);
  bool CreateUnit();
  void DestroyUnit();

  std::mutex m_lock;
  AudioUnit m_unit = nullptr;
  bool m_running = false;
  void* m_session = nullptr;
  std::atomic<int> m_gain{1 << 15};
#else
public:
  static bool IsValid() { return false; }
#endif
};
