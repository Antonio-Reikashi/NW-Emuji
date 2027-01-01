#!/bin/zsh
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
here=${0:A:h}
out=${1:-$here/build}
one() {
    local name=$1 sdk=$2 target=$3
    local root=$(xcrun --sdk $sdk --show-sdk-path)
    mkdir -p $out/$name
    xcrun --sdk $sdk clang -std=gnu11 -O3 -DNDEBUG -fvisibility=hidden -Wall -Wextra -Werror -target $target -isysroot $root -c $here/engine/NWComputerCPC.c -o $out/$name/part.o
    xcrun --sdk $sdk clang -target $target -isysroot $root -nostdlib -r -Wl,-exported_symbol,_NWComputerCPC $out/$name/part.o -o $out/$name/NWComputerCPC.o
    rm $out/$name/part.o
    local symbols=$(nm -gjU $out/$name/NWComputerCPC.o)
    [[ $symbols == _NWComputerCPC ]] || { print "unexpected symbols: $symbols"; exit 1 }
    print "$name: $(stat -f %z $out/$name/NWComputerCPC.o) bytes, imports: $(nm -gju $out/$name/NWComputerCPC.o | tr '\n' ' ')"
}
one macos macosx arm64-apple-macos14.0
one ios iphoneos arm64-apple-ios18.0
one simulator iphonesimulator arm64-apple-ios18.0-simulator
