#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
HERE=$(cd "$(dirname "$0")/../.." && pwd)
SRC=$(cd "${1:-$HERE/OpenWiiU}" && pwd)
JIT=${NW_WIIU_SIDELOAD_JIT:-}
OUT=${2:-$HERE/OpenPS2/Vendor/Prebuilt/WiiU${JIT:+-Sideload}}
WORK=${NW_WIIU_WORK:-$HOME/Library/Caches/NWWiiUEngineBuild${JIT:+-sideload}}
MAPS="$SRC=wiiu;$WORK=build;$HERE=NXStudio"
mkdir -p "$WORK"
slice() {
  local sdk=$(xcrun --sdk $1 --show-sdk-path) b="$WORK/$2"
  cmake -G Ninja -S "$SRC/core" -B "$b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT="$sdk" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
    -DCMAKE_C_FLAGS=-mcpu=apple-a12 -DCMAKE_CXX_FLAGS=-mcpu=apple-a12 -DCMAKE_OBJC_FLAGS=-mcpu=apple-a12 -DCMAKE_OBJCXX_FLAGS=-mcpu=apple-a12 -DCMAKE_ASM_FLAGS=-mcpu=apple-a12 \
    -DNW_WIIU_SOURCE="$SRC/Cemu" -DNW_WIIU_INTERP="$SRC/interp;$SRC/interp/include" -DNW_WIIU_DEPS="$SRC/deps" \
    -DNW_WIIU_ZSTD="$SRC/third_party/zstd" -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const -Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring -Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab" \
    -DNW_WIIU_PREFIX_MAP="$MAPS" ${JIT:+-DNW_SIDELOAD_JIT=ON -DNW_WIIU_JIT_POOL="$HERE/OpenPS2/Sources/NWJIT"}
  ninja -C "$b" -j${JOBS:-4} -k 0 NWWiiUCore
}
slice iphoneos device
[ -n "$JIT" ] || slice iphonesimulator simulator
D="$WORK/device/NWWiiUCore.framework"
S="$WORK/simulator/NWWiiUCore.framework"
mkdir -p "$OUT"; rm -rf "$OUT/NWWiiUCore.xcframework"
if [ -n "$JIT" ]; then
  xcodebuild -create-xcframework -framework "$D" -output "$OUT/NWWiiUCore.xcframework"
else
  xcodebuild -create-xcframework -framework "$D" -framework "$S" -output "$OUT/NWWiiUCore.xcframework"
fi
for s in ios-arm64 ios-arm64-simulator; do
  [ -d "$OUT/NWWiiUCore.xcframework/$s" ] || continue
  shasum -a 256 "$OUT/NWWiiUCore.xcframework/$s/NWWiiUCore.framework/NWWiiUCore"
done
