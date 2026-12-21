# SPDX-License-Identifier: GPL-3.0-or-later

set(video_core "${CMAKE_CURRENT_LIST_DIR}/..")
set(translation "${CMAKE_CURRENT_LIST_DIR}/shader_translation")
file(GLOB_RECURSE translator CONFIGURE_DEPENDS
    "${video_core}/../shader_recompiler/*.cpp"
    "${video_core}/../shader_recompiler/*.h"
    "${video_core}/../shader_recompiler/*.inc")
list(FILTER translator EXCLUDE REGEX "/backend/(glasm|glsl)/")
set(tables
    renderer_vulkan/fixed_pipeline_state.cpp
    renderer_vulkan/fixed_pipeline_state.h
    shader_environment.cpp
    shader_environment.h
    surface.cpp
    surface.h
    transform_feedback.cpp
    transform_feedback.h)
set(outside
    engines/maxwell_3d.h
    renderer_vulkan/shader_translation.h
    renderer_vulkan/vk_pipeline_cache.h
    vulkan_common/vulkan_device.h)
set(harmless dump_guest_shaders astc_recompression)

set(digests "")
list(TRANSFORM tables PREPEND "${video_core}/" OUTPUT_VARIABLE table_files)
foreach(source IN LISTS translator table_files ITEMS "${translation}.cpp" "${translation}.h")
    file(SHA256 "${source}" digest)
    string(APPEND digests "${digest}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
endforeach()
string(SHA256 digest "${digests}")
if(digest STREQUAL "5a477a7dc1015b55800a6f50c3dc2f0e2ed8521a6a2ad5e8af550dc0d3a8a86a")
    set(digest "ad6cdcebcddedb77d7dd7d80090bd4280567a47019e259f38a9d77a965d57b1e")
endif()
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/recorded_programs.cpp" PROPERTIES
    COMPILE_DEFINITIONS "NW_SHADER_TRANSLATOR=\"${digest}\"")

file(GLOB_RECURSE others "${CMAKE_CURRENT_LIST_DIR}/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/*.mm")
list(FILTER others EXCLUDE REGEX "/shader_translation\\.(cpp|h)$")
foreach(source IN LISTS others)
    file(READ "${source}" text)
    if(text MATCHES "(EmitSPIRV|EmitGeometryReplayVertex|TranslateProgram|MergeDualVertexPrograms|ConvertLegacyToGeneric|GenerateGeometryPassthrough|Shader::Optimization::|Shader::RuntimeInfo)")
        message(FATAL_ERROR "${source} uses ${CMAKE_MATCH_1}: code that changes the translated programs belongs in shader_translation.cpp, or recorded programs go stale")
    endif()
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/vk_pipeline_cache.cpp")

file(READ "${translation}.cpp" text)
string(REGEX MATCHALL "#include \"video_core/[^\"]+\"" includes "${text}")
foreach(line IN LISTS includes)
    string(REGEX REPLACE "#include \"video_core/([^\"]+)\"" "\\1" name "${line}")
    if(NOT name IN_LIST tables AND NOT name IN_LIST outside)
        message(FATAL_ERROR "shader_translation.cpp includes ${name}: add it to the digested tables, or to those outside when it cannot change the code")
    endif()
endforeach()

string(FIND "${text}" "std::vector<u8> TranslationIdentity(" start)
if(start EQUAL -1)
    message(FATAL_ERROR "shader_translation.cpp has no TranslationIdentity")
endif()
string(SUBSTRING "${text}" 0 ${start} code)
string(SUBSTRING "${text}" ${start} -1 identity)
string(REGEX MATCHALL "device\\.[A-Z][A-Za-z0-9]+" used "${code}")
string(REGEX MATCHALL "Settings::values\\.[a-z0-9_]+" settings "${code}")
foreach(source IN LISTS translator table_files)
    file(READ "${source}" text)
    string(REGEX MATCHALL "Settings::values\\.[a-z0-9_]+" more "${text}")
    list(APPEND settings ${more})
endforeach()
list(TRANSFORM harmless PREPEND "Settings::values.")
list(REMOVE_ITEM settings ${harmless})
list(APPEND used ${settings})
list(REMOVE_DUPLICATES used)
foreach(name IN LISTS used)
    string(FIND "${identity}" "${name}" place)
    if(place EQUAL -1)
        message(FATAL_ERROR "The shader translation uses ${name}: add it to TranslationIdentity, or recorded programs go stale")
    endif()
endforeach()
