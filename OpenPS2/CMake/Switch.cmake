# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
option(NW_SWITCH "Nintendo Switch engine (NXCore.framework, no JIT, unencrypted NUP containers only)" OFF)
option(NW_ENGINES_ON_DEMAND "Open the Nintendo Switch engine when its first game starts instead of linking it" OFF)
option(NW_X360 "Xbox 360 engine (NWX360Core.framework)" OFF)
option(NW_XBOX "Xbox engine (NWXboxCore.framework)" OFF)
option(NW_WIIU "Wii U engine (NWWiiUCore.framework)" OFF)
set(NW_WIIU_FRAMEWORKS "" CACHE PATH "Folder with the NWWiiUCore.xcframework of a development build")
set(NW_SWITCH_FRAMEWORKS "" CACHE PATH "Folder with the NXCore.xcframework of a development build")
set(NW_X360_FRAMEWORKS "" CACHE PATH "Folder with the NWX360Core.xcframework of a development build")
set(NW_XBOX_FRAMEWORKS "" CACHE PATH "Folder with the NWXboxCore.xcframework of a development build")
if(NOT NW_PLAYER_SHELL)
  return()
endif()
if(ARMSX2_REAL_DEVICE)
  set(nw_engine_slice ios-arm64)
else()
  set(nw_engine_slice ios-arm64-simulator)
endif()

if(NW_SWITCH)
  set(NW_SWITCH_API "${NWPS2_ROOT}/../OpenNX/Vendor/eden/src/nx_core/nx_core.h")
  if(NOT EXISTS "${NW_SWITCH_API}")
    message(FATAL_ERROR "Missing ${NW_SWITCH_API}: the Nintendo Switch engine source (OpenNX/Vendor/eden)")
  endif()
  set(NW_SWITCH_PLIST true)
  target_sources(ARMSX2iOS PRIVATE
    "${NWPS2_ROOT}/Shell/ShellConsoleSwitches.swift"
    "${NWPS2_ROOT}/Shell/ShellSwitchSession.swift"
    "${NWPS2_ROOT}/Shell/ShellSwitchSettings.swift"
    "${NWPS2_ROOT}/Shell/ShellSwitchSaves.swift"
    "${NWPS2_ROOT}/Shell/ShellSwitchStates.swift"
    "${NWPS2_ROOT}/Shell/ShellSaveCopies.swift"
    "${NWPS2_ROOT}/Shell/ShellSaveCopiesSection.swift"
    "${NWPS2_ROOT}/Shell/ShellSwitchCompress.swift"
    "${NWPS2_ROOT}/Resources/Switch.xcstrings")
  set_source_files_properties("${NWPS2_ROOT}/Resources/Switch.xcstrings" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
else()
  set(NW_SWITCH_PLIST false)
  target_sources(ARMSX2iOS PRIVATE
    "${NWPS2_ROOT}/Shell/ShellConsoleSwitches.swift"
    "${NWPS2_ROOT}/Shell/ShellEngineAbsent.swift"
    "${NWPS2_ROOT}/Resources/Console.xcstrings")
  set_source_files_properties("${NWPS2_ROOT}/Resources/Console.xcstrings" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  get_target_property(nw_app_sources ARMSX2iOS SOURCES)
  list(FILTER nw_app_sources EXCLUDE REGEX "/Shell/ShellLicenseData\\.swift$")
  set_property(TARGET ARMSX2iOS PROPERTY SOURCES "${nw_app_sources}")
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Generated/ShellLicenseData.swift")
  target_compile_options(ARMSX2iOS PRIVATE "$<$<COMPILE_LANGUAGE:Swift>:-DNW_NOSWITCH>")
  target_compile_definitions(ARMSX2iOS PRIVATE NW_NOSWITCH=1)
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_NOSWITCH")
endif()
target_sources(ARMSX2iOS PRIVATE
  "${NWPS2_ROOT}/Shell/ShellSwitchPad.swift"
  "${NWPS2_ROOT}/Shell/ShellX360Session.swift"
  "${NWPS2_ROOT}/Shell/ShellX360Settings.swift"
  "${NWPS2_ROOT}/Shell/ShellX360States.swift"
  "${NWPS2_ROOT}/Shell/ShellX360Pad.swift"
  "${NWPS2_ROOT}/Shell/ShellXboxSession.swift"
  "${NWPS2_ROOT}/Shell/ShellXboxSettings.swift"
  "${NWPS2_ROOT}/Shell/ShellXboxStates.swift"
  "${NWPS2_ROOT}/Resources/X360.xcstrings"
  "${NWPS2_ROOT}/Shell/ShellWiiUSession.swift"
  "${NWPS2_ROOT}/Shell/ShellWiiUStates.swift"
  "${NWPS2_ROOT}/Shell/ShellWiiUSettings.swift"
  "${NWPS2_ROOT}/Shell/ShellWiiUPad.swift"
  "${NWPS2_ROOT}/Shell/ShellWiiUKeyboard.swift"
  "${NWPS2_ROOT}/Resources/WiiU.xcstrings"
  "${NWPS2_ROOT}/Resources/WiiUKeyboard.xcstrings")
set_source_files_properties("${NWPS2_ROOT}/Resources/X360.xcstrings" "${NWPS2_ROOT}/Resources/WiiU.xcstrings"
  "${NWPS2_ROOT}/Resources/WiiUKeyboard.xcstrings" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
set(NW_X360_API "${NWPS2_ROOT}/Sources/X360/x360_core.h")
set(NW_XBOX_API "${NWPS2_ROOT}/Sources/Xbox/xbox_core.h")
set(NW_WIIU_API "${NWPS2_ROOT}/Sources/WiiU/wiiu_core.h")
get_target_property(nw_switch_bridge ARMSX2iOS XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER)
if(NW_SWITCH)
  set(nw_switch_import "#import \"${NW_SWITCH_API}\"\n")
else()
  set(nw_switch_import "")
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NWSwitch-Bridging.h"
  "#import \"${nw_switch_bridge}\"\n${nw_switch_import}#import \"${NW_X360_API}\"\n#import \"${NW_XBOX_API}\"\n#import \"${NW_WIIU_API}\"\n")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWSwitch-Bridging.h")

find_package(Python3 REQUIRED COMPONENTS Interpreter)
function(nw_engine_loader header prefix framework missing)
  set(loader "${CMAKE_CURRENT_BINARY_DIR}/EngineLoader-${framework}.c")
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${NWPS2_ROOT}/Tools/engine_loader.py" "${header}" "${prefix}" "${framework}" "${loader}" --missing "${missing}"
    RESULT_VARIABLE rc ERROR_VARIABLE error)
  if(rc)
    message(FATAL_ERROR "${error}")
  endif()
  set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}" "${NWPS2_ROOT}/Tools/engine_loader.py")
  target_sources(ARMSX2iOS PRIVATE "${loader}")
endfunction()

set(nw_switch_mode "not in this build")
if(NW_SWITCH)
  set(NW_SWITCH_PREBUILT "${NWPS2_ROOT}/Vendor/Prebuilt/Switch")
  if(NW_SWITCH_FRAMEWORKS)
    if(NW_DECRYPTED_ONLY)
      message(FATAL_ERROR "NW_DECRYPTED_ONLY embeds the engine of ${NW_SWITCH_PREBUILT}, not NW_SWITCH_FRAMEWORKS")
    endif()
    set(NW_SWITCH_PREBUILT "${NW_SWITCH_FRAMEWORKS}")
  endif()
  set(NW_SWITCH_FRAMEWORK "${NW_SWITCH_PREBUILT}/NXCore.xcframework/${nw_engine_slice}/NXCore.framework")
  if(NOT EXISTS "${NW_SWITCH_FRAMEWORK}/NXCore")
    message(FATAL_ERROR "Missing ${NW_SWITCH_FRAMEWORK}/NXCore (OpenNX/Tools/build_engine.py builds it)")
  endif()
  if(NW_DECRYPTED_ONLY)
    file(STRINGS "${NW_SWITCH_FRAMEWORK}/Headers/nx_core.h" nw_switch_self REGEX "nxc_unencrypted_only")
    if(NOT nw_switch_self)
      message(FATAL_ERROR "NW_DECRYPTED_ONLY: ${NW_SWITCH_FRAMEWORK} is not the distribution engine (OpenNX/Tools/build_engine.py)")
    endif()
  endif()
  set_property(TARGET ARMSX2iOS APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${NW_SWITCH_FRAMEWORK}")
  if(ARMSX2_REAL_DEVICE AND EXISTS "${NW_SWITCH_PREBUILT}/NWMetalDriver.framework/NWMetalDriver")
    set_property(TARGET ARMSX2iOS APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${NW_SWITCH_PREBUILT}/NWMetalDriver.framework")
  endif()
  set_property(TARGET ARMSX2iOS PROPERTY XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES)
  if(NW_ENGINES_ON_DEMAND)
    set(nw_switch_mode "opened when its first game starts")
  else()
    target_link_libraries(ARMSX2iOS PRIVATE "${NW_SWITCH_FRAMEWORK}/NXCore")
    set(nw_switch_mode "linked")
  endif()
  set(nw_switch_where " (${NW_SWITCH_PREBUILT}, ${nw_engine_slice})")
endif()
if(NW_SWITCH AND NW_ENGINES_ON_DEMAND)
  nw_engine_loader("${NW_SWITCH_API}" nxc_ NXCore NXC_E_UNSUPPORTED)
endif()
message(STATUS "Nintendo Switch: engine ${nw_switch_mode}${nw_switch_where}")

nw_engine_loader("${NW_X360_API}" x360c_ NWX360Core X360C_E_UNSUPPORTED)

if(NW_X360)
  set(NW_X360_PREBUILT "${NWPS2_ROOT}/Vendor/Prebuilt/X360")
  if(NW_X360_FRAMEWORKS)
    if(NW_DECRYPTED_ONLY)
      message(FATAL_ERROR "NW_DECRYPTED_ONLY embeds the engine of ${NW_X360_PREBUILT}, not NW_X360_FRAMEWORKS")
    endif()
    set(NW_X360_PREBUILT "${NW_X360_FRAMEWORKS}")
  endif()
  set(NW_X360_FRAMEWORK "${NW_X360_PREBUILT}/NWX360Core.xcframework/${nw_engine_slice}/NWX360Core.framework")
  if(NOT EXISTS "${NW_X360_FRAMEWORK}/NWX360Core")
    message(FATAL_ERROR "Missing ${NW_X360_FRAMEWORK}/NWX360Core")
  endif()
  set_property(TARGET ARMSX2iOS APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${NW_X360_FRAMEWORK}")
  set_property(TARGET ARMSX2iOS PROPERTY XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES)
  message(STATUS "Xbox 360: engine embedded, opened on demand (${NW_X360_PREBUILT}, ${nw_engine_slice})")
endif()

nw_engine_loader("${NW_XBOX_API}" xboxc_ NWXboxCore XBOXC_E_UNSUPPORTED)

if(NW_XBOX)
  set(NW_XBOX_PREBUILT "${NWPS2_ROOT}/Vendor/Prebuilt/Xbox")
  if(NW_XBOX_FRAMEWORKS)
    if(NW_DECRYPTED_ONLY)
      message(FATAL_ERROR "NW_DECRYPTED_ONLY embeds the engine of ${NW_XBOX_PREBUILT}, not NW_XBOX_FRAMEWORKS")
    endif()
    set(NW_XBOX_PREBUILT "${NW_XBOX_FRAMEWORKS}")
  endif()
  set(NW_XBOX_FRAMEWORK "${NW_XBOX_PREBUILT}/NWXboxCore.xcframework/${nw_engine_slice}/NWXboxCore.framework")
  if(NOT EXISTS "${NW_XBOX_FRAMEWORK}/NWXboxCore")
    message(FATAL_ERROR "Missing ${NW_XBOX_FRAMEWORK}/NWXboxCore")
  endif()
  set_property(TARGET ARMSX2iOS APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${NW_XBOX_FRAMEWORK}")
  set_property(TARGET ARMSX2iOS PROPERTY XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES)
  message(STATUS "Xbox: engine embedded, opened on demand (${NW_XBOX_PREBUILT}, ${nw_engine_slice})")
endif()

nw_engine_loader("${NW_WIIU_API}" wiiuc_ NWWiiUCore WIIUC_E_UNSUPPORTED)

if(NW_WIIU)
  set(NW_WIIU_PREBUILT "${NWPS2_ROOT}/Vendor/Prebuilt/WiiU")
  if(NW_WIIU_FRAMEWORKS)
    if(NW_DECRYPTED_ONLY)
      message(FATAL_ERROR "NW_DECRYPTED_ONLY embeds the engine of ${NW_WIIU_PREBUILT}, not NW_WIIU_FRAMEWORKS")
    endif()
    set(NW_WIIU_PREBUILT "${NW_WIIU_FRAMEWORKS}")
  endif()
  set(NW_WIIU_FRAMEWORK "${NW_WIIU_PREBUILT}/NWWiiUCore.xcframework/${nw_engine_slice}/NWWiiUCore.framework")
  if(NOT EXISTS "${NW_WIIU_FRAMEWORK}/NWWiiUCore")
    message(FATAL_ERROR "Missing ${NW_WIIU_FRAMEWORK}/NWWiiUCore")
  endif()
  if(NW_DECRYPTED_ONLY)
    file(STRINGS "${NW_WIIU_FRAMEWORK}/Headers/wiiu_core.h" nw_wiiu_self REGEX "wiiuc_unencrypted_only")
    if(NOT nw_wiiu_self)
      message(FATAL_ERROR "NW_DECRYPTED_ONLY: ${NW_WIIU_FRAMEWORK} is not the distribution engine")
    endif()
  endif()
  set_property(TARGET ARMSX2iOS APPEND PROPERTY XCODE_EMBED_FRAMEWORKS "${NW_WIIU_FRAMEWORK}")
  set_property(TARGET ARMSX2iOS PROPERTY XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES)
  message(STATUS "Wii U: engine embedded, opened on demand (${NW_WIIU_PREBUILT}, ${nw_engine_slice})")
endif()
