// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "nwvk.h"

#include <type_traits>

using PFN_vkLimitCompilationsNW = void(VKAPI_PTR*)(VkDevice, uint32_t);

namespace nwvk {
#define NW_ENTRY(name) std::remove_pointer_t<PFN_##name> name;
#define NW_ALIAS(name, target)
#include "entries.inc"
#undef NW_ENTRY
#undef NW_ALIAS
}
