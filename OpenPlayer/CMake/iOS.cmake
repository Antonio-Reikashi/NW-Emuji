# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
include("${CMAKE_CURRENT_LIST_DIR}/../Vendor/ppsspp/cmake/Toolchains/ios.cmake")
remove_definitions(-U__STRICT_ANSI__)
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-U__STRICT_ANSI__>")
