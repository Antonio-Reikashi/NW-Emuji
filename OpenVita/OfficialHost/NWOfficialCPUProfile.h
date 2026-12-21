// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace nwvita::cpu_profile {
__attribute__((visibility("hidden"))) void arm_after_start() noexcept;
__attribute__((visibility("hidden"))) void dump_after_stop() noexcept;
}
