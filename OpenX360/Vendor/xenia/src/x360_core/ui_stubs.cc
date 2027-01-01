/*
 * Xbox 360 engine: desktop UI pieces the engine library does not carry.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#include "xenia/ui/audio_helper.h"
#include "xenia/ui/file_picker.h"

namespace xe {
namespace ui {
AudioHelper::AudioHelper() = default;
AudioHelper::~AudioHelper() = default;
AudioHelper& AudioHelper::Instance() {
  static AudioHelper helper;
  return helper;
}
void AudioHelper::PlayAchievementSound() {}
std::unique_ptr<FilePicker> FilePicker::Create() { return nullptr; }
}
}
