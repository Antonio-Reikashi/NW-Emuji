// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWVU1DispatchTables.h"
#if defined(NW_NOJIT_VU1_KNOWN_MASK) && NW_NOJIT_VU1_KNOWN_MASK
#if !defined(NW_NOJIT_VU1_EXECUTE_CACHE) || !NW_NOJIT_VU1_EXECUTE_CACHE
#error "Known-mask VU1 leafs require the raw-pair-keyed execute cache"
#endif
namespace NWVU1KnownMask {
using Execute = NWVU1DispatchTables::Execute;
Execute ResolveUpper(Execute legacy, std::uint32_t upper);
}
#endif
