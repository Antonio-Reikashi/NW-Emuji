# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT NW_PLAYER_SHELL)
  return()
endif()
target_sources(ARMSX2iOS PRIVATE
  "${NWPS2_ROOT}/Sources/NWTurbo.cpp"
  "${NWPS2_ROOT}/Shell/ShellTurbo.swift")
get_target_property(nw_turbo_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWTurbo-Bridging.h"
  "#import \"${nw_turbo_bridge}\"\n#import \"${NWPS2_ROOT}/Sources/NWTurbo.h\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWTurbo-Bridging.h")
