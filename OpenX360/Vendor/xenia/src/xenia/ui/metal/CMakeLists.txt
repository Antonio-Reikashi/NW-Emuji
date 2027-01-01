add_library(xenia-ui-metal STATIC
  metal_api.cc
  metal_api.h
  metal_gpu_completion_timeline.cc
  metal_gpu_completion_timeline.h
  metal_immediate_drawer.h
  metal_immediate_drawer.mm
  metal_presenter.h
  metal_presenter.mm
  metal_provider.cc
  metal_provider.h
  metal_upload_buffer_pool.cc
  metal_upload_buffer_pool.h
)
target_link_libraries(xenia-ui-metal PUBLIC
  xenia-base
  xenia-ui
  "-framework Foundation"
  "-framework Metal"
  "-framework MetalKit"
  "-framework QuartzCore"
)
if(NOT CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  target_link_libraries(xenia-ui-metal PUBLIC "-framework MetalFX")
endif()
if(XE_NW_CORE)
  target_compile_definitions(xenia-ui-metal PRIVATE XE_HOST_LAYER_ONLY=1)
else()
  target_link_libraries(xenia-ui-metal PUBLIC "-framework AppKit")
endif()
if(XE_NW_CORE_METAL)
  include("${PROJECT_SOURCE_DIR}/cmake/MetalCoreShaders.cmake")
  xe_metal_ui_shaders(xenia-ui-metal)
  if(XE_NW_CORE)
    set(XE_NW_METAL_SHARED "" CACHE PATH "Directory containing NWFrameInterpolator.mm and framegen.metal")
    if(NOT EXISTS "${XE_NW_METAL_SHARED}/framegen.metal")
      message(FATAL_ERROR "Set XE_NW_METAL_SHARED to the shared Metal renderer directory")
    endif()
    _xe_metal_shader_sdk(_sdk)
    _xe_metal_shader_target(_triple)
    set(_fg "${CMAKE_CURRENT_BINARY_DIR}/generated/nw_framegen")
    set(_fg_source "${XE_NW_METAL_SHARED}/framegen.metal")
    add_custom_command(OUTPUT "${_fg}.h"
      COMMAND xcrun -sdk ${_sdk} metal -std=metal3.0 ${_triple} -c "${_fg_source}" -o "${_fg}.air"
      COMMAND xcrun -sdk ${_sdk} metallib "${_fg}.air" -o "${_fg}.metallib"
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/build/embed_metallib.py"
              "${_fg}.metallib" "${_fg}.h"
      DEPENDS "${_fg_source}" "${PROJECT_SOURCE_DIR}/tools/build/embed_metallib.py"
      BYPRODUCTS "${_fg}.air" "${_fg}.metallib" VERBATIM)
    set(_nw_sources frame_pipeline.mm
        "${XE_NW_METAL_SHARED}/NWFrameInterpolator.mm"
        "${XE_NW_METAL_SHARED}/NWFrameUpscaler.mm")
    target_sources(xenia-ui-metal PRIVATE ${_nw_sources} "${_fg}.h")
    target_include_directories(xenia-ui-metal PRIVATE "${XE_NW_METAL_SHARED}")
    set_source_files_properties(${_nw_sources} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set_source_files_properties("${XE_NW_METAL_SHARED}/NWFrameInterpolator.mm" PROPERTIES COMPILE_DEFINITIONS NW_FRAMEGEN_SYSTEM)
    target_link_libraries(xenia-ui-metal PRIVATE "-framework VideoToolbox" "-framework CoreVideo" "-framework CoreMedia")
    target_compile_definitions(xenia-ui-metal PUBLIC XE_NW_FRAME_PIPELINE=1)
  endif()
else()
  xe_shader_rules_metal(xenia-ui-metal ${CMAKE_CURRENT_SOURCE_DIR}/../shaders)
  xe_shader_rules_slang(xenia-ui-metal ${CMAKE_CURRENT_SOURCE_DIR}/../shaders
                        TARGET msl)
endif()
xe_target_defaults(xenia-ui-metal)
