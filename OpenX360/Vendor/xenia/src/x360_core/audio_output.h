/*
 * Xbox 360 engine: audio output through an Audio Unit.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#ifndef X360_CORE_AUDIO_OUTPUT_H_
#define X360_CORE_AUDIO_OUTPUT_H_

#include <atomic>
#include <memory>

#include "xenia/apu/audio_driver.h"
#include "xenia/apu/audio_system.h"

namespace x360core {

struct AudioControls {
  std::atomic<bool> muted{false};
  std::atomic<bool> paused{false};
  std::atomic<bool> fast{false};
};
AudioControls& audio_controls();
void SetAudioPaused(bool paused);

class UnitAudioSystem : public xe::apu::AudioSystem {
 public:
  explicit UnitAudioSystem(xe::cpu::Processor* processor);
  ~UnitAudioSystem() override;

  static std::unique_ptr<xe::apu::AudioSystem> Create(
      xe::cpu::Processor* processor);

  std::string name() const override { return "Unit"; }

  xe::apu::AudioDriver* CreateDriver(xe::threading::Semaphore* semaphore,
                                     uint32_t frequency, uint32_t channels,
                                     bool need_format_conversion) override;

 protected:
  xe::X_STATUS CreateDriver(size_t index, xe::threading::Semaphore* semaphore,
                        xe::apu::AudioDriver** out_driver) override;
};

}

#endif
