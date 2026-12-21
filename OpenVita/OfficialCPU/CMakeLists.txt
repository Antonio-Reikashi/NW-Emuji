cmake_minimum_required(VERSION 3.20)
project(OpenVitaOfficialCPUPrototype LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(DYN "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies/dynarmic-official")
set(BOOST_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies/boost-official" CACHE PATH "Boost headers")
set(FMT_TEST OFF CACHE BOOL "" FORCE)
set(FMT_INSTALL OFF CACHE BOOL "" FORCE)
if(NOT TARGET fmt::fmt)
 add_compile_definitions(FMT_CONSTEVAL=)
 add_subdirectory("${DYN}/externals/fmt" fmt EXCLUDE_FROM_ALL)
 set(OFFICIAL_CPU_BUNDLED_FMT_INCLUDE "${DYN}/externals/fmt/include")
else()
 add_compile_definitions(FMT_USE_CONSTEVAL=0)
endif()
file(GLOB A32_IMPL CONFIGURE_DEPENDS "${DYN}/src/dynarmic/frontend/A32/translate/impl/*.cpp")
file(GLOB FP_SOFTWARE CONFIGURE_DEPENDS "${DYN}/src/dynarmic/common/fp/*.cpp" "${DYN}/src/dynarmic/common/fp/op/*.cpp")
set(FRONTEND_SOURCES
 common/memory_pool.cpp common/u128.cpp common/math_util.cpp
 frontend/imm.cpp frontend/A32/a32_types.cpp frontend/A64/a64_types.cpp
 frontend/A32/a32_ir_emitter.cpp frontend/A32/a32_location_descriptor.cpp
 frontend/A32/translate/a32_translate.cpp frontend/A32/translate/conditional_state.cpp
 frontend/A32/translate/translate_arm.cpp frontend/A32/translate/translate_thumb.cpp
 ir/basic_block.cpp ir/ir_emitter.cpp ir/location_descriptor.cpp
 ir/microinstruction.cpp ir/opcodes.cpp ir/type.cpp ir/value.cpp
 ir/opt/a32_get_set_elimination_pass.cpp ir/opt/constant_propagation_pass.cpp
 ir/opt/dead_code_elimination_pass.cpp ir/opt/identity_removal_pass.cpp ir/opt/verification_pass.cpp)
list(TRANSFORM FRONTEND_SOURCES PREPEND "${DYN}/src/dynarmic/")
add_library(official_a32_frontend STATIC ${FRONTEND_SOURCES} ${A32_IMPL} ${FP_SOFTWARE}
 "${DYN}/externals/mcl/src/assert.cpp")
target_include_directories(official_a32_frontend PUBLIC "${DYN}/src"
 "${DYN}/externals/mcl/include" "${BOOST_HEADERS}")
if(OFFICIAL_CPU_BUNDLED_FMT_INCLUDE)
 target_include_directories(official_a32_frontend SYSTEM PUBLIC "${OFFICIAL_CPU_BUNDLED_FMT_INCLUDE}")
endif()
target_link_libraries(official_a32_frontend PUBLIC fmt::fmt)
target_compile_options(official_a32_frontend PRIVATE -fbracket-depth=1024)
add_library(official_cached_ir STATIC src/cached_ir.cpp)
set(SOFTFLOAT "${CMAKE_CURRENT_SOURCE_DIR}/Dependencies/softfloat/source")
set(SOFTFLOAT_SOURCES softfloat_state.c
 f32_add.c f32_sub.c f32_mul.c f32_div.c f32_sqrt.c f32_eq.c f32_lt_quiet.c
 f64_add.c f64_sub.c f64_mul.c f64_div.c f64_sqrt.c f64_eq.c f64_lt_quiet.c
 s_addMagsF32.c s_subMagsF32.c s_normSubnormalF32Sig.c s_roundPackToF32.c s_normRoundPackToF32.c
 s_addMagsF64.c s_subMagsF64.c s_normSubnormalF64Sig.c s_roundPackToF64.c s_normRoundPackToF64.c
 s_approxRecip32_1.c s_approxRecip_1Ks.c s_approxRecipSqrt32_1.c s_approxRecipSqrt_1Ks.c
 ARM-VFPv2/softfloat_raiseFlags.c ARM-VFPv2/s_propagateNaNF32UI.c ARM-VFPv2/s_propagateNaNF64UI.c)
list(TRANSFORM SOFTFLOAT_SOURCES PREPEND "${SOFTFLOAT}/")
add_library(official_softfloat STATIC ${SOFTFLOAT_SOURCES})
target_include_directories(official_softfloat PRIVATE src/softfloat "${SOFTFLOAT}/ARM-VFPv2" "${SOFTFLOAT}/include")
target_compile_definitions(official_softfloat PRIVATE SOFTFLOAT_FAST_INT64 SOFTFLOAT_ROUND_ODD INLINE_LEVEL=5 THREAD_LOCAL=_Thread_local)
target_sources(official_cached_ir PRIVATE src/arm_fp.cpp)
target_include_directories(official_cached_ir PRIVATE "${SOFTFLOAT}/include")
target_include_directories(official_cached_ir PUBLIC include)
target_link_libraries(official_cached_ir PUBLIC official_a32_frontend official_softfloat)
target_compile_options(official_cached_ir PRIVATE -Wall -Wextra -Werror)
add_executable(official_cpu_tests tests/cached_ir_tests.cpp)
target_link_libraries(official_cpu_tests PRIVATE official_cached_ir)
enable_testing()
add_test(NAME official_cpu_semantics COMMAND official_cpu_tests)
set(OPENVITA_OFFICIAL_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../Vendor/Vita3K" CACHE PATH "Pinned official Vita3K source for adapter headers")
add_library(official_vita3k_cpu_adapter STATIC src/vita3k_cpu.cpp)
target_link_libraries(official_vita3k_cpu_adapter PUBLIC official_cached_ir)
target_include_directories(official_vita3k_cpu_adapter PUBLIC
 "${OPENVITA_OFFICIAL_SOURCE}/vita3k/cpu/include"
 "${OPENVITA_OFFICIAL_SOURCE}/vita3k/mem/include"
 "${OPENVITA_OFFICIAL_SOURCE}/vita3k/util/include")
target_compile_options(official_vita3k_cpu_adapter PRIVATE -Wall -Wextra -Werror)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
 target_compile_options(official_cached_ir PRIVATE -Wshorten-64-to-32)
 target_compile_options(official_vita3k_cpu_adapter PRIVATE -Wshorten-64-to-32)
endif()
set(OPENVITA_CAPSTONE_SOURCE "" CACHE PATH "Optional exact official Capstone source for real CPUState adapter contract tests")
if(OPENVITA_CAPSTONE_SOURCE)
 set(CAPSTONE_ARCHITECTURE_DEFAULT OFF CACHE BOOL "" FORCE)
 set(CAPSTONE_ARM_SUPPORT ON CACHE BOOL "" FORCE)
 set(CAPSTONE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
 set(CAPSTONE_BUILD_CSTOOL OFF CACHE BOOL "" FORCE)
 set(CAPSTONE_BUILD_MACOS_THIN ON CACHE BOOL "" FORCE)
 add_subdirectory("${OPENVITA_CAPSTONE_SOURCE}" adapter-capstone EXCLUDE_FROM_ALL)
 set(CPU_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/official-cpu-fixture")
 file(MAKE_DIRECTORY "${CPU_FIXTURE}/vita3k/cpu/src")
 configure_file("${OPENVITA_OFFICIAL_SOURCE}/vita3k/cpu/src/cpu.cpp" "${CPU_FIXTURE}/vita3k/cpu/src/cpu.cpp" COPYONLY)
 execute_process(COMMAND git apply "${CMAKE_CURRENT_SOURCE_DIR}/official-cpu-factory.patch" WORKING_DIRECTORY "${CPU_FIXTURE}" COMMAND_ERROR_IS_FATAL ANY)
 add_executable(official_adapter_tests tests/vita3k_adapter_tests.cpp
  "${CPU_FIXTURE}/vita3k/cpu/src/cpu.cpp" "${OPENVITA_OFFICIAL_SOURCE}/vita3k/cpu/src/disasm.cpp")
 target_compile_definitions(official_adapter_tests PRIVATE OPENVITA_OFFICIAL_INTERPRETER=1)
 target_include_directories(official_adapter_tests PRIVATE "${OPENVITA_CAPSTONE_SOURCE}/include")
 target_link_libraries(official_adapter_tests PRIVATE official_vita3k_cpu_adapter capstone_static)
 add_test(NAME official_vita3k_adapter_contract COMMAND official_adapter_tests)
endif()
