// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialInputHooks.h"
#include "NWOfficialInputMapping.h"
#include "NWOfficialTouchForce.h"
#include <emuenv/state.h>
#include <ctrl/state.h>
#include <motion/state.h>
#include <motion/functions.h>
#include <touch/state.h>
#include <config/state.h>
#include <kernel/thread/wait.h>
#include <chrono>

namespace nwvita::official {
namespace {
std::mutex registry_mutex;
EmuEnvState *registered_env = nullptr;
std::shared_ptr<InputMailbox> registered_mailbox;
}
void bind_input_mailbox(EmuEnvState &env, std::shared_ptr<InputMailbox> mailbox) {
    const std::lock_guard lock(registry_mutex);
    registered_env = &env;
    registered_mailbox = std::move(mailbox);
}
void unbind_input_mailbox(EmuEnvState &env) {
    const std::lock_guard lock(registry_mutex);
    if (registered_env == &env) { registered_env = nullptr; registered_mailbox.reset(); }
}
bool native_motion_start(MotionState &motion) {
    std::shared_ptr<InputMailbox> mailbox;
    {
        const std::lock_guard lock(registry_mutex);
        if (!registered_env || &registered_env->motion != &motion) return false;
        mailbox = registered_mailbox;
    }
    bool available = false;
    {
        const std::lock_guard lock(mailbox->mutex);
        available = mailbox->motion.available;
    }
    const std::lock_guard lock(motion.mutex);
    motion.is_sampling = true;
    motion.has_device_motion_support = available;
    return true;
}
bool native_motion_stop(MotionState &motion) {
    {
        const std::lock_guard lock(registry_mutex);
        if (!registered_env || &registered_env->motion != &motion) return false;
    }
    const std::lock_guard lock(motion.mutex);
    motion.is_sampling = false;
    return true;
}
bool native_motion_sampling() {
    const std::lock_guard lock(registry_mutex);
    return registered_env && __atomic_load_n(&registered_env->motion.is_sampling, __ATOMIC_RELAXED);
}
bool native_input_vsync(EmuEnvState &env) {
    std::shared_ptr<InputMailbox> mailbox;
    {
        const std::lock_guard lock(registry_mutex);
        if (registered_env != &env) return false;
        mailbox = registered_mailbox;
    }
    MappedTouch touch;
    MappedMotion motion;
    bool fresh = false, blocked = true;
    {
        const std::lock_guard lock(mailbox->mutex);
        blocked = mailbox->blocked;
        if (!blocked) { touch = mailbox->touch; motion = mailbox->motion; fresh = mailbox->motion_fresh; }
        mailbox->motion_fresh = false;
    }
    const uint64_t timestamp = GuestClock::microseconds();
    auto &state = env.touch;
    const int next = (state.touch_buffer_idx + 1) % MAX_TOUCH_BUFFER_SAVED;
    for (int panel = 0; panel < 2; ++panel) {
        auto &data = touch.panels[panel];
        data.timeStamp = static_cast<uint64_t>(timestamp);
        if (state.touch_mode[panel] != SCE_TOUCH_SAMPLING_STATE_START) data.reportNum = 0;
        for (uint32_t contact = 0; contact < data.reportNum; ++contact)
            data.report[contact].force = guest_touch_force(data.report[contact].force, state.force_touch_enabled[panel]);
        state.touch_buffers[next][panel] = data;
    }
    state.touch_buffer_idx = next;
    const std::lock_guard lock(env.motion.mutex);
    auto &m = env.motion;
    m.has_device_motion_support = motion.available;
    if (!blocked && motion.available && fresh && m.is_sampling && !env.cfg.disable_motion) {
        m.motion_data.SetAcceleration({motion.acceleration_g[0],motion.acceleration_g[1],motion.acceleration_g[2]});
        m.motion_data.SetGyroscope({motion.rotation_turns[0],motion.rotation_turns[1],motion.rotation_turns[2]});
        if (!m.last_accel_timestamp || motion.timestamp_us <= m.last_accel_timestamp || motion.timestamp_us - m.last_accel_timestamp > 250000)
            m.last_accel_timestamp = motion.timestamp_us;
        if (!m.last_gyro_timestamp || motion.timestamp_us <= m.last_gyro_timestamp || motion.timestamp_us - m.last_gyro_timestamp > 250000)
            m.last_gyro_timestamp = motion.timestamp_us;
        m.last_updated_accel_timestamp = m.last_updated_gyro_timestamp = motion.timestamp_us;
        refresh_motion(m, env.ctrl);
    }
    return true;
}
}
