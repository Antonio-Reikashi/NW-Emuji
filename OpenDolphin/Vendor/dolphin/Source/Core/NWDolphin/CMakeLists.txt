add_library(DolphinCore SHARED
  NWDolphin.cpp
  NWDolphin.h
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
  PUBLIC_HEADER NWDolphin.h
  OUTPUT_NAME DolphinCore
)
target_link_options(DolphinCore PRIVATE
  "-Wl,-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/exports.txt"
  "-Wl,-dead_strip"
  "-Wl,-install_name,@rpath/DolphinCore.framework/DolphinCore"
)
