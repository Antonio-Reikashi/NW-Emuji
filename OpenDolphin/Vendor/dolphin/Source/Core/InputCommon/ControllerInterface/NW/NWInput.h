// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <string>

#include "Common/CommonTypes.h"
#include "InputCommon/ControllerInterface/InputBackend.h"

class ControllerInterface;

namespace ciface::NW
{
constexpr int kPorts = 4;

enum : u32
{
  BTN_A = 1u << 0,
  BTN_B = 1u << 1,
  BTN_X = 1u << 2,
  BTN_Y = 1u << 3,
  BTN_Z = 1u << 4,
  BTN_START = 1u << 5,
  BTN_UP = 1u << 6,
  BTN_DOWN = 1u << 7,
  BTN_LEFT = 1u << 8,
  BTN_RIGHT = 1u << 9,
  BTN_L = 1u << 10,
  BTN_R = 1u << 11,
};

enum Axis
{
  AXIS_MAIN_X,
  AXIS_MAIN_Y,
  AXIS_C_X,
  AXIS_C_Y,
  AXIS_L,
  AXIS_R,
  AXIS_COUNT
};

void SetPadState(int port, u32 buttons, const float axes[AXIS_COUNT]);
void ReleaseAll();

enum WiimoteAxis
{
  WM_IR_X,
  WM_IR_Y,
  WM_TILT_PITCH,
  WM_TILT_ROLL,
  WM_SHAKE,
  WM_SWING_X,
  WM_SWING_Y,
  WM_NC_X,
  WM_NC_Y,
  WM_NC_SHAKE,
  WM_CC_LX,
  WM_CC_LY,
  WM_CC_RX,
  WM_CC_RY,
  WM_CC_L,
  WM_CC_R,
  WM_AXIS_COUNT
};
std::string MakeWiimoteIni();
void SetWiimoteState(int player, u32 buttons, bool ir_offscreen, u32 nc_buttons, u32 cc_buttons,
                     const float axes[WM_AXIS_COUNT]);

std::unique_ptr<ciface::InputBackend> CreateInputBackend(ControllerInterface* controller_interface);
}
