# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
enable_language(Swift)
option(NW_HOST_FRONTEND "Host app provides the frontend: leave out the engine's own menus" ON)
option(NW_DECRYPTED_ONLY "Leave out firmware unpacking, PSN and PS1-for-PSP content and save encryption" OFF)
option(NW_PSP_THREAD_QOS "Engine threads at a QoS class that matches their role" ON)
option(NW_TOOLS_DEV_IMPORT "Development builds: diagnostics that never ship" OFF)
add_compile_definitions(NO_PROFILER)
option(NW_SIDELOAD_JIT "Sideload build: use the JIT when the shared code pool is ready" OFF)
option(NW_PSP_NO_PRX_DECRYPT "Leave out PSP module decryption (encrypted EBOOT/PRX files are refused)" OFF)

if(NW_SIDELOAD_JIT)
 add_compile_definitions(NW_SIDELOAD_JIT=1)
 include_directories("${CMAKE_CURRENT_LIST_DIR}/../../OpenPS2/Sources/NWJIT")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/PGO.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../OpenPS2/CMake/PrefixMap.cmake")
function(nw_embedded_psp)
 if(NOT TARGET PPSSPP)
  return()
 endif()
 get_filename_component(NW_ROOT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
 set(NW_GEN "${NW_ROOT}/Unified/Generated")
 get_target_property(NW_SOURCES PPSSPP SOURCES)
 list(FILTER NW_SOURCES EXCLUDE REGEX "ios/assets.xcassets|Launch Screen.storyboard")
 set_property(TARGET PPSSPP PROPERTY SOURCES "${NW_SOURCES}")
 target_sources(PPSSPP PRIVATE
  "${NW_GEN}/NWOpenPlayer.mm" "${NW_GEN}/NWPSPNativeSettings.mm"
  "${NW_GEN}/NWOpenOCR.swift" "${NW_ROOT}/Generated/NWGameTextRecognition.swift" "${NW_ROOT}/Generated/NWStudyTextGeometry.swift"
  "${NW_GEN}/ControllerSupport.swift" "${NW_GEN}/NWOpenWordDetails.swift"
  "${NW_GEN}/NWPSPSettings.swift" "${NW_ROOT}/Generated/NWJapaneseStudyText.swift"
  "${NW_ROOT}/Generated/ControllerLayout.swift" "${NW_GEN}/NWArchive.m")
 if(NW_SIDELOAD_JIT)
  target_sources(PPSSPP PRIVATE "${NW_ROOT}/Unified/NWJITClient.cpp")
  target_link_options(PPSSPP PRIVATE "LINKER:-exported_symbol,_NWPSPInstallJITPool" "LINKER:-exported_symbol,_NWPSPUsesJIT")
 endif()
 if(NW_HOST_FRONTEND)
  get_target_property(NW_SOURCES PPSSPP SOURCES)
  list(FILTER NW_SOURCES EXCLUDE REGEX "/NWPSPNativeSettings\\.mm$|/NWPSPSettings\\.swift$")
  set_property(TARGET PPSSPP PROPERTY SOURCES "${NW_SOURCES}")
  get_target_property(NW_UI_SOURCES ppsspp_ui SOURCES)
  list(FILTER NW_UI_SOURCES EXCLUDE REGEX "^(ImDebugger/[^/]+|Settings/[^/]+|AdhocServerScreen|ControlMappingScreen|CustomButtonMappingScreen|CwCheatScreen|DevScreens|DeveloperSettingsPages|DisplayLayoutScreen|DriverManagerScreen|FirmwareScreen|GPUDriverTestScreen|GameBrowser|GameButton|GamePacker|GameScreen|GameSettingsScreen|IAPScreen|InstallPkgScreen|InstallUpdateScreen|InstallZipScreen|JitCompareScreen|JoystickHistoryView|LoadStateConfirmScreen|MainScreen|MemStickScreen|PauseScreen|ProfilerDraw|RemoteISOScreen|ReportScreen|SavedataScreen|SettingsPage|SettingsPagesDialogScreen|ShareFiles|StorageTestScreen|Store|SystemInfoScreen|TiltAnalogSettingsScreen|TouchControlLayoutScreen|TouchControlVisibilityScreen|UploadScreen|VisualMappingScreen)\\.(cpp|h)$")
  set_property(TARGET ppsspp_ui PROPERTY SOURCES "${NW_UI_SOURCES}")
  target_sources(ppsspp_ui PRIVATE "${NW_ROOT}/Unified/NWPSPHostScreen.cpp")
  target_compile_definitions(PPSSPP PRIVATE NW_HOST_FRONTEND=1)
  target_compile_definitions(ppsspp_ui PRIVATE NW_HOST_FRONTEND=1)
  set_property(SOURCE "${NW_ROOT}/Vendor/ppsspp/Core/Util/PSARUnpack.cpp" "${NW_ROOT}/Vendor/ppsspp/Core/System.cpp"
   "${NW_ROOT}/Vendor/ppsspp/Core/Config.cpp" "${NW_ROOT}/Vendor/ppsspp/Core/HLE/sceFont.cpp" "${NW_ROOT}/Vendor/ppsspp/Core/Reporting.cpp"
   "${NW_ROOT}/Vendor/ppsspp/Core/Dialog/SavedataParam.cpp"
   TARGET_DIRECTORY Core APPEND PROPERTY COMPILE_DEFINITIONS NW_HOST_FRONTEND=1)
 endif()
 if(NW_PSP_NO_PRX_DECRYPT)
  set_property(SOURCE "${NW_ROOT}/Vendor/ppsspp/Core/ELF/PrxDecrypter.cpp" TARGET_DIRECTORY Core APPEND PROPERTY
   COMPILE_DEFINITIONS NW_PSP_NO_PRX_DECRYPT=1)
 endif()
 if(NW_DECRYPTED_ONLY)
  target_compile_definitions(Core PRIVATE NW_DECRYPTED_ONLY=1)
  get_target_property(NW_KIRK_SOURCES kirk SOURCES)
  list(FILTER NW_KIRK_SOURCES EXCLUDE REGEX "(^|/)amctrl\\.c$")
  set_property(TARGET kirk PROPERTY SOURCES "${NW_KIRK_SOURCES}")
  target_compile_definitions(PPSSPP PRIVATE NW_DECRYPTED_ONLY=1)
  target_compile_definitions(ppsspp_ui PRIVATE NW_DECRYPTED_ONLY=1)
 endif()
 if(NW_PSP_THREAD_QOS)
  set_property(SOURCE "${NW_ROOT}/Vendor/ppsspp/Common/Thread/ThreadUtil.cpp"
   TARGET_DIRECTORY Common APPEND PROPERTY COMPILE_DEFINITIONS NW_PSP_THREAD_QOS=1)
 endif()
 if(NW_TOOLS_DEV_IMPORT)
  target_sources(PPSSPP PRIVATE "${NW_ROOT}/Unified/NWPSPThreadLog.mm")
  set_source_files_properties("${NW_ROOT}/Unified/NWPSPThreadLog.mm" PROPERTIES COMPILE_FLAGS "-fobjc-arc")
 endif()
 set_source_files_properties("${NW_GEN}/NWOpenPlayer.mm" "${NW_GEN}/NWPSPNativeSettings.mm" PROPERTIES COMPILE_FLAGS "-fobjc-arc")
 target_include_directories(PPSSPP PRIVATE "${NW_GEN}" "${NW_ROOT}/Unified" "${CMAKE_BINARY_DIR}/lib/Release/NWPSPEngine.framework/Headers")
 target_compile_definitions(PPSSPP PRIVATE NW_UNIFIED_ENGINE=1)
 set_property(SOURCE "${NW_ROOT}/Vendor/ppsspp/Core/Instance.cpp"
  TARGET_DIRECTORY Core APPEND PROPERTY COMPILE_DEFINITIONS NW_UNIFIED_ENGINE=1)
 foreach(NW_RUNTIME_TARGET PPSSPP ppsspp_ui GPU)
  if(TARGET ${NW_RUNTIME_TARGET})
   target_compile_definitions(${NW_RUNTIME_TARGET} PRIVATE NW_WAYFINDER_PRESENTATION=1)
   target_include_directories(${NW_RUNTIME_TARGET} PRIVATE "${NW_ROOT}/Sources")
  endif()
 endforeach()
 target_link_options(PPSSPP PRIVATE "LINKER:-exported_symbols_list,${NW_ROOT}/Unified/Exports.txt" "LINKER:-dead_strip" "-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const" "-Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring" "-Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab")
 if(IOS_PLATFORM STREQUAL "SIMULATOR")
  set(NW_SLICE ios-arm64-simulator)
 else()
  set(NW_SLICE ios-arm64)
 endif()
 target_include_directories(PPSSPP PRIVATE "${NW_ROOT}/Vendor/NWArchive.xcframework/${NW_SLICE}/Headers")
 target_link_libraries(PPSSPP "${NW_ROOT}/Vendor/NWArchive.xcframework/${NW_SLICE}/libarchive.a" "${NW_ROOT}/Vendor/NWLZMA.xcframework/${NW_SLICE}/liblzma.a" "-lbz2" "-lz" "-framework Vision" "-framework SafariServices" "-framework WebKit" "-framework Security")
 set_target_properties(PPSSPP PROPERTIES FRAMEWORK TRUE FRAMEWORK_VERSION A
  OUTPUT_NAME NWPSPEngine MACOSX_FRAMEWORK_IDENTIFIER com.nihongowayfinder.engine.psp
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER com.nihongowayfinder.engine.psp
  XCODE_ATTRIBUTE_SWIFT_VERSION 5.0 XCODE_ATTRIBUTE_SWIFT_OPTIMIZATION_LEVEL "-O"
  XCODE_ATTRIBUTE_OTHER_SWIFT_FLAGS "-O -target-cpu apple-a12"
  XCODE_ATTRIBUTE_SWIFT_MODULE_NAME NWPSPModule XCODE_ATTRIBUTE_PRODUCT_MODULE_NAME NWPSPModule
  XCODE_ATTRIBUTE_SWIFT_OBJC_INTERFACE_HEADER_NAME NWPSPModule-Swift.h
  XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT dwarf XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS NO
  XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET 18.0 XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO
  XCODE_ATTRIBUTE_LD_DYLIB_INSTALL_NAME "@rpath/NWPSPEngine.framework/NWPSPEngine"
  INSTALL_NAME_DIR "@rpath" BUILD_WITH_INSTALL_NAME_DIR TRUE)
 add_custom_command(TARGET PPSSPP POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_BINARY_DIR}/assets" "$<TARGET_BUNDLE_DIR:PPSSPP>/assets"
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_BUNDLE_DIR:PPSSPP>/assets/debugger" "$<TARGET_BUNDLE_DIR:PPSSPP>/assets/upload")
 if(NW_HOST_FRONTEND)
  add_custom_command(TARGET PPSSPP POST_BUILD
   COMMAND "${CMAKE_COMMAND}" -E chdir "$<TARGET_BUNDLE_DIR:PPSSPP>/assets" "${CMAKE_COMMAND}" -E rm -f
    sfx_back.wav sfx_select.wav sfx_confirm.wav sfx_toggle_on.wav sfx_toggle_off.wav
    sfx_achievement_unlocked.wav sfx_leaderbord_submitted.wav font_atlas.zim font_atlas.meta
    Roboto_Condensed-Regular.ttf Roboto_Condensed-Bold.ttf Roboto_Condensed-Italic.ttf Roboto_Condensed-Light.ttf
    Roboto_SemiCondensed-Regular.ttf Roboto_SemiCondensed-Bold.ttf Roboto_SemiCondensed-Italic.ttf
    Roboto_SemiCondensed-Light.ttf Inconsolata-Regular.ttf)
 endif()
 target_compile_options(PPSSPP PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-g0>" "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-mcpu=apple-a12>")
endfunction()
cmake_language(DEFER CALL nw_embedded_psp)
