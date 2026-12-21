// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
struct EmuEnvState;
struct MotionState;
namespace nwvita::official {
struct InputMailbox;
void bind_input_mailbox(EmuEnvState &, std::shared_ptr<InputMailbox>);
void unbind_input_mailbox(EmuEnvState &);
bool native_input_vsync(EmuEnvState &);
bool native_motion_start(MotionState &);
bool native_motion_stop(MotionState &);
bool native_motion_sampling();
}
