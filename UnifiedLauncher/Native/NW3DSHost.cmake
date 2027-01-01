# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
if(NW_EXPERIMENTAL_ENGINE_SLICES)
  target_sources(ARMSX2iOS PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/NW3DSSession.mm"
    "${CMAKE_CURRENT_LIST_DIR}/NW3DSPlayer.swift"
    "${CMAKE_CURRENT_LIST_DIR}/NW3DSControls.swift")
  target_sources(ARMSX2iOS PRIVATE "${CMAKE_CURRENT_LIST_DIR}/NW3DSCacheSeeds.swift")
  set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/NW3DSSession.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-fexceptions;-frtti")
  target_link_libraries(ARMSX2iOS PRIVATE "-framework AVFoundation" "-framework GameController" "-framework QuartzCore" "-framework Metal")
endif()
