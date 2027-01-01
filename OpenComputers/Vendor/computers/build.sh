#!/bin/bash
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
cd "$here"
python3 c64/build.py ios
python3 c64/build.py iossim
bash amiga/build.sh ios release
bash amiga/build.sh sim release
zsh cpc/build.sh
bash zx/build.sh iphoneos
bash zx/build.sh iphonesimulator
for sdk in iphoneos iphonesimulator; do
  mkdir -p "$out/$sdk"
  cp c64/build/$sdk/NWComputerC64.o amiga/build/$sdk/NWComputerAmiga.o "$out/$sdk/"
  cp cpc/build/$([ $sdk = iphoneos ] && echo ios || echo simulator)/NWComputerCPC.o "$out/$sdk/"
  cp zx/build/NWComputerZX-$sdk.o "$out/$sdk/NWComputerZX.o"
done
