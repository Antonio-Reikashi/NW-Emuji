#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
KIT="$(cd "$(dirname "$0")" && pwd)"
APP="$(cd "$1" && pwd)"
NAME= NUP_TID= NUP_TITLES=
. "$APP/nro.conf"
. "$APP/nup.conf"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
TOOLS="$DEVKITPRO/tools/bin"
PY="${NXK_PYTHON:-python3}"
OUT="${OUT:-$APP/build-nup}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
STAGE="$OUT/stage"
rm -rf "$OUT/exefs"
mkdir -p "$OUT/exefs"
OUT="$STAGE" NXK_DEFS="-DNXK_TITLE_ID=${NUP_TID}ULL" "$KIT/build-nro.sh" "$APP" > /dev/null
sed -e "s/@NAME@/$NAME/g" -e "s/@TID@/$NUP_TID/g" "$KIT/nup/npdm.json" > "$OUT/npdm.json"
"$TOOLS/npdmtool" "$OUT/npdm.json" "$OUT/exefs/main.npdm" > /dev/null 2>&1
"$TOOLS/elf2nso" "$STAGE/$NAME.elf" "$OUT/exefs/main" > /dev/null
titles=()
IFS=';' read -ra pairs <<< "$NUP_TITLES"
for t in "${pairs[@]}"; do titles+=(--title "$t"); done
"$PY" "$KIT/tools/make_nup.py" --out "$OUT/$NAME.nup" --title-id "$NUP_TID" --display-version "$VERSION" \
  --exefs "$OUT/exefs" --romfs "$STAGE/romfs" --nacp "$STAGE/$NAME.nacp" --icon "$STAGE/icon.jpg" "${titles[@]}" > /dev/null
shasum -a 256 "$OUT/$NAME.nup"
