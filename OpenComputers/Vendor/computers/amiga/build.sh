#!/bin/bash
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
TARGET="${1:-macos}"
FLAVOR="${2:-release}"
WORK="$HERE/build/Core"
OUT="$HERE/build/$TARGET-$FLAVOR"

case "$TARGET" in
  macos) SDK=macosx; TRIPLE=arm64-apple-macosx15.0 ;;
  ios) SDK=iphoneos; TRIPLE=arm64-apple-ios18.0 ;;
  sim) SDK=iphonesimulator; TRIPLE=arm64-apple-ios18.0-simulator ;;
  *) echo "macos | ios | sim"; exit 2 ;;
esac

if [ ! -d "$WORK" ] || [ "${NW_CLEAN:-0}" = 1 ]; then
  rm -rf "$WORK"
  mkdir -p "$HERE/build"
  cp -R "$HERE/src/Core" "$WORK"
  for p in "$HERE"/patches/*.patch; do
    [ -f "$p" ] && patch -f -s -p2 -E -d "$WORK" < "$p"
  done
fi

mkdir -p "$OUT"
SYSROOT="$(xcrun --sdk $SDK --show-sdk-path)"
python3 "$HERE/tools/ninja.py" "$HERE" "$WORK" "$OUT" "$TRIPLE" "$SYSROOT" "$FLAVOR"
ninja -C "$OUT" -j6 ${NW_NINJA:-}

if [ "$FLAVOR" = release ]; then
  mkdir -p "$HERE/build/$SDK"
  cp -c -f "$OUT/NWComputerAmiga.o" "$HERE/build/$SDK/NWComputerAmiga.o"
fi
