set(_x360c_sources
  ${CMAKE_CURRENT_SOURCE_DIR}/core.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/disc_drive.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/audio_output.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/pad_input.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/video_output.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/layer_window.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/ui_stubs.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/state_file.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/x360_core.h
)
target_compile_definitions(xenia-kernel PRIVATE XE_APP_DISC_DRIVE=1)
add_library(NWX360Core SHARED ${_x360c_sources})
target_include_directories(NWX360Core PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(NWX360Core PRIVATE
  xenia-core xenia-apu xenia-base xenia-cpu xenia-cpu-backend-interp
  xenia-gpu xenia-gpu-null xenia-hid xenia-kernel xenia-net xenia-patcher
  xenia-ui xenia-vfs fmt imgui mspack zstd
  "-framework AudioToolbox" "-framework Foundation")
if(XE_NW_CORE_METAL)
  target_compile_definitions(NWX360Core PRIVATE X360C_WITH_METAL=1)
  target_link_libraries(NWX360Core PRIVATE xenia-gpu-metal xenia-ui-metal
    "-framework Metal" "-framework QuartzCore")
elseif(XE_NW_CORE_VULKAN)
  target_compile_definitions(NWX360Core PRIVATE X360C_WITH_VULKAN=1)
  target_link_libraries(NWX360Core PRIVATE xenia-gpu-vulkan xenia-ui-vulkan)
endif()
if(XE_NW_CORE_WITH_JIT)
  target_link_libraries(NWX360Core PRIVATE xenia-cpu-backend-a64)
  target_compile_definitions(NWX360Core PRIVATE X360C_WITH_JIT=1)
  target_include_directories(NWX360Core PRIVATE ${XE_NW_JIT_POOL})
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/x360_core.h" _x360c_header)
  string(REPLACE "int x360c_create(" "int x360c_use_jit_pool(const void* table);\nint x360c_uses_jit(void);\n\nint x360c_create(" _x360c_header "${_x360c_header}")
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/jit/x360_core.h" "${_x360c_header}")
  set(_x360c_public_header "${CMAKE_CURRENT_BINARY_DIR}/jit/x360_core.h")
  target_sources(NWX360Core PRIVATE "${_x360c_public_header}")
else()
  set(_x360c_public_header "${CMAKE_CURRENT_SOURCE_DIR}/x360_core.h")
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_libraries(NWX360Core PRIVATE "-framework CoreAudio")
endif()
target_link_options(NWX360Core PRIVATE "-Wl,-exported_symbol,_x360c_*")
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  target_link_options(NWX360Core PRIVATE "-Wl,-U,_MTLIOErrorDomain" "-Wl,-U,_MTLTensorDomain")
endif()
set_target_properties(NWX360Core PROPERTIES
  FRAMEWORK TRUE
  FRAMEWORK_VERSION A
  PUBLIC_HEADER "${_x360c_public_header}"
  MACOSX_FRAMEWORK_IDENTIFIER org.nwemuji.x360core
  MACOSX_FRAMEWORK_SHORT_VERSION_STRING 0.1.0
  MACOSX_FRAMEWORK_BUNDLE_VERSION 1
  XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)
xe_target_defaults(NWX360Core)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_run.mm")
  add_executable(x360c-run ${CMAKE_CURRENT_SOURCE_DIR}/test_run.mm)
  target_include_directories(x360c-run PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(x360c-run PRIVATE NWX360Core "-framework Metal"
    "-framework QuartzCore" "-framework Foundation")
  target_compile_options(x360c-run PRIVATE -fobjc-arc)
  option(XE_TEST_DISC_EXCHANGE "Include the local disc exchange test" OFF)
  if(XE_TEST_DISC_EXCHANGE)
    target_compile_definitions(NWX360Core PRIVATE XE_TEST_DISC_EXCHANGE=1)
    target_compile_definitions(x360c-run PRIVATE XE_TEST_DISC_EXCHANGE=1)
  endif()
endif()

if(XE_NW_CORE_METAL AND CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/frame_check.mm")
  add_executable(x360c-frame-check EXCLUDE_FROM_ALL frame_check.mm)
  get_target_property(_frame_test_libs NWX360Core LINK_LIBRARIES)
  target_link_libraries(x360c-frame-check PRIVATE ${_frame_test_libs})
  target_compile_options(x360c-frame-check PRIVATE -fobjc-arc)
  xe_target_defaults(x360c-frame-check)
endif()
