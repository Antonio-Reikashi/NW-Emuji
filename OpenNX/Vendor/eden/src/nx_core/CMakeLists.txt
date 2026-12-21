# SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

set(NX_CORE_LIBRARIES common core audio_core video_core hid_core input_common)

if (IOS)
    add_library(NXCore SHARED nx_core.cpp nx_core.h)
    target_link_libraries(NXCore PRIVATE ${NX_CORE_LIBRARIES})
    target_compile_definitions(NXCore PRIVATE NX_APP_FRAMEWORK)
    target_include_directories(NXCore PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
    set_target_properties(NXCore PROPERTIES
        FRAMEWORK TRUE
        FRAMEWORK_VERSION A
        MACOSX_FRAMEWORK_IDENTIFIER org.nwemuji.nxcore
        MACOSX_FRAMEWORK_SHORT_VERSION_STRING 1.0
        MACOSX_FRAMEWORK_BUNDLE_VERSION 1
        PUBLIC_HEADER nx_core.h
        XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH NO)
    target_link_options(NXCore PRIVATE
        "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/exports.txt"
        "LINKER:-dead_strip")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/no_experimental.c" "void nx_core_no_experimental(void) {}\n")
    add_library(nx_core_no_experimental STATIC "${CMAKE_CURRENT_BINARY_DIR}/no_experimental.c")
    set_target_properties(nx_core_no_experimental PROPERTIES OUTPUT_NAME "c++experimental"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/no_experimental")
    add_dependencies(NXCore nx_core_no_experimental)
    target_link_directories(NXCore PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/no_experimental")
    target_link_libraries(NXCore PRIVATE "-framework Foundation" "-framework QuartzCore"
                                         "-framework Metal" "-framework AudioToolbox"
                                         "-framework CoreAudio" "-framework AVFoundation"
                                         "-framework UIKit" "-framework IOSurface"
                                         "-framework CoreGraphics")
    if (NX_CORE_MOLTENVK)
        target_link_libraries(NXCore PRIVATE "${NX_CORE_MOLTENVK}")
        target_link_options(NXCore PRIVATE "LINKER:-u,_vkGetInstanceProcAddr"
            "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/exports_vulkan.txt")
    endif()
else()
    add_library(nx_core STATIC nx_core.cpp nx_core.h)
    target_link_libraries(nx_core PRIVATE ${NX_CORE_LIBRARIES})
    target_include_directories(nx_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
endif()
