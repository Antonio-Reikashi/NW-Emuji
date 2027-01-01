# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
get_filename_component(NW_PREFIX_WORKSPACE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(NW_PREFIX_HOME "$ENV{HOME}")
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-ffile-prefix-map=${NW_PREFIX_WORKSPACE}=nxstudio>")
if(NOT NW_PREFIX_HOME STREQUAL "")
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-ffile-prefix-map=${NW_PREFIX_HOME}=home>")
endif()

set(NW_SWIFT_PREFIX_MAP "-file-prefix-map \"${NW_PREFIX_WORKSPACE}=nxstudio\" -enable-upcoming-feature ConciseMagicFile")
