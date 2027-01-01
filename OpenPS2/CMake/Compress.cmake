# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT NW_PLAYER_SHELL)
  return()
endif()
get_filename_component(NW_COMPRESS_PACK "${NWPS2_ROOT}/../OpenVita/OfficialHost" ABSOLUTE)
target_sources(ARMSX2iOS PRIVATE
  "${NWPS2_ROOT}/Sources/NWCompress.cpp"
  "${NW_COMPRESS_PACK}/NWPack.cpp"
  "${NWPS2_ROOT}/Shell/ShellCompress.swift")
set_source_files_properties("${NWPS2_ROOT}/Sources/NWCompress.cpp" "${NW_COMPRESS_PACK}/NWPack.cpp" PROPERTIES COMPILE_OPTIONS "-std=c++20")
target_include_directories(ARMSX2iOS PRIVATE "${NW_COMPRESS_PACK}")
get_target_property(nw_compress_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWCompress-Bridging.h"
  "#import \"${nw_compress_bridge}\"\n#import \"${NWPS2_ROOT}/Sources/NWCompress.h\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWCompress-Bridging.h")
