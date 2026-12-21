add_library(xenia-gpu-metal STATIC
  metal_compile_batch.h
  metal_compile_queue.h
  metal_pipeline_compiler.h
  msl_compact.h
  metal_command_processor.cc
  metal_command_processor.h
  metal_graphics_system.cc
  metal_graphics_system.h
  metal_heap_pool.cc
  metal_heap_pool.h
  metal_primitive_processor.cc
  metal_primitive_processor.h
  metal_render_target_cache.cc
  metal_render_target_cache.h
  metal_shared_memory.cc
  metal_shared_memory.h
  metal_texture_cache.cc
  metal_texture_cache.h
  metal_transfer_spirv_cross.cc
  metal_transfer_spirv_cross.h
  metal_zpd_visibility_pool.cc
  metal_zpd_visibility_pool.h
  msl_bindings.h
  msl_shader.cc
  msl_shader.h
  msl_tess_factor_kernels.h
)
file(GLOB metal_translator_inputs CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/../spirv_shader_translator*"
  "${CMAKE_CURRENT_SOURCE_DIR}/../shader_translator*"
  "${CMAKE_CURRENT_SOURCE_DIR}/msl_*"
  "${PROJECT_SOURCE_DIR}/third_party/SPIRV-Cross/spirv*.cpp"
  "${PROJECT_SOURCE_DIR}/third_party/SPIRV-Cross/spirv*.hpp")
set(metal_revision "")
foreach(input IN LISTS metal_translator_inputs)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
  file(SHA256 "${input}" input_hash)
  string(APPEND metal_revision "${input_hash}")
endforeach()
string(SHA256 metal_revision "${metal_revision}")
string(SUBSTRING "${metal_revision}" 0 16 metal_revision)
if(metal_revision STREQUAL "c5a23eadd3b5c28b")
  set(metal_revision "012997a6902ff15c")
endif()
target_compile_definitions(xenia-gpu-metal PRIVATE
  XE_METAL_ARCHIVE_REVISION=0x${metal_revision}ULL)

target_include_directories(xenia-gpu-metal SYSTEM PUBLIC
  ${PROJECT_SOURCE_DIR}/third_party/metal-cpp
)
target_include_directories(xenia-gpu-metal PRIVATE
  ${PROJECT_SOURCE_DIR}/third_party/glslang
)
target_link_libraries(xenia-gpu-metal PUBLIC
  xenia-base
  xenia-gpu
  spirv-cross
  "-framework Foundation"
  "-framework Metal"
  "-framework MetalKit"
)
target_link_libraries(xenia-gpu-metal PRIVATE glslang-spirv)
target_compile_definitions(xenia-gpu-metal PUBLIC XE_METAL_DXIL=$<BOOL:${XE_METAL_DXIL}>)
if(NOT XE_LAB_HEADLESS)
  target_link_libraries(xenia-gpu-metal PUBLIC xenia-ui-metal)
endif()
if(XE_METAL_DXIL)
  target_sources(xenia-gpu-metal PRIVATE
    dxil_shader.cc
    dxil_shader.h
    ir_runtime_impl.cc
    metal_dxil_binder.cc
    metal_dxil_binder.h
    metal_shader_converter.cc
    metal_shader_converter.h
    metal_tessellation_shaders.cc
    metal_tessellation_shaders.h
  )
  target_link_libraries(xenia-gpu-metal PUBLIC xenia-third-party-metal-shader-converter)
  foreach(dep xenia-gpu-vulkan-spirv-shaders xenia-gpu-vulkan-slang-spirv-shaders)
    if(TARGET ${dep})
      add_dependencies(xenia-gpu-metal ${dep})
    endif()
  endforeach()
endif()
if(XE_NW_CORE_METAL)
  include("${PROJECT_SOURCE_DIR}/cmake/MetalCoreShaders.cmake")
  xe_metal_core_shaders(xenia-gpu-metal)
else()
  xe_shader_rules_metal(xenia-gpu-metal ${CMAKE_CURRENT_SOURCE_DIR}/../shaders)
  xe_shader_rules_slang(xenia-gpu-metal ${CMAKE_CURRENT_SOURCE_DIR}/../shaders TARGET msl)
endif()
xe_target_defaults(xenia-gpu-metal)

if(XENIA_BUILD_MISC)
  # Metal trace dump
  add_executable(xenia-gpu-metal-trace-dump
    ${CMAKE_CURRENT_SOURCE_DIR}/metal_trace_dump_main.cc
    ${PROJECT_SOURCE_DIR}/src/xenia/base/console_app_main_posix.cc
  )
  target_include_directories(xenia-gpu-metal-trace-dump PRIVATE
    ${PROJECT_SOURCE_DIR}/third_party/glslang
  )
  target_link_libraries(xenia-gpu-metal-trace-dump PRIVATE
    xenia-apu xenia-apu-nop xenia-base xenia-core xenia-cpu
    xenia-gpu xenia-gpu-metal xenia-hid xenia-hid-nop xenia-hid-portal
    xenia-kernel xenia-patcher xenia-ui xenia-ui-metal xenia-vfs
    capstone fmt glslang-spirv imgui libavcodec libavutil mspack snappy xxhash
  )
  if(XE_TARGET_X86_64)
    target_link_libraries(xenia-gpu-metal-trace-dump PRIVATE xenia-cpu-backend-x64)
  endif()
  if(XE_TARGET_AARCH64)
    target_link_libraries(xenia-gpu-metal-trace-dump PRIVATE xenia-cpu-backend-a64)
  endif()
  xe_target_defaults(xenia-gpu-metal-trace-dump)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_compile_definitions(xenia-gpu-metal PRIVATE XE_PLATFORM_IOS=1)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(XE_METAL_TEST_VULKAN "" CACHE FILEPATH "Vulkan library exporting VK_EXT_metal_objects for the EDRAM test")
  if(XE_METAL_TEST_VULKAN)
    add_executable(xenia-metal-edram-test EXCLUDE_FROM_ALL testing/edram_dump_test.cc)
    if(XE_LAB_HEADLESS)
      target_sources(xenia-metal-edram-test PRIVATE
        ${PROJECT_SOURCE_DIR}/src/xenia/ui/metal/metal_api.cc)
    endif()
    target_include_directories(xenia-metal-edram-test PRIVATE
      ${PROJECT_SOURCE_DIR}/third_party/Vulkan-Headers/include)
    target_link_libraries(xenia-metal-edram-test PRIVATE xenia-gpu-metal
      "${XE_METAL_TEST_VULKAN}" "-framework QuartzCore")
    target_link_options(xenia-metal-edram-test PRIVATE "-Wl,-dead_strip")
    get_filename_component(_xe_vk_dir "${XE_METAL_TEST_VULKAN}" DIRECTORY)
    set_target_properties(xenia-metal-edram-test PROPERTIES BUILD_RPATH "${_xe_vk_dir}")
    xe_target_defaults(xenia-metal-edram-test)
  endif()
endif()
