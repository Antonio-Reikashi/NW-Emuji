# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT NW_PLAYER_SHELL)
  return()
endif()
target_sources(ARMSX2iOS PRIVATE
  "${NWPS2_ROOT}/Shell/ShellDiagnostics.swift"
  "${NWPS2_ROOT}/Shell/ShellDiagnosticsFormat.swift"
  "${NWPS2_ROOT}/Shell/ShellNumbers.swift"
  "${NWPS2_ROOT}/Shell/ShellStopVerdict.swift"
  "${NWPS2_ROOT}/Shell/ShellStopReport.swift"
  "${NWPS2_ROOT}/Sources/NWStopRecord.mm"
  "${NWPS2_ROOT}/Sources/NWDiagnostics.mm"
  "${NWPS2_ROOT}/Sources/NWDiagnosticsPS2.mm"
  "${NWPS2_ROOT}/Sources/NWSystemLoad.mm"
  "${NWPS2_ROOT}/Sources/NWExitGuard.mm"
  "${NWPS2_ROOT}/Resources/Diagnostics/NWDiagnosticsKey.json")
set_source_files_properties("${NWPS2_ROOT}/Resources/Diagnostics/NWDiagnosticsKey.json" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
set_source_files_properties("${NWPS2_ROOT}/Sources/NWDiagnostics.mm" "${NWPS2_ROOT}/Sources/NWDiagnosticsPS2.mm" "${NWPS2_ROOT}/Sources/NWSystemLoad.mm" "${NWPS2_ROOT}/Sources/NWStopRecord.mm"
  PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
if(NW_TOOLS_DEV_IMPORT)
  set_property(SOURCE "${NWPS2_ROOT}/Sources/NWExitGuard.mm" APPEND PROPERTY COMPILE_DEFINITIONS NW_EXIT_GUARD_TOGGLE=1)
endif()
if(NW_TOOLS_DEV_IMPORT OR (DEFINED NW_DECRYPTED_ONLY AND NOT NW_DECRYPTED_ONLY))
  set_property(SOURCE "${NWPS2_ROOT}/Sources/NWSystemLoad.mm" APPEND PROPERTY COMPILE_DEFINITIONS NW_LOAD_REGISTRY=1)
  target_link_libraries(ARMSX2iOS PRIVATE "-framework IOKit")
  set_property(SOURCE "${NWPS2_ROOT}/Sources/NWDiagnostics.mm" APPEND PROPERTY COMPILE_DEFINITIONS NW_DIAG_CORE_TYPES=1)
  set_property(SOURCE "${NWPS2_ROOT}/Sources/NWFrameMakerCheck.mm" APPEND PROPERTY COMPILE_DEFINITIONS NW_FRAME_MAKER_CHECK=1)
endif()
target_link_libraries(ARMSX2iOS PRIVATE "-framework MetricKit" "-framework MessageUI")
get_target_property(nw_diag_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWDiagnostics-Bridging.h"
  "#import \"${nw_diag_bridge}\"\n#import \"${NWPS2_ROOT}/Sources/NWDiagnostics.h\"\n#import \"${NWPS2_ROOT}/Sources/NWDiagnosticsEngines.h\"\n#import \"${NWPS2_ROOT}/Sources/NWSystemLoad.h\"\n#import \"${NWPS2_ROOT}/Sources/NWExitGuard.h\"\n#import \"${NWPS2_ROOT}/Sources/NWStopRecord.h\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWDiagnostics-Bridging.h")
