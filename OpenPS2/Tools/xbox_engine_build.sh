#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
HERE=$(cd "$(dirname "$0")/../.." && pwd)
SRC=$(cd "${1:-$HERE/OpenXbox/Vendor/xbox}" && pwd)
OUT=${2:-$HERE/OpenPS2/Vendor/Prebuilt/Xbox}
WORK=${NW_XBOX_WORK:-$HOME/Library/Caches/NWXboxEngineBuild}
VK=${NW_XBOX_VULKAN:-$HERE/OpenVita/Build/moltenvk/static/MoltenVK.xcframework}
METAL="$HERE/OpenPS2/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal"
JOBS=${JOBS:-8}
[ -f "$VK/ios-arm64/libMoltenVK.a" ] || { echo "MoltenVK not found at $VK: run OpenVita/Tools/build_moltenvk.py or set NW_XBOX_VULKAN" >&2; exit 1; }
FLAGS="-mcpu=apple-a12 -flto=thin '-ffile-prefix-map=$SRC=xbox' '-ffile-prefix-map=$WORK=build' '-ffile-prefix-map=$HERE=NXStudio'"
LINK="-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const -Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring -Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab"
slice() {
  local b="$WORK/$2"
  cmake -G Ninja -S "$SRC/apple" -B "$b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT="$(xcrun --sdk $1 --show-sdk-path)" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
    -DXBOXC_PROFILE="$SRC/pgo/xbox.profdata" -DXBOXC_VULKAN="$VK/$3/libMoltenVK.a" -DXBOXC_SHARED_METAL="$METAL" -DCMAKE_SHARED_LINKER_FLAGS="$LINK -Wl,-object_path_lto,$b/lto.o" \
    -DCMAKE_C_FLAGS="$FLAGS" -DCMAKE_CXX_FLAGS="$FLAGS" -DCMAKE_OBJCXX_FLAGS="$FLAGS" > "$WORK/$2-configure.log" 2>&1
  cmake --build "$b" --target NWXboxCore -j "$JOBS" > "$WORK/$2-build.log" 2>&1
}
failed() { echo "$1 slice failed" >&2; /usr/bin/grep -hE "error|Undefined|\"_" "$WORK/$1"-*.log | head -20 >&2; exit 1; }
mkdir -p "$WORK" "$OUT"
slice iphoneos device ios-arm64 & D=$!
slice iphonesimulator simulator ios-arm64_x86_64-simulator & S=$!
wait $D || failed device
wait $S || failed simulator
rm -rf "$OUT/NWXboxCore.xcframework"
xcodebuild -create-xcframework -framework "$WORK/device/NWXboxCore.framework" -framework "$WORK/simulator/NWXboxCore.framework" -output "$OUT/NWXboxCore.xcframework"
for s in ios-arm64 ios-arm64-simulator; do
  shasum -a 256 "$OUT/NWXboxCore.xcframework/$s/NWXboxCore.framework/NWXboxCore"
done
