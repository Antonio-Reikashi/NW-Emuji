set(nw_n64_dir "${CMAKE_CURRENT_LIST_DIR}")
set(nw_n64_ares "${NW_COLLECTION_ROOT}/Vendor/ares")
set(nw_n64_shadow "${CMAKE_CURRENT_BINARY_DIR}/NWN64Shadow")
set(nw_rdp "${nw_n64_ares}/ares/n64/vulkan/parallel-rdp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${nw_n64_dir}/prepare.py"
  "${nw_n64_ares}/mia/medium/nintendo-64.cpp"
  "${nw_n64_ares}/ares/n64/cic/cic.cpp"
  "${nw_n64_ares}/ares/n64/cic/cic.hpp"
  "${nw_n64_ares}/ares/n64/cic/commands.cpp"
  "${nw_n64_ares}/ares/n64/cic/serialization.cpp")
execute_process(COMMAND python3 "${nw_n64_dir}/prepare.py" "${nw_n64_ares}" "${nw_n64_shadow}" --vulkan
  COMMAND_ERROR_IS_FATAL ANY)

file(READ "${nw_rdp}/config.mk" nw_rdp_makefile)
string(REGEX MATCHALL "PARALLEL_RDP_IMPLEMENTATION\\)/[a-zA-Z0-9_./-]+\\.(cpp|c)" nw_rdp_lines "${nw_rdp_makefile}")
set(nw_rdp_sources)
foreach(line IN LISTS nw_rdp_lines)
  string(REPLACE "PARALLEL_RDP_IMPLEMENTATION)/" "" relative "${line}")
  if(NOT relative STREQUAL "vulkan/context.cpp" AND NOT relative STREQUAL "volk/volk.c")
    list(APPEND nw_rdp_sources "${nw_rdp}/${relative}")
  endif()
endforeach()
file(GLOB nw_rdp_logic CONFIGURE_DEPENDS "${nw_rdp}/parallel-rdp/*.cpp")
foreach(unit rdp_device rdp_renderer video_interface)
  list(REMOVE_ITEM nw_rdp_logic "${nw_rdp}/parallel-rdp/${unit}.cpp")
endforeach()
list(APPEND nw_rdp_sources ${nw_rdp_logic}
  "${nw_n64_shadow}/N64VulkanContext.cpp" "${nw_n64_shadow}/N64GraphicsDevice.cpp"
  "${nw_n64_shadow}/N64VideoInterface.cpp" "${nw_n64_shadow}/N64Renderer.cpp" "${nw_n64_shadow}/N64Volk.c")

add_library(NWN64Core STATIC
  "${nw_n64_shadow}/n64/n64.cpp"
  "${nw_n64_shadow}/n64/vulkan/vulkan.cpp"
  "${nw_n64_dir}/CartridgeBoot.cpp"
  "${nw_n64_ares}/ares/component/processor/sm5k/sm5k.cpp"
  "${nw_n64_ares}/ares/component/arcade/dip-switches.cpp" ${nw_rdp_sources})
target_compile_features(NWN64Core PRIVATE cxx_std_20)
target_compile_definitions(NWN64Core PRIVATE VULKAN PROFILE_PERFORMANCE=1 NW_SNES_NO_JIT=1 VK_NO_PROTOTYPES VK_ENABLE_BETA_EXTENSIONS)
target_compile_options(NWN64Core PRIVATE -O3 -Wno-everything
  "-include${nw_n64_shadow}/N64VolkPrefix.h"
  "$<$<COMPILE_LANGUAGE:CXX>:-fexceptions>" "$<$<COMPILE_LANGUAGE:CXX>:-frtti>")
set_target_properties(NWN64Core PROPERTIES XCODE_ATTRIBUTE_GCC_ENABLE_CPP_EXCEPTIONS YES XCODE_ATTRIBUTE_GCC_ENABLE_CPP_RTTI YES)
target_include_directories(NWN64Core PRIVATE "${nw_n64_shadow}" "${NW_COLLECTION_ROOT}/Sources/Core/AresSupport"
  "${nw_n64_ares}" "${nw_n64_ares}/ares" "${nw_n64_ares}/nall" "${nw_n64_ares}/thirdparty" "${nw_n64_ares}/thirdparty/xxhash"
  "${nw_rdp}/parallel-rdp" "${nw_rdp}/volk" "${nw_rdp}/vulkan" "${nw_rdp}/vulkan-headers/include" "${nw_rdp}/util")

add_library(NWN64VulkanLoader STATIC "${nw_n64_dir}/VulkanLoader.cpp")
target_include_directories(NWN64VulkanLoader PRIVATE "${nw_rdp}/vulkan-headers/include")
target_link_libraries(NWN64Core PRIVATE NWN64VulkanLoader)
target_link_libraries(NWCollectionCore PUBLIC NWN64Core)
target_include_directories(NWCollectionCore BEFORE PRIVATE "${nw_n64_shadow}")
target_compile_definitions(NWCollectionCore PRIVATE NW_COLLECTION_N64=1)
set(nw_native_n64 ON)
