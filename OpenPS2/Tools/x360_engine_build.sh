#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
HERE=$(cd "$(dirname "$0")/../.." && pwd)
SRC=$(cd "${1:-$HERE/OpenX360/Vendor/xenia}" && pwd)
JIT=${NW_X360_SIDELOAD_JIT:-}
OUT=${2:-$HERE/OpenPS2/Vendor/Prebuilt/X360${JIT:+-Sideload}}
WORK=${NW_X360_WORK:-$HOME/Library/Caches/NWX360EngineBuild${JIT:+-sideload}}
SHARED="$HERE/OpenPS2/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal"
[ -n "$JIT" ] && PROCESSOR="" || PROCESSOR="-DXE_NO_JIT=1"
FLAGS="-mcpu=apple-a12 $PROCESSOR -DXE_NO_MESSAGE_BOXES=1 -DXE_NW_CORE_BUILD=1 '-ffile-prefix-map=$SRC=xenia' '-ffile-prefix-map=$WORK=build' '-ffile-prefix-map=$HERE=NXStudio'"
mkdir -p "$WORK"
slice() {
  local sdk=$(xcrun --sdk $1 --show-sdk-path) b="$WORK/$2"
  cmake -G Ninja -S "$SRC" -B "$b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT="$sdk" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
    -DXE_HEADLESS=ON -DXE_NW_CORE=ON -DXE_NW_CORE_METAL=ON -DXE_METAL_DXIL=OFF \
    -DXE_NW_METAL_SHARED="$SHARED" -DXENIA_ENABLE_LTO=OFF -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-dead_strip -Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const -Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring -Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab" \
    -DCMAKE_CXX_FLAGS="$FLAGS" -DCMAKE_C_FLAGS="$FLAGS" -DCMAKE_OBJCXX_FLAGS="$FLAGS" -DCMAKE_ASM_FLAGS=-mcpu=apple-a12 \
    ${JIT:+-DXE_NW_CORE_WITH_JIT=ON -DXE_NW_JIT_POOL="$HERE/OpenPS2/Sources/NWJIT" -DXE_RELEASE_DEBUG_FLAG=-gline-tables-only}
  [ -f "$b/version.h" ] || printf '#ifndef GENERATED_VERSION_H_\n#define GENERATED_VERSION_H_\n#define XE_BUILD_BRANCH "x360c"\n#define XE_BUILD_COMMIT "export"\n#define XE_BUILD_COMMIT_SHORT "export"\n#define XE_BUILD_DATE __DATE__\n#define XE_BUILD_VERSION "x360c"\n#endif\n' > "$b/version.h"
  cmake --build "$b" --target NWX360Core -j${JOBS:-7}
}
slice iphoneos device
[ -n "$JIT" ] || slice iphonesimulator simulator
D=$(find "$WORK/device/bin" -maxdepth 3 -name NWX360Core.framework | head -1)
[ -n "$JIT" ] || S=$(find "$WORK/simulator/bin" -maxdepth 3 -name NWX360Core.framework | head -1)
mkdir -p "$OUT"; rm -rf "$OUT/NWX360Core.xcframework"
xcodebuild -create-xcframework -framework "$D" ${S:+-framework "$S"} -output "$OUT/NWX360Core.xcframework"
for s in ios-arm64 ios-arm64-simulator; do
  [ -d "$OUT/NWX360Core.xcframework/$s" ] || continue
  shasum -a 256 "$OUT/NWX360Core.xcframework/$s/NWX360Core.framework/NWX360Core"
done
