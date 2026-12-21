add_library(xenia-cpu-backend-interp STATIC ${PROJECT_SOURCE_DIR}/lab/interp/interp.cc)
target_link_libraries(xenia-cpu-backend-interp PUBLIC xenia-base xenia-cpu fmt)
target_compile_options(xenia-cpu-backend-interp PRIVATE -O3)
if(XE_LAB_INTERP_COUNT)
  target_compile_definitions(xenia-cpu-backend-interp PRIVATE INTERP_COUNT=1)
endif()
xe_target_defaults(xenia-cpu-backend-interp)

target_sources(xenia-cpu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/lab_hir_stats.cc ${CMAKE_CURRENT_SOURCE_DIR}/lab_records.cc)

if(XE_LAB_CPU)
  add_executable(x360bench ${CMAKE_CURRENT_SOURCE_DIR}/x360bench.cc
    ${PROJECT_SOURCE_DIR}/src/xenia/base/console_app_main_posix.cc
    ${PROJECT_SOURCE_DIR}/src/xenia/memory.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/cpu_only_stubs.cc)
  target_link_libraries(x360bench PRIVATE xenia-base xenia-cpu xenia-cpu-backend-a64 xenia-cpu-backend-interp fmt)
  xe_target_defaults(x360bench)
  add_library(xenia-cpu-backend-interp40 STATIC ${PROJECT_SOURCE_DIR}/lab/interp/interp.cc)
  target_link_libraries(xenia-cpu-backend-interp40 PUBLIC xenia-base xenia-cpu fmt)
  target_compile_options(xenia-cpu-backend-interp40 PRIVATE -O3)
  target_compile_definitions(xenia-cpu-backend-interp40 PUBLIC INTERP_REC32=0)
  xe_target_defaults(xenia-cpu-backend-interp40)
  add_executable(x360bench40 ${CMAKE_CURRENT_SOURCE_DIR}/x360bench.cc
    ${PROJECT_SOURCE_DIR}/src/xenia/base/console_app_main_posix.cc
    ${PROJECT_SOURCE_DIR}/src/xenia/memory.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/cpu_only_stubs.cc)
  target_link_libraries(x360bench40 PRIVATE xenia-base xenia-cpu xenia-cpu-backend-a64 xenia-cpu-backend-interp40 fmt)
  xe_target_defaults(x360bench40)
endif()

if(XE_LAB_HEADLESS)
  target_sources(xenia-kernel PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/lab_counters.cc)
  add_executable(x360run ${CMAKE_CURRENT_SOURCE_DIR}/x360run.cc
    ${CMAKE_CURRENT_SOURCE_DIR}/headless_ui_stubs.cc
    ${PROJECT_SOURCE_DIR}/src/xenia/base/console_app_main_posix.cc)
  target_link_libraries(x360run PRIVATE
    xenia-core xenia-apu xenia-apu-nop xenia-base xenia-cpu xenia-cpu-backend-a64 xenia-cpu-backend-interp
    xenia-gpu xenia-gpu-null xenia-hid xenia-hid-nop xenia-hid-portal
    xenia-kernel xenia-net xenia-patcher xenia-ui xenia-vfs
    capstone fmt imgui mspack)
  xe_target_defaults(x360run)
endif()
