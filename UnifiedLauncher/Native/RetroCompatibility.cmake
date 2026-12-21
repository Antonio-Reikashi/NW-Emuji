set(nw_gba_compat_root "${CMAKE_CURRENT_BINARY_DIR}/NWRetroCompatibility/GBA")
set(nw_gba_source "${NW_COLLECTION_ROOT}/Sources/Core/NWSkyGBA.c")
set(nw_retro_patch "${CMAKE_CURRENT_LIST_DIR}/../Tools/prepare_retro_compat.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${nw_retro_patch}"
  "${NW_COLLECTION_ROOT}/Vendor/SkyEmu/src/arm7.h"
  "${nw_gba_source}" "${NW_COLLECTION_ROOT}/Sources/Core/NWSkyNDS.inc")
execute_process(COMMAND python3 "${nw_retro_patch}" "${NW_COLLECTION_ROOT}" "${nw_gba_compat_root}"
  COMMAND_ERROR_IS_FATAL ANY)
list(REMOVE_ITEM NW_COLLECTION_CORE_SOURCES "${nw_gba_source}")
list(APPEND NW_COLLECTION_CORE_SOURCES "${nw_gba_compat_root}/Sources/Core/NWSkyGBA.c")
