#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
KIT="$(cd "$(dirname "$0")" && pwd)"
APP="$(cd "$1" && pwd)"
NAME= TITLE= VERSION= SOURCES= ASSETS= EXTRA_CFLAGS= INCLUDES=
. "$APP/nro.conf"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
A64="$DEVKITPRO/devkitA64/bin"
TOOLS="$DEVKITPRO/tools/bin"
PY="${NXK_PYTHON:-python3}"
OUT="${OUT:-$APP/build}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
rm -rf "$OUT/obj" "$OUT/romfs" "$OUT/gen"
mkdir -p "$OUT/obj" "$OUT/romfs/shaders" "$OUT/gen"
"$TOOLS/uam" -s vert -o "$OUT/romfs/shaders/nk_vsh.dksh" "$KIT/shaders/nk_vsh.glsl"
"$TOOLS/uam" -s frag -o "$OUT/romfs/shaders/nk_fsh.dksh" "$KIT/shaders/nk_fsh.glsl"
(cd "$APP" && "$PY" $ASSETS --out "$OUT/romfs" --gen "$OUT/gen" --icon "$OUT/icon.jpg")
ARCH="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
CFLAGS="-O2 -Wall -ffunction-sections -fdata-sections $ARCH -D__SWITCH__ -ffile-prefix-map=$APP=app -ffile-prefix-map=$KIT=nxk -ffile-prefix-map=$OUT=out -ffile-prefix-map=$DEVKITPRO=dkp"
CFLAGS="$CFLAGS ${NXK_DEFS:-}"
INC="-I$OUT/gen -I$KIT/include -I$DEVKITPRO/libnx/include -I$DEVKITPRO/portlibs/switch/include"
for d in $INCLUDES; do INC="$INC -I$APP/$d"; done
objs=()
for src in "$KIT"/source/*.c $(for s in $SOURCES; do echo "$APP/$s"; done); do
  o="$OUT/obj/$(basename "${src%.c}").o"
  "$A64/aarch64-none-elf-gcc" $CFLAGS $EXTRA_CFLAGS $INC -c "$src" -o "$o"
  objs+=("$o")
done
"$A64/aarch64-none-elf-gcc" -specs="$DEVKITPRO/libnx/switch.specs" $ARCH -Wl,--gc-sections "${objs[@]}" \
  -L"$DEVKITPRO/portlibs/switch/lib" -L"$DEVKITPRO/libnx/lib" -ldeko3d -lz -lnx -lm -o "$OUT/$NAME.elf"
"$TOOLS/nacptool" --create "$TITLE" "Nihon-go Wayfinder" "$VERSION" "$OUT/$NAME.nacp"
"$TOOLS/elf2nro" "$OUT/$NAME.elf" "$OUT/$NAME.nro" --icon="$OUT/icon.jpg" --nacp="$OUT/$NAME.nacp" --romfsdir="$OUT/romfs"
shasum -a 256 "$OUT/$NAME.nro"
