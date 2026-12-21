// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/HW/NWWiimoteControl.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>

#include "Core/Config/WiimoteSettings.h"
#include "Core/Core.h"
#include "Core/HW/Wiimote.h"
#include "Core/HW/WiimoteEmu/ExtensionPort.h"
#include "Core/HW/WiimoteEmu/WiimoteEmu.h"
#include "Core/IOS/USB/Bluetooth/BTEmu.h"
#include "Core/IOS/USB/Bluetooth/WiimoteDevice.h"
#include "Core/System.h"
#include "Core/WiiUtils.h"
#include "InputCommon/ControllerEmu/ControlGroup/Attachments.h"
#include "InputCommon/ControllerEmu/ControllerEmu.h"
#include "InputCommon/ControllerEmu/Setting/NumericSetting.h"

namespace NWWiimote
{
namespace
{
std::mutex s_mutex;
std::array<std::chrono::steady_clock::time_point, 4> s_last_wake{};
std::atomic<int> s_wake_requests{0};
std::array<std::atomic<int>, 4> s_extension{-1, -1, -1, -1};
std::atomic<double> s_pitch{0.0};
std::array<std::atomic<s64>, 4> s_ext_change_ms{};
std::array<std::atomic<int>, 4> s_auto_reconnects{};

s64 NowMs()
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void SelectAttachment(int player, int extension)
{
  const u32 want = extension == 1 ? WiimoteEmu::ExtensionNumber::NUNCHUK :
                   extension == 2 ? WiimoteEmu::ExtensionNumber::CLASSIC :
                                    WiimoteEmu::ExtensionNumber::NONE;
  const auto lock = ControllerEmu::EmulatedController::GetStateLock();
  auto* attachments = static_cast<ControllerEmu::Attachments*>(
      Wiimote::GetWiimoteGroup(player, WiimoteEmu::WiimoteGroup::Attachments));
  if (attachments->GetSelectedAttachment() != want)
  {
    attachments->SetSelectedAttachment(want);
    s_ext_change_ms[player] = NowMs();
    s_auto_reconnects[player] = 0;
  }
}

void SetPitch(double pitch)
{
  const auto lock = ControllerEmu::EmulatedController::GetStateLock();
  for (int p = 0; p < 4; p++)
  {
    auto* ir = Wiimote::GetWiimoteGroup(p, WiimoteEmu::WiimoteGroup::Point);
    for (auto& setting : ir->numeric_settings)
    {
      if (std::strcmp(setting->GetININame(), "Total Pitch") != 0)
        continue;
      if (auto* value = dynamic_cast<ControllerEmu::NumericSetting<double>*>(setting.get()))
        value->SetValue(pitch);
    }
  }
}
}

void SetConnected(int player, bool connected)
{
  if (player < 0 || player > 3)
    return;
  std::lock_guard lk(s_mutex);
  const auto& info = Config::GetInfoForWiimoteSource(player);
  const WiimoteSource want = connected ? WiimoteSource::Emulated : WiimoteSource::None;
  if (Config::Get(info) != want)
    Config::SetCurrent(info, want);
}

void ApplyExtension(int player, int extension)
{
  if (player < 0 || player > 3)
    return;
  s_extension[player] = extension;
  SelectAttachment(player, extension);
}

void Wake(int player, bool force)
{
  if (player < 0 || player > 3)
    return;
  auto& system = Core::System::GetInstance();
  if (!system.IsWii() || Core::GetState(system) != Core::State::Running)
    return;
  const auto now = std::chrono::steady_clock::now();
  if (!force && now - s_last_wake[player] < std::chrono::milliseconds(500))
    return;
  if (IsLinked(player))
    return;
  s_last_wake[player] = now;
  s_wake_requests.fetch_add(1, std::memory_order_relaxed);
  Core::RunOnCPUThread(system, [player] {
    const auto bluetooth = WiiUtils::GetBluetoothEmuDevice();
    if (!bluetooth)
      return;
    auto* device = bluetooth->AccessWiimoteByIndex(player);
    if (device && !device->IsConnected() &&
        Config::Get(Config::GetInfoForWiimoteSource(player)) == WiimoteSource::Emulated)
    {
      device->Activate(true);
    }
  });
}

bool IsLinked(int player)
{
  const auto bluetooth = WiiUtils::GetBluetoothEmuDevice();
  if (!bluetooth || player < 0 || player > 3)
    return false;
  auto* device = bluetooth->AccessWiimoteByIndex(player);
  return device && device->IsConnected();
}

void ApplyPointerCalibration(bool widescreen)
{
  const double pitch = widescreen ? 18.8 : 23.4;
  s_pitch = pitch;
  SetPitch(pitch);
}

void ReapplyAfterConfigLoad()
{
  for (int p = 0; p < 4; p++)
  {
    if (s_extension[p] >= 0)
      SelectAttachment(p, s_extension[p]);
  }
  if (s_pitch > 0)
    SetPitch(s_pitch);
}

bool ShouldReconnectAfterGameDisconnect(int player)
{
  if (player < 0 || player > 3 || s_ext_change_ms[player] == 0)
    return false;
  if (NowMs() - s_ext_change_ms[player] > 5000 || s_auto_reconnects[player] >= 2)
    return false;
  if (Config::Get(Config::GetInfoForWiimoteSource(player)) != WiimoteSource::Emulated)
    return false;
  s_auto_reconnects[player]++;
  s_ext_change_ms[player] = NowMs();
  return true;
}

int SelectedExtension(int player)
{
  if (player < 0 || player > 3)
    return -1;
  const auto lock = ControllerEmu::EmulatedController::GetStateLock();
  auto* attachments = static_cast<ControllerEmu::Attachments*>(
      Wiimote::GetWiimoteGroup(player, WiimoteEmu::WiimoteGroup::Attachments));
  const u32 sel = attachments->GetSelectedAttachment();
  return sel == WiimoteEmu::ExtensionNumber::NUNCHUK ? 1 :
         sel == WiimoteEmu::ExtensionNumber::CLASSIC ? 2 :
         sel == WiimoteEmu::ExtensionNumber::NONE    ? 0 :
                                                       int(sel) + 10;
}

int WakeRequests()
{
  return s_wake_requests.load(std::memory_order_relaxed);
}
}
