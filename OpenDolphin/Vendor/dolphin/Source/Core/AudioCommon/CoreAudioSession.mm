// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioCommon/CoreAudioSession.h"

#import <AVFoundation/AVFoundation.h>

#include <memory>
#include <mutex>

namespace CoreAudioSession
{
namespace
{
struct Handler
{
  std::mutex lock;
  std::function<void(Event)> call;
  void Run(Event event)
  {
    std::lock_guard guard(lock);
    if (call)
      call(event);
  }
};

struct Observation
{
  std::shared_ptr<Handler> handler;
  NSArray* observers;
};

void Resume(const std::shared_ptr<Handler>& handler)
{
  [AVAudioSession.sharedInstance setActive:YES error:nil];
  handler->Run(Event::Resume);
}
}

void* Observe(std::function<void(Event)> handler)
{
  auto shared = std::make_shared<Handler>();
  shared->call = std::move(handler);
  NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
  NSArray* observers = @[
    [center addObserverForName:AVAudioSessionInterruptionNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                      if ([note.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] ==
                          AVAudioSessionInterruptionTypeEnded)
                        Resume(shared);
                    }],
    [center addObserverForName:AVAudioSessionRouteChangeNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                      const auto reason = [note.userInfo[AVAudioSessionRouteChangeReasonKey]
                          unsignedIntegerValue];
                      if (reason == AVAudioSessionRouteChangeReasonNewDeviceAvailable ||
                          reason == AVAudioSessionRouteChangeReasonOldDeviceUnavailable)
                        Resume(shared);
                    }],
    [center addObserverForName:AVAudioSessionMediaServicesWereResetNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      [AVAudioSession.sharedInstance setActive:YES error:nil];
                      shared->Run(Event::Reset);
                    }],
  ];
  return new Observation{shared, observers};
}

void Unobserve(void* token)
{
  auto* observation = static_cast<Observation*>(token);
  if (!observation)
    return;
  for (id observer in observation->observers)
    [NSNotificationCenter.defaultCenter removeObserver:observer];
  {
    std::lock_guard guard(observation->handler->lock);
    observation->handler->call = nullptr;
  }
  delete observation;
}
}
