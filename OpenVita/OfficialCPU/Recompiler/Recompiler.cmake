# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set(NWVITA_RECOMPILER_SOURCE "" CACHE PATH "dynarmic prepared by Tools/sideload_jit.py")
if(NOT EXISTS "${NWVITA_RECOMPILER_SOURCE}/src/dynarmic/backend/exception_handler_engine.cpp")
  message(FATAL_ERROR "NW_SIDELOAD_JIT needs the source prepared by Tools/sideload_jit.py")
endif()
set(_dyn "${NWVITA_RECOMPILER_SOURCE}/src/dynarmic")
file(GLOB _backend "${_dyn}/backend/arm64/*.cpp")
list(FILTER _backend EXCLUDE REGEX "/a64_(address_space|interface)\\.cpp$")
add_library(nwvita_recompiler STATIC ${_backend}
  "${_dyn}/backend/block_range_information.cpp" "${_dyn}/backend/exception_handler_engine.cpp"
  "${_dyn}/common/spin_lock_arm64.cpp" "${_dyn}/frontend/A64/a64_location_descriptor.cpp"
  "${_dyn}/ir/opt/a32_constant_memory_reads_pass.cpp" "${_dyn}/ir/opt/naming_pass.cpp" "${_dyn}/ir/opt/polyfill_pass.cpp"
  "${CMAKE_SOURCE_DIR}/vita3k/cpu/src/dynarmic_cpu.cpp" "${CMAKE_CURRENT_LIST_DIR}/NWVitaJITClient.cpp")
target_include_directories(nwvita_recompiler BEFORE PRIVATE "${NWVITA_RECOMPILER_SOURCE}/src"
  "${NWVITA_RECOMPILER_SOURCE}/externals/oaknut/include" "${NWVITA_RECOMPILER_SOURCE}/externals/robin-map/include"
  "${NWVITA_RECOMPILER_SOURCE}/externals/mcl/include" "${CMAKE_CURRENT_LIST_DIR}/../../../OpenPS2/Sources/NWJIT")
target_include_directories(nwvita_recompiler PRIVATE "${CMAKE_SOURCE_DIR}/vita3k/cpu/include")
target_compile_definitions(nwvita_recompiler PRIVATE NW_SIDELOAD_JIT=1 FMT_USE_USER_DEFINED_LITERALS=1
  _LIBCPP_ENABLE_LEGACY_TREE_LOWER_UPPER_BOUND=1)
target_link_libraries(nwvita_recompiler PRIVATE official_a32_frontend mem util capstone)
target_compile_definitions(cpu PRIVATE NW_SIDELOAD_JIT=1)
target_compile_definitions(mem PRIVATE NW_SIDELOAD_JIT=1)
target_compile_definitions(kernel PRIVATE NW_SIDELOAD_JIT=1)
target_link_libraries(cpu PRIVATE nwvita_recompiler)
target_link_options(NWOfficialVitaEngine PRIVATE "LINKER:-exported_symbol,_NWVitaInstallJITPool" "LINKER:-exported_symbol,_NWVitaUsesJIT")
