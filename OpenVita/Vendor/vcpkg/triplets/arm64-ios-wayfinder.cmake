# SPDX-License-Identifier: GPL-3.0-or-later
# Deliberately distinct from arm64-ios-simulator and from stock SDK defaults.
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
set(VCPKG_CMAKE_SYSTEM_NAME iOS)
set(VCPKG_OSX_ARCHITECTURES arm64)
set(VCPKG_OSX_SYSROOT iphoneos)
set(VCPKG_OSX_DEPLOYMENT_TARGET "16.7")
# OpenSSL/FFmpeg also use make/configure; do not rely on CMake-only propagation.
set(VCPKG_C_FLAGS "-miphoneos-version-min=16.7")
set(VCPKG_CXX_FLAGS "-miphoneos-version-min=16.7")
set(VCPKG_LINKER_FLAGS "-miphoneos-version-min=16.7")
set(VCPKG_CMAKE_CONFIGURE_OPTIONS
    "-DCMAKE_OSX_SYSROOT=iphoneos"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=16.7")
