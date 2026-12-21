#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
HERE=$(cd "$(dirname "$0")/../.." && pwd)
SRC=$(cd "${1:-$HERE/OpenWiiU}" && pwd)
OUT=${2:-$HERE/OpenPS2/Vendor/Prebuilt/WiiU}
WORK=${NW_WIIU_WORK:-$HOME/Library/Caches/NWWiiUEngineBuild}
LOCKS=${NW_BUILD_LOCKS:-}
MAPS="$SRC=wiiu;$WORK=build;$HERE=NXStudio"
if [ -n "$LOCKS" ] && [ -z "${NW_WIIU_LOCK_HELD:-}" ]; then
  LOCK=$LOCKS/build2.lock
  until [ ! -e "$LOCKS/quiet.lock" ] && mkdir "$LOCK" 2>/dev/null; do sleep 15; done
  echo "wiiu engine build pid $$ $(date '+%H:%M:%S')" > "$LOCK/owner"
  trap 'rm -rf "$LOCK"' EXIT
fi
mkdir -p "$WORK"
slice() {
  local sdk=$(xcrun --sdk $1 --show-sdk-path) b="$WORK/$2"
  cmake -G Ninja -S "$SRC/core" -B "$b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT="$sdk" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=26.0 \
    -DNW_WIIU_SOURCE="$SRC/Cemu" -DNW_WIIU_INTERP="$SRC/lab;$SRC/lab/include" -DNW_WIIU_DEPS="$SRC/deps" \
    -DNW_WIIU_ZSTD="$SRC/third_party/zstd" -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const -Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring -Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab" \
    -DNW_WIIU_PREFIX_MAP="$MAPS"
  ninja -C "$b" -j4 -k 0 NWWiiUCore
}
slice iphoneos device
slice iphonesimulator simulator
D="$WORK/device/NWWiiUCore.framework"
S="$WORK/simulator/NWWiiUCore.framework"
mkdir -p "$OUT"; rm -rf "$OUT/NWWiiUCore.xcframework"
xcodebuild -create-xcframework -framework "$D" -framework "$S" -output "$OUT/NWWiiUCore.xcframework"
for s in ios-arm64 ios-arm64-simulator; do
  shasum -a 256 "$OUT/NWWiiUCore.xcframework/$s/NWWiiUCore.framework/NWWiiUCore"
done
