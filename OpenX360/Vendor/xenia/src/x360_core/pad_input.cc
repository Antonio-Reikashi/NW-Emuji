/*
 * Xbox 360 engine: pad state fed by the host app.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#include "x360_core/pad_input.h"

#include <cstring>

#include "xenia/hid/input.h"
#include "xenia/ui/virtual_key.h"

namespace x360core {

using xe::X_RESULT;
using xe::X_STATUS;

PadState& pad_state() {
  static PadState state;
  return state;
}

void ForgetPresses() {
  PadState& pad = pad_state();
  pad.pressed_since_state.store(0, std::memory_order_release);
  pad.pressed_since_keystroke.store(0, std::memory_order_release);
  pad.forget_keys.store(true, std::memory_order_release);
}

namespace {

constexpr uint8_t kDevTypeGamepad = 0x01;
constexpr uint8_t kDevSubtypeGamepad = 0x01;

class PadDriver final : public xe::hid::InputDriver {
 public:
  explicit PadDriver(xe::ui::Window* window) : InputDriver(window, 0) {}

  xe::X_STATUS Setup() override { return X_STATUS_SUCCESS; }

  xe::X_RESULT GetCapabilities(uint32_t user_index, uint32_t flags,
                           xe::hid::X_INPUT_CAPABILITIES* out_caps) override {
    if (user_index != 0) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    std::memset(out_caps, 0, sizeof(*out_caps));
    out_caps->type = kDevTypeGamepad;
    out_caps->sub_type = kDevSubtypeGamepad;
    out_caps->gamepad.buttons = 0xF7FF;
    out_caps->gamepad.left_trigger = 0xFF;
    out_caps->gamepad.right_trigger = 0xFF;
    out_caps->gamepad.thumb_lx = int16_t(0xFFC0);
    out_caps->gamepad.thumb_ly = int16_t(0xFFC0);
    out_caps->gamepad.thumb_rx = int16_t(0xFFC0);
    out_caps->gamepad.thumb_ry = int16_t(0xFFC0);
    out_caps->vibration.left_motor_speed = 0xFFFF;
    out_caps->vibration.right_motor_speed = 0xFFFF;
    return X_ERROR_SUCCESS;
  }

  xe::X_RESULT GetState(uint32_t user_index,
                    xe::hid::X_INPUT_STATE* out_state) override {
    if (user_index != 0) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    PadState& pad = pad_state();
    const uint32_t latched =
        pad.pressed_since_state.exchange(0, std::memory_order_acq_rel);
    const uint32_t held = pad.buttons.load(std::memory_order_acquire);
    out_state->packet_number =
        (latched & ~held) ? pad.generation.fetch_add(1, std::memory_order_relaxed)
                          : pad.generation.load(std::memory_order_relaxed);
    auto& g = out_state->gamepad;
    g.buttons = uint16_t(held | latched);
    uint32_t triggers = pad.triggers.load(std::memory_order_relaxed);
    g.left_trigger = uint8_t(triggers);
    g.right_trigger = uint8_t(triggers >> 8);
    g.thumb_lx = int16_t(pad.lx.load(std::memory_order_relaxed));
    g.thumb_ly = int16_t(pad.ly.load(std::memory_order_relaxed));
    g.thumb_rx = int16_t(pad.rx.load(std::memory_order_relaxed));
    g.thumb_ry = int16_t(pad.ry.load(std::memory_order_relaxed));
    return X_ERROR_SUCCESS;
  }

  xe::X_RESULT SetState(uint32_t user_index,
                    xe::hid::X_INPUT_VIBRATION* vibration) override {
    if (user_index != 0) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    pad_state().vibration.store(
        uint32_t(uint16_t(vibration->left_motor_speed)) |
            (uint32_t(uint16_t(vibration->right_motor_speed)) << 16),
        std::memory_order_relaxed);
    return X_ERROR_SUCCESS;
  }

  xe::X_RESULT GetKeystroke(uint32_t user_index, uint32_t flags,
                        xe::hid::X_INPUT_KEYSTROKE* out_keystroke) override {
    if (user_index != 0) {
      return X_ERROR_DEVICE_NOT_CONNECTED;
    }
    if (pad_state().forget_keys.exchange(false, std::memory_order_acq_rel)) {
      keys_ = CurrentKeys();
    }
    auto& latch = pad_state().pressed_since_keystroke;
    const uint32_t latched = latch.load(std::memory_order_acquire) & ~0x0400u;
    const uint32_t down = CurrentKeys() | (latched & ~keys_);
    const uint32_t changed = down ^ keys_;
    if (!changed) {
      latch.fetch_and(~(latched & keys_), std::memory_order_acq_rel);
      return X_ERROR_EMPTY;
    }
    const uint32_t bit = changed & (0u - changed);
    keys_ ^= bit;
    latch.fetch_and(~(latched & keys_), std::memory_order_acq_rel);
    std::memset(out_keystroke, 0, sizeof(*out_keystroke));
    out_keystroke->virtual_key = VirtualKeyOf(bit);
    out_keystroke->flags = uint16_t((down & bit) ? xe::hid::X_INPUT_KEYSTROKE_KEYDOWN
                                                  : xe::hid::X_INPUT_KEYSTROKE_KEYUP);
    out_keystroke->user_index = 0;
    return X_ERROR_SUCCESS;
  }

  void DiscardKeystrokes() override {
    keys_ = CurrentKeys();
    pad_state().pressed_since_keystroke.store(0, std::memory_order_release);
  }

  xe::hid::InputType GetInputType() const override {
    return xe::hid::InputType::Controller;
  }

  std::vector<xe::hid::InputDeviceInfo> EnumerateDevices() override {
    xe::hid::InputDeviceInfo info;
    info.driver_slot = 0;
    info.stable_id = "pad0";
    info.display_name = "Pad";
    info.preferred_slot = 0;
    return {info};
  }

 private:
  static constexpr uint32_t kLeftTriggerKey = 1u << 16;
  static constexpr uint32_t kRightTriggerKey = 1u << 17;
  static constexpr uint8_t kTriggerThreshold = 30;

  static uint32_t CurrentKeys() {
    const PadState& pad = pad_state();
    uint32_t keys = uint16_t(pad.buttons.load(std::memory_order_relaxed)) & ~0x0400u;
    const uint32_t triggers = pad.triggers.load(std::memory_order_relaxed);
    if (uint8_t(triggers) > kTriggerThreshold) keys |= kLeftTriggerKey;
    if (uint8_t(triggers >> 8) > kTriggerThreshold) keys |= kRightTriggerKey;
    return keys;
  }

  static uint16_t VirtualKeyOf(uint32_t bit) {
    using xe::ui::VirtualKey;
    switch (bit) {
      case 0x0001: return uint16_t(VirtualKey::kXInputPadDpadUp);
      case 0x0002: return uint16_t(VirtualKey::kXInputPadDpadDown);
      case 0x0004: return uint16_t(VirtualKey::kXInputPadDpadLeft);
      case 0x0008: return uint16_t(VirtualKey::kXInputPadDpadRight);
      case 0x0010: return uint16_t(VirtualKey::kXInputPadStart);
      case 0x0020: return uint16_t(VirtualKey::kXInputPadBack);
      case 0x0040: return uint16_t(VirtualKey::kXInputPadLThumbPress);
      case 0x0080: return uint16_t(VirtualKey::kXInputPadRThumbPress);
      case 0x0100: return uint16_t(VirtualKey::kXInputPadLShoulder);
      case 0x0200: return uint16_t(VirtualKey::kXInputPadRShoulder);
      case 0x1000: return uint16_t(VirtualKey::kXInputPadA);
      case 0x2000: return uint16_t(VirtualKey::kXInputPadB);
      case 0x4000: return uint16_t(VirtualKey::kXInputPadX);
      case 0x8000: return uint16_t(VirtualKey::kXInputPadY);
      case kLeftTriggerKey: return uint16_t(VirtualKey::kXInputPadLTrigger);
      case kRightTriggerKey: return uint16_t(VirtualKey::kXInputPadRTrigger);
      default: return 0;
    }
  }

  uint32_t keys_ = 0;
};

}

std::unique_ptr<xe::hid::InputDriver> CreatePadDriver(xe::ui::Window* window) {
  return std::make_unique<PadDriver>(window);
}

}
