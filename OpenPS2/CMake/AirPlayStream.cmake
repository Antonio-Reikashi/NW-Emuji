# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT NW_PLAYER_SHELL)
  return()
endif()
target_sources(ARMSX2iOS PRIVATE
  "${NWPS2_ROOT}/Sources/NWAirPlayStream.mm"
  "${NWPS2_ROOT}/Sources/NWFrameProtection.mm"
  "${NWPS2_ROOT}/Sources/NWFrameGenMeter.mm"
  "${NWPS2_ROOT}/Sources/NWFrameMakerCheck.mm"
  "${NWPS2_ROOT}/Shell/ShellAirPlayHLS.swift"
  "${NWPS2_ROOT}/Shell/ShellAirPlayLL.swift"
  "${NWPS2_ROOT}/Shell/ShellAirPlayStream.swift"
  "${NWPS2_ROOT}/Shell/ShellLiveText.swift"
  "${NWPS2_ROOT}/Shell/ShellLiveTranslators.swift"
  "${NWPS2_ROOT}/Shell/ShellTextGuard.swift"
  "${NWPS2_ROOT}/Shell/ShellNameGlossary.swift"
  "${NWPS2_ROOT}/Shell/ShellSongMatch.swift")
set_source_files_properties("${NWPS2_ROOT}/Sources/NWAirPlayStream.mm" "${NWPS2_ROOT}/Sources/NWFrameProtection.mm"
  "${NWPS2_ROOT}/Sources/NWFrameGenMeter.mm" "${NWPS2_ROOT}/Sources/NWFrameMakerCheck.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(ARMSX2iOS PRIVATE "-framework VideoToolbox" "-framework CoreVideo" "-framework Network" "-framework MetalKit" "-framework CoreMedia" "-framework Translation" "-framework ShazamKit")
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/InfoPlist.xcstrings")
set_source_files_properties("${NWPS2_ROOT}/Resources/InfoPlist.xcstrings" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
get_target_property(nw_airplay_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWAirPlay-Bridging.h"
  "#import \"${nw_airplay_bridge}\"\n#import \"${NWPS2_ROOT}/Sources/NWAirPlayStream.h\"\n#import \"${NWPS2_ROOT}/Sources/NWFrameProtection.h\"\n#import \"${NWPS2_ROOT}/Sources/NWFrameGenMeter.h\"\n#import \"${NWPS2_ROOT}/Sources/NWFrameMakerCheck.h\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWAirPlay-Bridging.h")
