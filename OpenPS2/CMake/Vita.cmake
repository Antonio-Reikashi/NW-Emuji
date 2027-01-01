# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT NW_PLAYER_SHELL)
  return()
endif()
nw_decrypted_only_prebuilt(NW_VITA_PREBUILT Vita)
set(NW_VITA_PREBUILT_DIR "" CACHE PATH "PS Vita engine folder used instead of Vendor/Prebuilt/Vita")
if(NW_VITA_PREBUILT_DIR)
  set(NW_VITA_PREBUILT "${NW_VITA_PREBUILT_DIR}")
endif()
if(ARMSX2_REAL_DEVICE)
  set(nw_vita_slice iphoneos)
else()
  set(nw_vita_slice iphonesimulator)
endif()
set(NW_VITA_FRAMEWORK "${NW_VITA_PREBUILT}/${nw_vita_slice}/NWOfficialVitaEngine.framework")
if(NW_SIDELOAD_JIT)
  set(NW_VITA_FRAMEWORK "${NWPS2_ROOT}/Vendor/Prebuilt/Vita-Sideload/${nw_vita_slice}/NWOfficialVitaEngine.framework")
endif()
foreach(path "${NW_VITA_FRAMEWORK}/NWOfficialVitaEngine" "${NW_VITA_PREBUILT}/include/NWOfficialVita.h" "${NW_VITA_PREBUILT}/Resources/data")
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing prebuilt PS Vita engine component: ${path} (see ${NW_VITA_PREBUILT}/PROVENANCE.json)")
  endif()
endforeach()
target_sources(ARMSX2iOS PRIVATE
  "${NWPS2_ROOT}/Sources/NWVitaPlay.mm"
  "${NWPS2_ROOT}/Shell/ShellVitaLibrary.swift"
  "${NWPS2_ROOT}/Shell/ShellVitaSession.swift"
  "${NWPS2_ROOT}/Shell/ShellVitaSettings.swift")
set_source_files_properties("${NWPS2_ROOT}/Sources/NWVitaPlay.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(ARMSX2iOS PRIVATE "${NW_VITA_PREBUILT}/include")
target_link_libraries(ARMSX2iOS PRIVATE "${NW_VITA_FRAMEWORK}/NWOfficialVitaEngine" "-framework CoreMotion")
set_property(TARGET ARMSX2iOS APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${NW_VITA_FRAMEWORK}")
get_target_property(nw_vita_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWVita-Bridging.h"
  "#import \"${nw_vita_bridge}\"\n#import \"${NWPS2_ROOT}/Sources/NWVitaPlay.h\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWVita-Bridging.h")
add_custom_command(TARGET ARMSX2iOS POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${NW_VITA_PREBUILT}/Resources" "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Vita")
