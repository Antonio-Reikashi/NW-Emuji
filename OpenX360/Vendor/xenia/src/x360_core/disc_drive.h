/*
 * Disc exchange for a running folder title.
 * Released under the BSD license - see LICENSE in the root for more details.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>

#include "x360_core/x360_core.h"

namespace xe {
class Emulator;
}

namespace x360core {
void StartDiscs(xe::Emulator* emulator, const x360c_title& title,
                const std::filesystem::path& executable);
void StopDiscs();
int SwapDisc(const char* folder);
bool RequestDisc(uint32_t title_id, uint32_t count, uint32_t number,
                 const std::function<void()>& wait);
}
