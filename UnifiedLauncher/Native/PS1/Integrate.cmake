set(nw_ps1_root "${CMAKE_CURRENT_LIST_DIR}")
set(nw_ares_root "${NW_COLLECTION_ROOT}/Vendor/ares")
set(nw_ps1_shadow "${CMAKE_CURRENT_BINARY_DIR}/NWPS1Shadow")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${nw_ps1_root}/ares-ps1.patch" "${nw_ps1_root}/ares-ps1-trace.patch" "${nw_ps1_root}/ares-ps1-fine.patch")
file(REMOVE_RECURSE "${nw_ps1_shadow}")
file(MAKE_DIRECTORY "${nw_ps1_shadow}/ares/scheduler")
file(COPY "${nw_ares_root}/ares/ps1" DESTINATION "${nw_ps1_shadow}")
foreach(name scheduler.cpp thread.cpp)
  configure_file("${nw_ares_root}/ares/ares/scheduler/${name}" "${nw_ps1_shadow}/ares/scheduler/${name}" COPYONLY)
endforeach()
foreach(patch ares-ps1.patch ares-ps1-trace.patch ares-ps1-fine.patch)
  execute_process(COMMAND patch -p1 --forward --no-backup-if-mismatch -s -i "${nw_ps1_root}/${patch}"
    WORKING_DIRECTORY "${nw_ps1_shadow}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
set(nw_ps1_unbranded "${nw_ps1_root}/openbios/openbios-unbranded.bin")
file(SHA256 "${nw_ps1_unbranded}" nw_ps1_unbranded_hash)
if(NOT nw_ps1_unbranded_hash STREQUAL "936406e1db663fd27def1ea9c6c991a861578060e3c22a835300a61774a2a442")
  message(FATAL_ERROR "The unbranded OpenBIOS replacement differs from the pinned Wayfinder build")
endif()
set(nw_ps1_bios "${nw_ps1_root}/openbios/openbios.bin")
if(EXISTS "${nw_ps1_bios}")
  file(SHA256 "${nw_ps1_bios}" nw_openbios_hash)
  if(NOT nw_openbios_hash STREQUAL "9b70ced92759da3eae4135d84d88aa1bcc12609b806ffe601155c8760343313c")
    message(FATAL_ERROR "The branded OpenBIOS replacement differs from the pinned Wayfinder build")
  endif()
  set(nw_ps1_brand_resources "${nw_ps1_bios}" "${nw_ps1_root}/LICENSE-PS1-Wayfinder-Boot.txt")
endif()

add_library(NWPS1Core STATIC
  "${nw_ps1_root}/NWAresPS1.cpp"
  "${nw_ps1_root}/NWPS1Chd.cpp"
  "${nw_ares_root}/ares/ps1/ps1.cpp"
  "${nw_ares_root}/ares/component/eeprom/parallel-flash/parallel-flash.cpp"
  "${nw_ares_root}/ares/component/processor/m68hc05/m68hc05.cpp"
  "${NW_COLLECTION_ROOT}/Sources/Core/AresSupport/Runtime.cpp")
target_compile_features(NWPS1Core PRIVATE cxx_std_20)
target_compile_definitions(NWPS1Core PRIVATE
  ares=nwps1_ares nall=nwps1_nall PROFILE_PERFORMANCE=1 NW_SNES_NO_JIT=1 NW_IDLE_SKIP=1 NW_SLEEP=1 NW_SPU_BATCH=1
  NW_IO_SYNC=1 NW_DMA_POLL=4 NW_DMA_STALL=64 NW_NO_DEBUG=1 NW_FRAME_ONCE=1 NW_IDLE_EXCEPTION=1
  NW_DMA_CHAIN_BATCH=64 NW_TRACE=0)
target_compile_options(NWPS1Core PRIVATE -O3 -Wno-everything -fexceptions -frtti)
set_target_properties(NWPS1Core PROPERTIES XCODE_ATTRIBUTE_GCC_ENABLE_CPP_EXCEPTIONS YES XCODE_ATTRIBUTE_GCC_ENABLE_CPP_RTTI YES)
target_include_directories(NWPS1Core PRIVATE "${nw_ps1_shadow}"
  "${NW_COLLECTION_ROOT}/Sources/Core/AresSupport" "${nw_ares_root}" "${nw_ares_root}/ares"
  "${nw_ares_root}/nall" "${nw_ares_root}/thirdparty" "${nw_ares_root}/thirdparty/xxhash"
  "${NW_UNIFIED_ROOT}/../OpenPS2/Vendor/ARMSX2/3rdparty/libchdr/include")
target_link_libraries(NWCollectionCore PUBLIC NWPS1Core)
target_include_directories(NWCollectionCore PRIVATE "${nw_ps1_root}")
configure_file("${nw_ps1_root}/openbios/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/OpenBIOS-MIT.txt" COPYONLY)
set(nw_ps1_resources "${nw_ps1_unbranded}"
  "${CMAKE_CURRENT_BINARY_DIR}/OpenBIOS-MIT.txt" ${nw_ps1_brand_resources})
target_sources(ARMSX2iOS PRIVATE "${nw_ps1_root}/NWPS1Disc.swift" "${nw_ps1_root}/NWPS1Pack.swift" ${nw_ps1_resources})
set_source_files_properties(${nw_ps1_resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
