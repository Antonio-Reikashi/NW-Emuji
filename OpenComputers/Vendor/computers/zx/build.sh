#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")"
mkdir -p build
flags="-std=c++20 -O2 -fno-vectorize -fvisibility=hidden -fvisibility-inlines-hidden -Wall -Wextra"
for t in ${1:-macosx iphoneos iphonesimulator}; do
    case $t in
    macosx) target=arm64-apple-macos13.0 platform=macos minimum=13.0 ;;
    iphoneos) target=arm64-apple-ios18.0 platform=ios minimum=18.0 ;;
    iphonesimulator) target=arm64-apple-ios18.0-simulator platform=ios-simulator minimum=18.0 ;;
    esac
    sdk=$(xcrun --sdk $t --show-sdk-path)
    version=$(xcrun --sdk $t --show-sdk-version)
    xcrun --sdk $t clang++ $flags -target $target -isysroot "$sdk" -c engine/zx.cpp -o build/$t-raw.o
    xcrun --sdk $t ld -r -arch arm64 -platform_version $platform $minimum "$version" -exported_symbol _NWComputerZX -x build/$t-raw.o -o build/NWComputerZX-$t.o
    rm build/$t-raw.o
done
