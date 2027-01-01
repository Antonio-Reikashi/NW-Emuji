# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT NW_PLAYER_SHELL)
  return()
endif()
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWEmujiUpscale.mm" "${NWPS2_ROOT}/Shell/ShellUpscale.swift")
set_source_files_properties("${NWPS2_ROOT}/Sources/NWEmujiUpscale.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
get_target_property(nw_upscale_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWEmujiUpscale-Bridging.h"
  "#import \"${nw_upscale_bridge}\"\n#import \"${NWPS2_ROOT}/Sources/NWEmujiUpscale.h\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWEmujiUpscale-Bridging.h")
