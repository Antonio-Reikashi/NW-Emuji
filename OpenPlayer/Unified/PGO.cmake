# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
option(NW_PSP_PGO_GENERATE "Instrument the emulator targets for PGO training" OFF)
set(NW_PSP_PGO_PROFILE "" CACHE FILEPATH "Merged .profdata for -fprofile-instr-use")
function(nw_psp_pgo)
 foreach(NW_PGO_TARGET Core GPU Common)
  if(NOT TARGET ${NW_PGO_TARGET})
   continue()
  endif()
  if(NW_PSP_PGO_GENERATE)
   target_compile_options(${NW_PGO_TARGET} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-fprofile-instr-generate>")
  elseif(NW_PSP_PGO_PROFILE)
   target_compile_options(${NW_PGO_TARGET} PRIVATE
    "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-fprofile-instr-use=${NW_PSP_PGO_PROFILE}>"
    "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Wno-profile-instr-unprofiled>"
    "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Wno-profile-instr-out-of-date>"
    "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Wno-backend-plugin>")
  endif()
 endforeach()
 if(NW_PSP_PGO_GENERATE)
  foreach(NW_PGO_LINK PPSSPPHeadless PPSSPP)
   if(TARGET ${NW_PGO_LINK})
    target_link_options(${NW_PGO_LINK} PRIVATE -fprofile-instr-generate)
   endif()
  endforeach()
 endif()
endfunction()
cmake_language(DEFER CALL nw_psp_pgo)
