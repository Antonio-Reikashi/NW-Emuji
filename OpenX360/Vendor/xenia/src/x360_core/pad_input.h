/*
 * Xbox 360 engine: pad state fed by the host app.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#ifndef X360_CORE_PAD_INPUT_H_
#define X360_CORE_PAD_INPUT_H_

#include <atomic>
#include <cstdint>
#include <memory>

#include "xenia/hid/input_driver.h"

namespace x360core {

struct PadState {
  std::atomic<uint32_t> buttons{0};
  std::atomic<int32_t> lx{0}, ly{0}, rx{0}, ry{0};
  std::atomic<uint32_t> triggers{0};
  std::atomic<uint32_t> vibration{0};
  std::atomic<uint32_t> generation{0};
  std::atomic<uint32_t> pressed_since_state{0};
  std::atomic<uint32_t> pressed_since_keystroke{0};
  std::atomic<bool> forget_keys{false};
};
PadState& pad_state();
void ForgetPresses();

std::unique_ptr<xe::hid::InputDriver> CreatePadDriver(xe::ui::Window* window);

}

#endif
