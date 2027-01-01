function(_xe_metal_shader_sdk out_var)
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(sdk iphoneos)
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
      set(sdk iphonesimulator)
    endif()
  else()
    set(sdk macosx)
  endif()
  set(${out_var} ${sdk} PARENT_SCOPE)
endfunction()

function(_xe_metal_shader_target out_var)
  set(args)
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND CMAKE_OSX_DEPLOYMENT_TARGET)
    set(triple "air64-apple-ios${CMAKE_OSX_DEPLOYMENT_TARGET}")
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
      string(APPEND triple "-simulator")
    endif()
    set(args -target ${triple})
  endif()
  set(${out_var} ${args} PARENT_SCOPE)
endfunction()

function(_xe_metal_xesl_shaders target area)
  _xe_metal_shader_sdk(sdk)
  _xe_metal_shader_target(triple)
  set(dir "${PROJECT_SOURCE_DIR}/src/xenia/${area}/shaders")
  set(gen "${CMAKE_CURRENT_BINARY_DIR}/generated")
  set(out "${gen}/xenia/${area}/shaders/bytecode/metal")
  file(MAKE_DIRECTORY "${out}")
  target_include_directories(${target} BEFORE PRIVATE "${gen}")
  set(globs)
  foreach(pattern IN LISTS ARGN)
    list(APPEND globs "${dir}/${pattern}")
  endforeach()
  file(GLOB shaders CONFIGURE_DEPENDS ${globs})
  foreach(src IN LISTS shaders)
    get_filename_component(name "${src}" NAME)
    string(REGEX REPLACE "\\.slang$" "" id "${name}")
    string(REPLACE "." "_" id "${id}")
    set(file "${out}/${id}")
    add_custom_command(OUTPUT "${file}.h"
      COMMAND xcrun -sdk ${sdk} metal -x metal -std=metal3.0 ${triple}
              -DSHADING_LANGUAGE_MSL_XE=1 -MD -MF "${file}.d" -MT "${file}.h"
              -c "${src}" -o "${file}.air"
      COMMAND xcrun -sdk ${sdk} metallib "${file}.air" -o "${file}.metallib"
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/build/embed_metallib.py"
              "${file}.metallib" "${file}.h"
      DEPFILE "${file}.d"
      DEPENDS "${src}" "${PROJECT_SOURCE_DIR}/tools/build/embed_metallib.py"
      BYPRODUCTS "${file}.air" "${file}.metallib"
      VERBATIM)
    target_sources(${target} PRIVATE "${file}.h")
  endforeach()
endfunction()

function(xe_metal_core_shaders target)
  _xe_metal_xesl_shaders(${target} gpu
    "host_depth_store_*.cs.slang" "resolve_fast_*.cs.slang"
    "resolve_full_*.cs.slang" "texture_load_*.cs.slang")
endfunction()

function(xe_metal_ui_shaders target)
  _xe_metal_xesl_shaders(${target} gpu "apply_gamma_*.cs.slang")
  _xe_metal_xesl_shaders(${target} ui
    "guest_output_bilinear*.ps.slang" "guest_output_triangle_strip_rect.vs.slang"
    "immediate.vs.slang" "immediate.ps.slang")
endfunction()
