# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.24)
project(NWMetalDriver LANGUAGES C CXX OBJCXX)

option(NWVK_SHARED "Build a library the Vulkan loader can open, instead of an archive for the engines" OFF)
set(NWVK_VULKAN_INCLUDE "" CACHE PATH "Directory containing vulkan/vulkan.h")
set(NWVK_SPIRV_CROSS "" CACHE PATH "SPIRV-Cross source tree")
foreach(path "${NWVK_VULKAN_INCLUDE}/vulkan/vulkan.h" "${NWVK_SPIRV_CROSS}/spirv_msl.hpp")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Missing ${path}")
    endif()
endforeach()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

set(type STATIC)
if(NWVK_SHARED)
    set(type SHARED)
endif()
add_library(nwvk ${type}
    Cache.mm Command.mm Descriptor.mm Device.mm Entry.mm Formats.mm Group.mm Loss.mm Memory.mm Meta.mm Objects.mm Pipeline.mm Shader.mm Surface.mm Sync.mm Unwritten.mm)
add_library(nwvk_spirv STATIC
    "${NWVK_SPIRV_CROSS}/spirv_cross.cpp" "${NWVK_SPIRV_CROSS}/spirv_parser.cpp" "${NWVK_SPIRV_CROSS}/spirv_cross_parsed_ir.cpp"
    "${NWVK_SPIRV_CROSS}/spirv_cfg.cpp" "${NWVK_SPIRV_CROSS}/spirv_glsl.cpp" "${NWVK_SPIRV_CROSS}/spirv_msl.cpp")
target_include_directories(nwvk_spirv PUBLIC "${NWVK_SPIRV_CROSS}")
target_compile_definitions(nwvk_spirv PUBLIC SPIRV_CROSS_NAMESPACE_OVERRIDE=nwvk_spirv_cross)
target_compile_options(nwvk PRIVATE -fobjc-arc -Wall -Wextra -Wno-unused-parameter -Wno-unguarded-availability-new)
set(text "${CMAKE_SYSTEM_NAME}")
file(GLOB translator CONFIGURE_DEPENDS "${NWVK_SPIRV_CROSS}/*.cpp" "${NWVK_SPIRV_CROSS}/*.hpp" "${NWVK_SPIRV_CROSS}/*.h")
foreach(source IN LISTS translator ITEMS "${CMAKE_CURRENT_SOURCE_DIR}/Shader.mm" "${CMAKE_CURRENT_SOURCE_DIR}/translator.h")
    file(SHA256 "${source}" digest)
    string(APPEND text "${digest}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
endforeach()
string(SHA256 digest "${text}")
if(digest STREQUAL "15ae8f6eec82af95f8925e888079d361f7f88839b717c4ed71ba2eb9699fea3f")
    set(digest "828b7472ad30d1068a3b5780fa55a8aedb9b8b5a253d3bf877ea04d2b2df8d8e")
elseif(digest STREQUAL "506c20a8a81fdaf51d070c97c577ad8217bfbcf8bd6ce9d97f72ed3398ca2dbb")
    set(digest "469a4725e76d524044b14acae7c3d997bb44a1f0fb79502eec6b858975fec6b2")
endif()
set(same_text_iOS "2b233c49a05b01fb53a38eb5652510a94e182603ff89865e66487c498cf3c104")
set(same_text_Darwin "be33d0cbf02db0f0d28eaf687295eaa7b60d8fdd7d361230a06df1a58d724de2")
set_source_files_properties(Cache.mm PROPERTIES COMPILE_DEFINITIONS
    "NWVK_TRANSLATOR=\"${digest}\";NWVK_SAME_TEXT=\"${same_text_${CMAKE_SYSTEM_NAME}}\"")
target_include_directories(nwvk SYSTEM PRIVATE "${NWVK_VULKAN_INCLUDE}")
target_link_libraries(nwvk PRIVATE nwvk_spirv "-framework Metal" "-framework QuartzCore" "-framework Foundation" "-framework CoreGraphics" compression)
if(NWVK_SHARED)
    target_compile_definitions(nwvk PRIVATE NWVK_SHARED)
endif()
if(NWVK_SHARED AND CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set_target_properties(nwvk PROPERTIES
        OUTPUT_NAME NWMetalDriver
        FRAMEWORK TRUE
        MACOSX_FRAMEWORK_IDENTIFIER com.nihongowayfinder.metaldriver
        MACOSX_FRAMEWORK_BUNDLE_VERSION 1
        MACOSX_FRAMEWORK_SHORT_VERSION_STRING 1.0
        INSTALL_NAME_DIR "@rpath"
        BUILD_WITH_INSTALL_NAME_DIR ON)
endif()
