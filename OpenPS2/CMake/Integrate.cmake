# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NOT TARGET ARMSX2iOS)
  return()
endif()
get_filename_component(NWPS2_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NW_NATIVE_METAL_LIBRARIES)
  if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(nw_native_sdk iphonesimulator)
  else()
    set(nw_native_sdk iphoneos)
  endif()
  foreach(version 3 4)
    set(native_lib "${NW_NATIVE_METAL_LIBRARIES}/${nw_native_sdk}/NWMetal${version}.metallib")
    if(NOT EXISTS "${native_lib}")
      message(FATAL_ERROR "Missing native comparison library ${native_lib}")
    endif()
    target_sources(ARMSX2iOS PRIVATE "${native_lib}")
    set_source_files_properties("${native_lib}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  endforeach()
endif()
nw_apply_apple_thread_qos(ARMSX2iOS)
target_link_options(ARMSX2iOS PRIVATE "-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const" "-Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring" "-Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab")
option(NW_PLAYER_DEVELOPMENT_JIT "Enable debugger-assisted JIT in development-signed iOS builds" OFF)
option(NW_IOS_STATIC_EXECUTION "Exclude development-JIT APIs and executable allocations" ON)
option(NW_NOJIT_MTVU_INTERPRETER "Experimental VU1 interpreter worker" OFF)
option(NW_NOJIT_VU_THINLTO "Selective static cross-file optimization of VU and exact FPU" OFF)
if(NW_NOJIT_VU_THINLTO)
  target_link_options(ARMSX2iOS PRIVATE -flto=thin -O3 -flto-jobs=2)
endif()
if(NW_PLAYER_DEVELOPMENT_JIT AND NW_IOS_STATIC_EXECUTION)
  message(FATAL_ERROR "Development JIT must explicitly select NW_IOS_STATIC_EXECUTION=OFF in both the core and host builds")
endif()
target_compile_definitions(ARMSX2iOS PRIVATE
  NW_PLAYER_DEVELOPMENT_JIT=$<BOOL:${NW_PLAYER_DEVELOPMENT_JIT}>
  NW_NOJIT_MTVU_INTERPRETER=$<BOOL:${NW_NOJIT_MTVU_INTERPRETER}>
  NW_IOS_STATIC_EXECUTION=$<BOOL:${NW_IOS_STATIC_EXECUTION}>)
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWJIT.mm" "${NWPS2_ROOT}/Sources/NWJITSettings.swift")
set_source_files_properties("${NWPS2_ROOT}/Sources/NWJIT.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
get_target_property(NWPS2_SOURCES ARMSX2iOS SOURCES)
option(NW_PLAYER_SHELL "Wayfinder Play's own interface instead of the upstream iOS frontend" ON)
if(NW_PLAYER_SHELL)
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_SHELL_CONTROLLERS")
  list(FILTER NWPS2_SOURCES EXCLUDE REGEX "/platforms/ios/Swift/.*\\.swift$")
  set(NWPS2_UI_SOURCES
    "${NWPS2_ROOT}/Shell/ShellHost.swift" "${NWPS2_ROOT}/Shell/ShellState.swift" "${NWPS2_ROOT}/Shell/ShellRoot.swift"
    "${NWPS2_ROOT}/Shell/ShellLibrary.swift" "${NWPS2_ROOT}/Shell/ShellDiscProbe.swift" "${NWPS2_ROOT}/Shell/ShellComputerProbe.swift" "${NWPS2_ROOT}/Shell/ShellComputerKeyboard.swift" "${NWPS2_ROOT}/Shell/ShellComputerSettings.swift" "${NWPS2_ROOT}/Shell/ShellImportProbe.swift" "${NWPS2_ROOT}/Shell/ShellImportRouting.swift" "${NWPS2_ROOT}/Shell/ShellHomebrew.swift" "${NWPS2_ROOT}/Shell/ShellGame.swift" "${NWPS2_ROOT}/Shell/ShellPad.swift" "${NWPS2_ROOT}/Shell/ShellPadSizes.swift" "${NWPS2_ROOT}/Shell/ShellPadLegends.swift" "${NWPS2_ROOT}/Shell/ShellPadProfiles.swift"
    "${NWPS2_ROOT}/Shell/ShellStateFiles.swift" "${NWPS2_ROOT}/Shell/ShellPlayClock.swift" "${NWPS2_ROOT}/Shell/ShellManualSlots.swift" "${NWPS2_ROOT}/Shell/ShellStateCheck.swift" "${NWPS2_ROOT}/Shell/ShellStateFolders.swift" "${NWPS2_ROOT}/Shell/ShellCovers.swift" "${NWPS2_ROOT}/Shell/ShellBackupChoice.swift" "${NWPS2_ROOT}/Shell/ShellVibration.swift" "${NWPS2_ROOT}/Shell/ShellPause.swift" "${NWPS2_ROOT}/Shell/ShellSettings.swift" "${NWPS2_ROOT}/Shell/ShellLicenseData.swift" "${NWPS2_ROOT}/Shell/ShellSettingsKit.swift" "${NWPS2_ROOT}/Shell/ShellGraphicsBackend.swift" "${NWPS2_ROOT}/Shell/ShellEngineMessage.swift" "${NWPS2_ROOT}/Shell/ShellPS2Advanced.swift" "${NWPS2_ROOT}/Shell/ShellPSPSettings.swift"
    "${NWPS2_ROOT}/Shell/ShellStudy.swift" "${NWPS2_ROOT}/Shell/ShellConventions.swift" "${NWPS2_ROOT}/Shell/ShellTheme.swift" "${NWPS2_ROOT}/Shell/ShellCheats.swift" "${NWPS2_ROOT}/Shell/ShellControls.swift" "${NWPS2_ROOT}/Shell/ShellStudyOpening.swift" "${NWPS2_ROOT}/Shell/ShellStudyOpeningPro.swift" "${NWPS2_ROOT}/Shell/ShellUnified.swift" "${NWPS2_ROOT}/Shell/ShellRetroPack.swift" "${NWPS2_ROOT}/Shell/ShellAmbient.swift" "${NWPS2_ROOT}/Shell/ShellBrandIntro.swift" "${NWPS2_ROOT}/Shell/ShellFrameGen.swift" "${NWPS2_ROOT}/Shell/ShellEmujiBIOS.swift" "${NWPS2_ROOT}/Shell/ShellPlatform.swift" "${NWPS2_ROOT}/Shell/ShellKeyboardPad.swift"
    "${NWPS2_ROOT}/Shell/ShellSession.swift" "${NWPS2_ROOT}/Shell/ShellSessionScreen.swift" "${NWPS2_ROOT}/Shell/ShellFastForward.swift" "${NWPS2_ROOT}/Shell/ShellExternal.swift" "${NWPS2_ROOT}/Shell/ShellThermal.swift" "${NWPS2_ROOT}/Shell/ShellLoad.swift" "${NWPS2_ROOT}/Shell/ShellPSPSession.swift" "${NWPS2_ROOT}/Shell/ShellPausePreview.swift" "${NWPS2_ROOT}/Shell/ShellTour.swift"
    "${NWPS2_ROOT}/Shell/ShellLounge.swift" "${NWPS2_ROOT}/Shell/ShellLoungeArt.swift" "${NWPS2_ROOT}/Shell/ShellLoungeInput.swift" "${NWPS2_ROOT}/Shell/ShellLoungeShelf.swift" "${NWPS2_ROOT}/Shell/ShellGameArt.swift"
    "${NWPS2_ROOT}/Shell/ShellLibraryCatalog.swift" "${NWPS2_ROOT}/Shell/ShellBulkActions.swift" "${NWPS2_ROOT}/Shell/ShellWhatsNew.swift" "${NWPS2_ROOT}/Shell/ShellNotice.swift" "${NWPS2_ROOT}/Shell/ShellDemos.swift" "${NWPS2_ROOT}/Shell/ShellNovel.swift"
    "${NWPS2_ROOT}/Shell/ShellSaveZip.swift" "${NWPS2_ROOT}/Shell/ShellSaveFormat.swift" "${NWPS2_ROOT}/Shell/ShellScanStore.swift" "${NWPS2_ROOT}/Shell/ShellSaveVault.swift"
    "${NWPS2_ROOT}/Shell/ShellPS2MemoryCard.swift" "${NWPS2_ROOT}/Shell/ShellSaveConsoles.swift" "${NWPS2_ROOT}/Shell/ShellSavesView.swift"
    "${NWPS2_ROOT}/Shell/Compat/NWPS2Host.swift" "${NWPS2_ROOT}/Shell/Compat/NWPlayerLibrary.swift" "${NWPS2_ROOT}/Shell/Compat/NWPS2Files.swift")
else()
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWImportedEngineSettings.swift")
  list(FILTER NWPS2_SOURCES EXCLUDE REGEX "Swift/App/RootView.swift$")
  list(FILTER NWPS2_SOURCES EXCLUDE REGEX "Swift/Gameplay/GameScreenView.swift$|Swift/Controls/GamepadSettingsView.swift$")
  set(NWPS2_UI_SOURCES
    "${NWPS2_ROOT}/Generated/WayfinderRootView.swift" "${NWPS2_ROOT}/Generated/WayfinderGameScreenView.swift"
    "${NWPS2_ROOT}/Generated/WayfinderPauseView.swift" "${NWPS2_ROOT}/Generated/WayfinderGamepadSettingsView.swift"
    "${NWPS2_ROOT}/Sources/NWPS2Host.swift" "${NWPS2_ROOT}/Sources/NWPlayerLibrary.swift" "${NWPS2_ROOT}/Sources/NWPS2Files.swift")
endif()
list(FILTER NWPS2_SOURCES EXCLUDE REGEX "/bin/resources/fonts/Twemoji\\.Mozilla\\.ttf$|/bin/resources/sounds/|/app/src/main/res/raw/[^/]+$")
set_property(TARGET ARMSX2iOS PROPERTY SOURCES "${NWPS2_SOURCES}")
target_sources(ARMSX2iOS PRIVATE
  ${NWPS2_UI_SOURCES}
  "${NWPS2_ROOT}/Sources/NWPS2Study.mm"
  "${NWPS2_ROOT}/Generated/NWOpenStudy.mm"
  "${NWPS2_ROOT}/Generated/NWOpenOCR.swift"
  "${NWPS2_ROOT}/Generated/NWOpenWordDetails.swift"
  "${NWPS2_ROOT}/Generated/NWJapaneseStudyText.swift"
  "${NWPS2_ROOT}/Generated/NWGameTextRecognition.swift"
  "${NWPS2_ROOT}/Generated/NWStudyTextGeometry.swift")
option(NW_TOOLS_DEV_IMPORT "Development builds: import test study content from Documents" OFF)
option(NW_PLAYER_DEV_STUDY_SERVICE "Development builds: fall back to the private study service on a Mac" OFF)
if(NW_TOOLS_DEV_IMPORT)
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_TOOLS_DEV_IMPORT")
endif()
if(NW_HALF_RENDER)
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_HALF_RENDER")
endif()
if(NW_HALF_RENDER AND NW_HALF_RENDER_GS)
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_HALF_RENDER_GS")
endif()
if(NW_PLAYER_DEV_STUDY_SERVICE)
  set_source_files_properties("${NWPS2_ROOT}/Generated/NWOpenStudy.mm" PROPERTIES COMPILE_DEFINITIONS "NW_PLAYER_DEV_STUDY_SERVICE=1")
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_STUDY_LEGACY_OVERLAY")
endif()
if(EXISTS "${ARMSX2_CORE_DIR}/CMakeCache.txt")
  load_cache("${ARMSX2_CORE_DIR}" READ_WITH_PREFIX NWCORE_ NW_EMUJI_BIOS NW_HALF_RENDER NW_HALF_RENDER_GS)
endif()
if(NWCORE_NW_EMUJI_BIOS)
  set_property(SOURCE "${CMAKE_SOURCE_DIR}/Bridge/ARMSX2Bridge+VM.mm" APPEND PROPERTY COMPILE_DEFINITIONS NW_EMUJI_BIOS=1)
endif()
if(NWCORE_NW_HALF_RENDER AND NWCORE_NW_HALF_RENDER_GS)
  set_property(SOURCE "${CMAKE_SOURCE_DIR}/Bridge/ARMSX2Bridge+VM.mm" APPEND PROPERTY COMPILE_DEFINITIONS NW_HALF_RENDER=1 NW_HALF_RENDER_GS=1)
endif()
set_source_files_properties("${NWPS2_ROOT}/Sources/NWPS2Study.mm" "${NWPS2_ROOT}/Generated/NWOpenStudy.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources" "${NWPS2_ROOT}/Generated")
target_link_libraries(ARMSX2iOS PRIVATE "-framework Vision" "-framework SafariServices" "-framework WebKit")
set_target_properties(ARMSX2iOS PROPERTIES
 XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${NWPS2_ROOT}/Generated/Wayfinder-Bridging-Header.h"
 XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "WayfinderIcon")
foreach(NWRESOURCE WayfinderCompass.png GPL-3.0.txt WayfinderAssets.xcassets)
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/${NWRESOURCE}")
  set_source_files_properties("${NWPS2_ROOT}/Resources/${NWRESOURCE}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endforeach()
file(GLOB_RECURSE NWDEMO_FILES RELATIVE "${NWPS2_ROOT}/Resources" "${NWPS2_ROOT}/Resources/Demos/*")
if(NOT NW_SWITCH)
  list(FILTER NWDEMO_FILES EXCLUDE REGEX "^Demos/Switch/")
endif()
foreach(NWDEMO ${NWDEMO_FILES})
  get_filename_component(NWDEMO_DIR "${NWDEMO}" DIRECTORY)
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/${NWDEMO}")
  set_source_files_properties("${NWPS2_ROOT}/Resources/${NWDEMO}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/${NWDEMO_DIR}")
endforeach()
foreach(NWRESOURCE SourceSerif4-Regular.ttf SourceSerif4-OFL.txt)
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/Fonts/${NWRESOURCE}")
  set_source_files_properties("${NWPS2_ROOT}/Resources/Fonts/${NWRESOURCE}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endforeach()
option(NW_SIDELOAD_JIT "Sideload IPA: JIT through the debugging tool, Ko-fi instead of in-app contributions" OFF)
if(EXISTS "${NWPS2_ROOT}/Shell/Donations/ShellDonations.swift" AND NOT NW_SIDELOAD_JIT)
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Shell/Donations/ShellDonations.swift")
  target_compile_options(ARMSX2iOS PRIVATE "$<$<COMPILE_LANGUAGE:Swift>:-DNW_DONATIONS>")
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_DONATIONS")
endif()
foreach(NWRESOURCE BrandEmblem.png BrandJingle.m4a BrandLettering.txt LICENSE-BrandIntro.txt)
  if(EXISTS "${NWPS2_ROOT}/Resources/BrandIntro/${NWRESOURCE}")
    target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/BrandIntro/${NWRESOURCE}")
    set_source_files_properties("${NWPS2_ROOT}/Resources/BrandIntro/${NWRESOURCE}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  endif()
endforeach()
if(NW_SIDELOAD_JIT)
  if(NOT NW_DECRYPTED_ONLY)
    message(FATAL_ERROR "NW_SIDELOAD_JIT is a release flavour: it requires NW_DECRYPTED_ONLY")
  endif()
  target_sources(ARMSX2iOS PRIVATE
    "${NWPS2_ROOT}/Sources/NWJIT/NWJITPool.cpp" "${NWPS2_ROOT}/Sources/NWJIT/NWSigningCaps.cpp"
    "${NWPS2_ROOT}/Sources/NWJIT/NWSideloadJIT.mm" "${NWPS2_ROOT}/Shell/ShellSideload.swift"
    "${NWPS2_ROOT}/Resources/Sideload.xcstrings")
  set_source_files_properties("${NWPS2_ROOT}/Sources/NWJIT/NWSideloadJIT.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  set_source_files_properties("${NWPS2_ROOT}/Resources/Sideload.xcstrings" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  foreach(NWNOTICE LICENSE-Recompilers.txt LICENSE-xbyak_aarch64.txt)
    target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/Sideload/${NWNOTICE}")
    set_source_files_properties("${NWPS2_ROOT}/Resources/Sideload/${NWNOTICE}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  endforeach()
  target_include_directories(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWJIT")
  target_compile_definitions(ARMSX2iOS PRIVATE NW_SIDELOAD_JIT=1)
  target_compile_options(ARMSX2iOS PRIVATE "$<$<COMPILE_LANGUAGE:Swift>:-DNW_SIDELOAD_JIT>")
  set_property(TARGET ARMSX2iOS APPEND_STRING PROPERTY XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS " NW_SIDELOAD_JIT")
  add_custom_command(TARGET ARMSX2iOS POST_BUILD
    COMMAND /usr/libexec/PlistBuddy -c "Delete :LSApplicationQueriesSchemes" "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Info.plist" || true
    COMMAND /usr/libexec/PlistBuddy -c "Add :LSApplicationQueriesSchemes array" -c "Add :LSApplicationQueriesSchemes:0 string stikdebug"
      "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Info.plist")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/DecryptedOnly.cmake")
set_target_properties(ARMSX2iOS PROPERTIES XCODE_ATTRIBUTE_MTL_HEADER_SEARCH_PATHS "\"${ARMSX2_ROOT}/pcsx2/GS/Renderers/Metal\" \"${ARMSX2_ROOT}/3rdparty/include\"")
set_target_properties(ARMSX2iOS PROPERTIES
 XCODE_ATTRIBUTE_SWIFT_OPTIMIZATION_LEVEL "$<IF:$<CONFIG:Debug>,-Onone,-Osize>"
 XCODE_ATTRIBUTE_SWIFT_COMPILATION_MODE "$<IF:$<CONFIG:Debug>,incremental,wholemodule>"
 XCODE_ATTRIBUTE_OTHER_SWIFT_FLAGS "$(inherited) -target-cpu apple-a12 -Xfrontend -warn-long-expression-type-checking=500 ${NW_SWIFT_PREFIX_MAP}")
add_custom_command(TARGET ARMSX2iOS POST_BUILD COMMAND ${CMAKE_COMMAND} -E rm -f
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/ui_audio/default/library_music.m4a"
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/ui_audio/default/pause_music.mp3"
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/fonts/Twemoji.Mozilla.ttf")
add_custom_command(TARGET ARMSX2iOS POST_BUILD COMMAND ${CMAKE_COMMAND} -E rm -rf
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/ui_audio" "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/sounds")
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Generated/NWArchive.m")
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWPlayerIncoming.swift")
get_filename_component(NW_PSP_ROOT "${NWPS2_ROOT}/../OpenPlayer" ABSOLUTE)
if(NW_SIDELOAD_JIT)
 set(NW_PSP_VARIANT "-Sideload")
else()
 set(NW_PSP_VARIANT "")
endif()
if(ARMSX2_REAL_DEVICE)
 set(NW_PSP_PRODUCTS "${NW_PSP_ROOT}/Build/Embedded-Device${NW_PSP_VARIANT}/lib/Release")
else()
 set(NW_PSP_PRODUCTS "${NW_PSP_ROOT}/Build/Embedded-Simulator${NW_PSP_VARIANT}/lib/Release")
endif()
if(NW_DECRYPTED_ONLY AND NOT EXISTS "${NW_PSP_PRODUCTS}/NWPSPEngine.framework")
 message(FATAL_ERROR "Missing ${NW_PSP_PRODUCTS}/NWPSPEngine.framework (OpenPlayer/Unified/build.py --decrypted-only off)")
endif()
set(NW_PSP_FRAMEWORK "${NW_PSP_PRODUCTS}/NWPSPEngine.framework")
target_include_directories(ARMSX2iOS PRIVATE "${NW_PSP_ROOT}/Unified")
target_link_libraries(ARMSX2iOS PRIVATE "${NW_PSP_FRAMEWORK}/NWPSPEngine")
set_target_properties(ARMSX2iOS PROPERTIES
 XCODE_EMBED_FRAMEWORKS "${NW_PSP_FRAMEWORK}"
 XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES
 XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "$(inherited) @executable_path/Frameworks")
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWArchiveTree.m")
set_source_files_properties("${NWPS2_ROOT}/Generated/NWArchive.m" "${NWPS2_ROOT}/Sources/NWArchiveTree.m" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
if(ARMSX2_REAL_DEVICE)
 set(NWARCHIVE_SLICE ios-arm64)
else()
 set(NWARCHIVE_SLICE ios-arm64-simulator)
endif()
target_include_directories(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Vendor/libarchive/libarchive")
target_link_libraries(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Vendor/NWArchive.xcframework/${NWARCHIVE_SLICE}/libarchive.a" "${NWPS2_ROOT}/Vendor/NWLZMA.xcframework/${NWARCHIVE_SLICE}/liblzma.a" "-lz" "-lbz2")
foreach(NWNOTICE libarchive-BSD.txt XZ-0BSD.txt)
 target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/${NWNOTICE}")
 set_source_files_properties("${NWPS2_ROOT}/Resources/${NWNOTICE}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endforeach()
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Resources/Privacy/PrivacyInfo.xcprivacy")
set_source_files_properties("${NWPS2_ROOT}/Resources/Privacy/PrivacyInfo.xcprivacy" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_custom_command(TARGET ARMSX2iOS POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Licenses"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${NWPS2_ROOT}/Resources/Licenses" "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Licenses"
  COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Licenses/components.json")
if(NOT NW_SWITCH)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_custom_command(TARGET ARMSX2iOS POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${NWPS2_ROOT}/Tools/variant.py" prune-licenses "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/Licenses")
endif()
file(GLOB NW_METAL_SOURCES "${NWPS2_ROOT}/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal/*.metal")
set(NW_METAL_DEPENDENCY_FILES)
foreach(NW_METAL_SOURCE IN LISTS NW_METAL_SOURCES)
  get_filename_component(NW_METAL_NAME "${NW_METAL_SOURCE}" NAME_WE)
  list(APPEND NW_METAL_DEPENDENCY_FILES "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/${NW_METAL_NAME}.dat")
endforeach()
if(NW_METAL_DEPENDENCY_FILES)
  add_custom_command(TARGET ARMSX2iOS POST_BUILD COMMAND ${CMAKE_COMMAND} -E rm -f ${NW_METAL_DEPENDENCY_FILES})
endif()
set_target_properties(ARMSX2iOS PROPERTIES
  "XCODE_ATTRIBUTE_MTL_COMPILER_FLAGS[sdk=iphoneos*]" "-target air64-apple-ios26.0"
  "XCODE_ATTRIBUTE_MTL_COMPILER_FLAGS[sdk=iphonesimulator*]" "-target air64-apple-ios26.0-simulator"
  "XCODE_ATTRIBUTE_MTLLINKER_FLAGS[sdk=iphoneos*]" "-target air64-apple-ios26.0"
  "XCODE_ATTRIBUTE_MTLLINKER_FLAGS[sdk=iphonesimulator*]" "-target air64-apple-ios26.0-simulator")
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  set(nw_shaders18_sdk iphonesimulator)
  set(nw_shaders18_target air64-apple-ios18.0-simulator)
else()
  set(nw_shaders18_sdk iphoneos)
  set(nw_shaders18_target air64-apple-ios18.0)
endif()
set(nw_shaders18_dir "${CMAKE_CURRENT_BINARY_DIR}/NWShaders18")
file(GLOB nw_shaders18_headers "${NWPS2_ROOT}/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal/*.h")
set(nw_shaders18_air)
foreach(NW_METAL_SOURCE IN LISTS NW_METAL_SOURCES)
  get_filename_component(NW_METAL_NAME "${NW_METAL_SOURCE}" NAME_WE)
  add_custom_command(OUTPUT "${nw_shaders18_dir}/${NW_METAL_NAME}.air"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${nw_shaders18_dir}"
    COMMAND xcrun -sdk ${nw_shaders18_sdk} metal -c -target ${nw_shaders18_target}
            -I "${NWPS2_ROOT}/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal" -I "${NWPS2_ROOT}/Vendor/ARMSX2/3rdparty/include"
            -fmetal-math-mode=fast -fmetal-math-fp32-functions=fast
            "${NW_METAL_SOURCE}" -o "${nw_shaders18_dir}/${NW_METAL_NAME}.air"
    DEPENDS "${NW_METAL_SOURCE}" ${nw_shaders18_headers} VERBATIM)
  list(APPEND nw_shaders18_air "${nw_shaders18_dir}/${NW_METAL_NAME}.air")
endforeach()
add_custom_command(OUTPUT "${nw_shaders18_dir}/NWShaders18.metallib"
  COMMAND xcrun -sdk ${nw_shaders18_sdk} metal -target ${nw_shaders18_target} ${nw_shaders18_air}
          -o "${nw_shaders18_dir}/NWShaders18.metallib"
  DEPENDS ${nw_shaders18_air} VERBATIM)
target_sources(ARMSX2iOS PRIVATE "${nw_shaders18_dir}/NWShaders18.metallib")
set_source_files_properties("${nw_shaders18_dir}/NWShaders18.metallib" PROPERTIES GENERATED TRUE MACOSX_PACKAGE_LOCATION Resources)
get_target_property(nw_mobile_sources ARMSX2iOS SOURCES)
list(FILTER nw_mobile_sources EXCLUDE REGEX "/RedumpDatabase\\.yaml$")
set_property(TARGET ARMSX2iOS PROPERTY SOURCES "${nw_mobile_sources}")
add_custom_command(TARGET ARMSX2iOS POST_BUILD COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/RedumpDatabase.yaml")
add_custom_command(TARGET ARMSX2iOS POST_BUILD COMMAND ${CMAKE_COMMAND} -E rm -rf
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/shaders/presets" "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/shaders/armsx2-tracer"
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/shaders/ATTRIBUTION.md" "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/shaders/vulkan"
  "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/shaders/opengl")
set(NW_ARMSX2_IOS_ASSETS "${NWPS2_ROOT}/Vendor/ARMSX2/platforms/ios/assets")
file(GLOB NW_ARMSX2_ARTWORK
  "${NW_ARMSX2_IOS_ASSETS}/app_icons/*.png" "${NW_ARMSX2_IOS_ASSETS}/app_icons/alternate_app_icons/*.png" "${NW_ARMSX2_IOS_ASSETS}/app_icons/alternate_app_icons/exports/*.png" "${NW_ARMSX2_IOS_ASSETS}/app_icons/alternate_app_icons/previews/*.png"
  "${NW_ARMSX2_IOS_ASSETS}/Assets.xcassets/AppIcon.appiconset/icon-*.png"
  "${NW_ARMSX2_IOS_ASSETS}/controller_icons/*.png"
  "${NW_ARMSX2_IOS_ASSETS}/video/boot_intro.mp4"
  "${NW_ARMSX2_IOS_ASSETS}/resources/*.armsx2-theme.json")
set(NW_ARMSX2_ARTWORK_IN_BUNDLE "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/controller_skins")
foreach(NW_ART IN LISTS NW_ARMSX2_ARTWORK)
  get_filename_component(NW_ART_NAME "${NW_ART}" NAME)
  list(APPEND NW_ARMSX2_ARTWORK_IN_BUNDLE "$<TARGET_BUNDLE_DIR:ARMSX2iOS>/${NW_ART_NAME}")
endforeach()
add_custom_command(TARGET ARMSX2iOS POST_BUILD COMMAND ${CMAKE_COMMAND} -E rm -rf ${NW_ARMSX2_ARTWORK_IN_BUNDLE})

target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWImportStatusView.swift")
target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Sources/NWPlayerPaths.swift" "${NWPS2_ROOT}/Sources/NWStorageMigration.swift" "${NWPS2_ROOT}/Sources/NWTransfer.swift" "${NWPS2_ROOT}/Sources/NWVitaGames.swift" "${NWPS2_ROOT}/Sources/NWSettingsFile.swift")
if(NW_PLAYER_SHELL)
  target_sources(ARMSX2iOS PRIVATE "${NWPS2_ROOT}/Shell/ShellTransfer.swift")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../UnifiedLauncher/Native/Integrate.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/Vita.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Dolphin.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Switch.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Compress.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/AirPlayStream.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/EmujiUpscale.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Diagnostics.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Turbo.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/DocumentTypes.cmake")
if(NOT NW_SWITCH)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  get_target_property(nw_catalog_sources ARMSX2iOS SOURCES)
  foreach(nw_catalog "${CMAKE_SOURCE_DIR}/assets/resources/Localizable.xcstrings" "${NWPS2_ROOT}/Resources/InfoPlist.xcstrings")
    get_filename_component(nw_catalog_name "${nw_catalog}" NAME)
    set(nw_catalog_copy "${CMAKE_CURRENT_BINARY_DIR}/WithoutSwitch/${nw_catalog_name}")
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${NWPS2_ROOT}/Tools/variant.py" strip-strings "${nw_catalog}" "${nw_catalog_copy}" RESULT_VARIABLE nw_catalog_rc)
    if(nw_catalog_rc)
      message(FATAL_ERROR "Could not prepare ${nw_catalog_name} without the Switch entries")
    endif()
    list(REMOVE_ITEM nw_catalog_sources "${nw_catalog}")
    list(APPEND nw_catalog_sources "${nw_catalog_copy}")
    set_source_files_properties("${nw_catalog_copy}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${nw_catalog}")
  endforeach()
  set_property(TARGET ARMSX2iOS PROPERTY SOURCES "${nw_catalog_sources}")
endif()
configure_file("${NWPS2_ROOT}/Resources/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/Wayfinder-Info.plist" @ONLY)
set_target_properties(ARMSX2iOS PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Wayfinder-Info.plist")
