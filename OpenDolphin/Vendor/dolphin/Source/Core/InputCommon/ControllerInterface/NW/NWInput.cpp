// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "InputCommon/ControllerInterface/NW/NWInput.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <string>

#include <fmt/format.h>

#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/ControllerInterface/CoreDevice.h"

namespace ciface::NW
{
namespace
{
struct PadState
{
  std::atomic<u32> buttons{0};
  std::array<std::atomic<float>, AXIS_COUNT> axes{};
};
std::array<PadState, kPorts> s_pads;

struct WiimoteState
{
  std::atomic<u32> buttons{0}, nc_buttons{0}, cc_buttons{0};
  std::atomic<bool> ir_offscreen{true};
  std::array<std::atomic<float>, WM_AXIS_COUNT> axes{};
};
std::array<WiimoteState, kPorts> s_wiimotes;

class WiimoteDevice final : public Core::Device
{
  enum Source
  {
    SRC_WM,
    SRC_NC,
    SRC_CC
  };
  class Button final : public Input
  {
  public:
    Button(int p, Source src, u32 mask, std::string name)
        : m_p(p), m_src(src), m_mask(mask), m_name(std::move(name))
    {
    }
    std::string GetName() const override { return m_name; }
    ControlState GetState() const override
    {
      const auto& w = s_wiimotes[m_p];
      const u32 b = m_src == SRC_WM ? w.buttons.load(std::memory_order_relaxed) :
                    m_src == SRC_NC ? w.nc_buttons.load(std::memory_order_relaxed) :
                                      w.cc_buttons.load(std::memory_order_relaxed);
      return (b & m_mask) ? 1.0 : 0.0;
    }

  private:
    int m_p;
    Source m_src;
    u32 m_mask;
    std::string m_name;
  };
  class Offscreen final : public Input
  {
  public:
    explicit Offscreen(int p) : m_p(p) {}
    std::string GetName() const override { return "IR Hide"; }
    ControlState GetState() const override
    {
      return s_wiimotes[m_p].ir_offscreen.load(std::memory_order_relaxed) ? 1.0 : 0.0;
    }

  private:
    int m_p;
  };
  class HalfAxis final : public Input
  {
  public:
    HalfAxis(int p, int axis, float sign, float threshold, std::string name)
        : m_p(p), m_axis(axis), m_sign(sign), m_threshold(threshold), m_name(std::move(name))
    {
    }
    std::string GetName() const override { return m_name; }
    ControlState GetState() const override
    {
      const float v =
          s_wiimotes[m_p].axes[m_axis].load(std::memory_order_relaxed) * m_sign;
      if (m_threshold > 0)
        return v > m_threshold ? 1.0 : 0.0;
      return std::clamp(v, 0.0f, 1.0f);
    }

  private:
    int m_p, m_axis;
    float m_sign, m_threshold;
    std::string m_name;
  };

public:
  explicit WiimoteDevice(int p) : m_p(p)
  {
    const std::pair<u32, const char*> wm[] = {
        {1u << 0, "A"},     {1u << 1, "B"},      {1u << 2, "1"},     {1u << 3, "2"},
        {1u << 4, "+"},     {1u << 5, "-"},      {1u << 6, "Home"},  {1u << 7, "Up"},
        {1u << 8, "Down"},  {1u << 9, "Left"},   {1u << 10, "Right"}};
    for (const auto& [m, n] : wm)
      AddInput(new Button(p, SRC_WM, m, n));
    AddInput(new Button(p, SRC_NC, 1u << 0, "C"));
    AddInput(new Button(p, SRC_NC, 1u << 1, "Z"));
    const std::pair<u32, const char*> cc[] = {
        {1u << 0, "CC A"},   {1u << 1, "CC B"},     {1u << 2, "CC X"},    {1u << 3, "CC Y"},
        {1u << 4, "CC ZL"},  {1u << 5, "CC ZR"},    {1u << 6, "CC +"},    {1u << 7, "CC -"},
        {1u << 8, "CC Home"}, {1u << 9, "CC Up"},   {1u << 10, "CC Down"}, {1u << 11, "CC Left"},
        {1u << 12, "CC Right"}, {1u << 13, "CC L"}, {1u << 14, "CC R"}};
    for (const auto& [m, n] : cc)
      AddInput(new Button(p, SRC_CC, m, n));
    AddInput(new Offscreen(p));
    struct AxisDef
    {
      int axis;
      float sign, threshold;
      const char* name;
    };
    const AxisDef axes[] = {
        {WM_IR_Y, 1, 0, "IR Up"},           {WM_IR_Y, -1, 0, "IR Down"},
        {WM_IR_X, -1, 0, "IR Left"},        {WM_IR_X, 1, 0, "IR Right"},
        {WM_TILT_PITCH, 1, 0, "Tilt Forward"}, {WM_TILT_PITCH, -1, 0, "Tilt Backward"},
        {WM_TILT_ROLL, -1, 0, "Tilt Left"},  {WM_TILT_ROLL, 1, 0, "Tilt Right"},
        {WM_SHAKE, 1, 0.5f, "Shake"},
        {WM_SWING_Y, 1, 0, "Swing Up"},     {WM_SWING_Y, -1, 0, "Swing Down"},
        {WM_SWING_X, -1, 0, "Swing Left"},  {WM_SWING_X, 1, 0, "Swing Right"},
        {WM_NC_Y, 1, 0, "NC Up"},           {WM_NC_Y, -1, 0, "NC Down"},
        {WM_NC_X, -1, 0, "NC Left"},        {WM_NC_X, 1, 0, "NC Right"},
        {WM_NC_SHAKE, 1, 0.5f, "NC Shake"},
        {WM_CC_LY, 1, 0, "CC LS Up"},       {WM_CC_LY, -1, 0, "CC LS Down"},
        {WM_CC_LX, -1, 0, "CC LS Left"},    {WM_CC_LX, 1, 0, "CC LS Right"},
        {WM_CC_RY, 1, 0, "CC RS Up"},       {WM_CC_RY, -1, 0, "CC RS Down"},
        {WM_CC_RX, -1, 0, "CC RS Left"},    {WM_CC_RX, 1, 0, "CC RS Right"},
        {WM_CC_L, 1, 0, "CC L-Analog"},     {WM_CC_R, 1, 0, "CC R-Analog"}};
    for (const auto& a : axes)
      AddInput(new HalfAxis(p, a.axis, a.sign, a.threshold, a.name));
  }
  std::string GetName() const override { return "Wiimote"; }
  std::string GetSource() const override { return "NW"; }
  std::optional<int> GetPreferredId() const override { return m_p; }

private:
  int m_p;
};

class PadDevice final : public Core::Device
{
  class Button final : public Input
  {
  public:
    Button(int port, u32 mask, std::string name) : m_port(port), m_mask(mask), m_name(std::move(name))
    {
    }
    std::string GetName() const override { return m_name; }
    ControlState GetState() const override
    {
      return (s_pads[m_port].buttons.load(std::memory_order_relaxed) & m_mask) ? 1.0 : 0.0;
    }

  private:
    int m_port;
    u32 m_mask;
    std::string m_name;
  };

  class HalfAxis final : public Input
  {
  public:
    HalfAxis(int port, int axis, float sign, std::string name)
        : m_port(port), m_axis(axis), m_sign(sign), m_name(std::move(name))
    {
    }
    std::string GetName() const override { return m_name; }
    ControlState GetState() const override
    {
      const float v = s_pads[m_port].axes[m_axis].load(std::memory_order_relaxed) * m_sign;
      return std::clamp(v, 0.0f, 1.0f);
    }

  private:
    int m_port;
    int m_axis;
    float m_sign;
    std::string m_name;
  };

public:
  explicit PadDevice(int port) : m_port(port)
  {
    const std::pair<u32, const char*> buttons[] = {
        {BTN_A, "A"},         {BTN_B, "B"},       {BTN_X, "X"},       {BTN_Y, "Y"},
        {BTN_Z, "Z"},         {BTN_START, "Start"}, {BTN_UP, "Up"},   {BTN_DOWN, "Down"},
        {BTN_LEFT, "Left"},   {BTN_RIGHT, "Right"}, {BTN_L, "L"},     {BTN_R, "R"}};
    for (const auto& [mask, name] : buttons)
      AddInput(new Button(port, mask, name));
    AddInput(new HalfAxis(port, AXIS_MAIN_Y, 1.0f, "Main Up"));
    AddInput(new HalfAxis(port, AXIS_MAIN_Y, -1.0f, "Main Down"));
    AddInput(new HalfAxis(port, AXIS_MAIN_X, -1.0f, "Main Left"));
    AddInput(new HalfAxis(port, AXIS_MAIN_X, 1.0f, "Main Right"));
    AddInput(new HalfAxis(port, AXIS_C_Y, 1.0f, "C Up"));
    AddInput(new HalfAxis(port, AXIS_C_Y, -1.0f, "C Down"));
    AddInput(new HalfAxis(port, AXIS_C_X, -1.0f, "C Left"));
    AddInput(new HalfAxis(port, AXIS_C_X, 1.0f, "C Right"));
    AddInput(new HalfAxis(port, AXIS_L, 1.0f, "L-Analog"));
    AddInput(new HalfAxis(port, AXIS_R, 1.0f, "R-Analog"));
  }
  std::string GetName() const override { return "Pad"; }
  std::string GetSource() const override { return "NW"; }
  std::optional<int> GetPreferredId() const override { return m_port; }

private:
  int m_port;
};

class Backend final : public InputBackend
{
public:
  using InputBackend::InputBackend;
  void PopulateDevices() override
  {
    for (int port = 0; port < kPorts; port++)
      GetControllerInterface().AddDevice(std::make_shared<PadDevice>(port));
    for (int player = 0; player < kPorts; player++)
      GetControllerInterface().AddDevice(std::make_shared<WiimoteDevice>(player));
  }
};
}

void SetPadState(int port, u32 buttons, const float axes[AXIS_COUNT])
{
  if (port < 0 || port >= kPorts)
    return;
  auto& pad = s_pads[port];
  for (int i = 0; i < AXIS_COUNT; i++)
    pad.axes[i].store(axes[i], std::memory_order_relaxed);
  pad.buttons.store(buttons, std::memory_order_release);
}

void SetWiimoteState(int player, u32 buttons, bool ir_offscreen, u32 nc_buttons, u32 cc_buttons,
                     const float axes[WM_AXIS_COUNT])
{
  if (player < 0 || player >= kPorts)
    return;
  auto& w = s_wiimotes[player];
  for (int i = 0; i < WM_AXIS_COUNT; i++)
    w.axes[i].store(axes[i], std::memory_order_relaxed);
  w.ir_offscreen.store(ir_offscreen, std::memory_order_relaxed);
  w.nc_buttons.store(nc_buttons, std::memory_order_relaxed);
  w.cc_buttons.store(cc_buttons, std::memory_order_relaxed);
  w.buttons.store(buttons, std::memory_order_release);
}

void ReleaseAll()
{
  for (auto& w : s_wiimotes)
  {
    w.buttons.store(0, std::memory_order_relaxed);
    w.nc_buttons.store(0, std::memory_order_relaxed);
    w.cc_buttons.store(0, std::memory_order_relaxed);
    w.ir_offscreen.store(true, std::memory_order_relaxed);
    for (auto& axis : w.axes)
      axis.store(0.0f, std::memory_order_relaxed);
  }
  for (auto& pad : s_pads)
  {
    pad.buttons.store(0, std::memory_order_relaxed);
    for (auto& axis : pad.axes)
      axis.store(0.0f, std::memory_order_relaxed);
  }
}

std::string MakeWiimoteIni()
{
  std::string ini;
  for (int p = 0; p < 4; p++)
  {
    ini += fmt::format("[Wiimote{}]\nSource = {}\nDevice = NW/{}/Wiimote\n", p + 1, p == 0 ? 1 : 0, p);
    ini += R"(Buttons/A = `A`
Buttons/B = `B`
Buttons/1 = `1`
Buttons/2 = `2`
Buttons/- = `-`
Buttons/+ = `+`
Buttons/Home = `Home`
D-Pad/Up = `Up`
D-Pad/Down = `Down`
D-Pad/Left = `Left`
D-Pad/Right = `Right`
IR/Up = `IR Up`
IR/Down = `IR Down`
IR/Left = `IR Left`
IR/Right = `IR Right`
IR/Hide = `IR Hide`
IR/Vertical Offset = 15
IR/Total Yaw = 18.8
IR/Total Pitch = 18.8
Tilt/Forward = `Tilt Forward`
Tilt/Backward = `Tilt Backward`
Tilt/Left = `Tilt Left`
Tilt/Right = `Tilt Right`
Shake/X = `Shake`
Shake/Y = `Shake`
Shake/Z = `Shake`
Swing/Up = `Swing Up`
Swing/Down = `Swing Down`
Swing/Left = `Swing Left`
Swing/Right = `Swing Right`
Extension = None
Extension/Attach MotionPlus = False
Nunchuk/Buttons/C = `C`
Nunchuk/Buttons/Z = `Z`
Nunchuk/Stick/Up = `NC Up`
Nunchuk/Stick/Down = `NC Down`
Nunchuk/Stick/Left = `NC Left`
Nunchuk/Stick/Right = `NC Right`
Nunchuk/Shake/X = `NC Shake`
Nunchuk/Shake/Y = `NC Shake`
Nunchuk/Shake/Z = `NC Shake`
Classic/Buttons/A = `CC A`
Classic/Buttons/B = `CC B`
Classic/Buttons/X = `CC X`
Classic/Buttons/Y = `CC Y`
Classic/Buttons/ZL = `CC ZL`
Classic/Buttons/ZR = `CC ZR`
Classic/Buttons/- = `CC -`
Classic/Buttons/+ = `CC +`
Classic/Buttons/Home = `CC Home`
Classic/D-Pad/Up = `CC Up`
Classic/D-Pad/Down = `CC Down`
Classic/D-Pad/Left = `CC Left`
Classic/D-Pad/Right = `CC Right`
Classic/Left Stick/Up = `CC LS Up`
Classic/Left Stick/Down = `CC LS Down`
Classic/Left Stick/Left = `CC LS Left`
Classic/Left Stick/Right = `CC LS Right`
Classic/Right Stick/Up = `CC RS Up`
Classic/Right Stick/Down = `CC RS Down`
Classic/Right Stick/Left = `CC RS Left`
Classic/Right Stick/Right = `CC RS Right`
Classic/Triggers/L = `CC L`
Classic/Triggers/R = `CC R`
Classic/Triggers/L-Analog = `CC L-Analog`
Classic/Triggers/R-Analog = `CC R-Analog`
)";
  }
  ini += "[BalanceBoard]\nSource = 0\n";
  return ini;
}


std::unique_ptr<ciface::InputBackend> CreateInputBackend(ControllerInterface* controller_interface)
{
  return std::make_unique<Backend>(controller_interface);
}
}
