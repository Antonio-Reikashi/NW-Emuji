set(NW_DOLPHIN_HEADER NWDolphin.h)
if(NW_JIT_POOL)
  file(READ NWDolphin.h nw_dolphin_header)
  string(REPLACE "NWD_API const char* nwd_version(void);" "NWD_API const char* nwd_version(void);\nNWD_API int nwd_use_jit_pool(const void* table);\nNWD_API int nwd_uses_jit(void);" nw_dolphin_header "${nw_dolphin_header}")
  set(NW_DOLPHIN_HEADER "${CMAKE_CURRENT_BINARY_DIR}/NWDolphin.h")
  file(WRITE "${NW_DOLPHIN_HEADER}" "${nw_dolphin_header}")
endif()
add_library(DolphinCore SHARED
  NWDolphin.cpp
  ${NW_DOLPHIN_HEADER}
)
target_link_libraries(DolphinCore PRIVATE
  core
  uicommon
  inputcommon
  audiocommon
  videocommon
  "-framework Foundation"
  "-framework CoreFoundation"
  "-framework Metal"
  "-framework QuartzCore"
  "-framework AudioToolbox"
  "-framework AVFoundation"
  "-framework UIKit"
  "-framework Security"
  "-framework SystemConfiguration"
  "-framework CFNetwork"
  "-framework CoreGraphics"
  "-framework IOSurface"
  iconv
  z
)
set_target_properties(DolphinCore PROPERTIES
  FRAMEWORK TRUE
  FRAMEWORK_VERSION A
  MACOSX_FRAMEWORK_IDENTIFIER org.nihongowayfinder.emuji.dolphincore
  MACOSX_FRAMEWORK_SHORT_VERSION_STRING "1.0"
  MACOSX_FRAMEWORK_BUNDLE_VERSION "1"
  PUBLIC_HEADER ${NW_DOLPHIN_HEADER}
  OUTPUT_NAME DolphinCore
)
target_link_options(DolphinCore PRIVATE
  "-Wl,-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/exports.txt"
  "-Wl,-dead_strip"
  "-Wl,-install_name,@rpath/DolphinCore.framework/DolphinCore"
)
