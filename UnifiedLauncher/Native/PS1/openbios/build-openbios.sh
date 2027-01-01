#!/bin/bash
set -euo pipefail
EXPECTED=9b70ced92759da3eae4135d84d88aa1bcc12609b806ffe601155c8760343313c
REFERENCE=936406e1db663fd27def1ea9c6c991a861578060e3c22a835300a61774a2a442
NUGGET=40851b3e9670cf060e00e7ef7a460b10bdd29efb
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$HOME/Library/Caches/NWGamesWayfinderEngine/openbios"; mkdir -p "$WORK"
Z="$WORK/zig-aarch64-macos-0.17.0/zig"
[ -x "$Z" ] || (cd "$WORK" && curl -sSLO https://ziglang.org/download/0.17.0/zig-aarch64-macos-0.17.0.tar.xz && tar xf zig-aarch64-macos-0.17.0.tar.xz && rm zig-aarch64-macos-0.17.0.tar.xz)
[ -d "$WORK/nugget/.git" ] || git clone -q https://github.com/pcsx-redux/nugget "$WORK/nugget"
git -C "$WORK/nugget" checkout -q "$NUGGET"
G="$WORK/gnubin/mipsel-linux-gnu-binutils/2.47/bin"
if [ ! -x "$G/mipsel-linux-gnu-ld" ]; then
  brew fetch --force-bottle mipsel-linux-gnu-binutils >/dev/null
  mkdir -p "$WORK/gnubin"; tar xf "$(brew --cache --force-bottle mipsel-linux-gnu-binutils)" -C "$WORK/gnubin"
  for f in "$G"/*; do chmod u+w "$f"; install_name_tool -change @@HOMEBREW_PREFIX@@/opt/zstd/lib/libzstd.1.dylib /opt/homebrew/opt/zstd/lib/libzstd.1.dylib "$f" 2>/dev/null || true; codesign -f -s - "$f" 2>/dev/null || true; done
fi
B="$WORK/mips-bin"; mkdir -p "$B"
sed -e "s|@ZIG@|$Z|" -e "s|@GNU@|$G/mipsel-linux-gnu-|" "$HERE/gcc-wrapper.py" > "$B/mipsel-none-elf-gcc"
cp "$B/mipsel-none-elf-gcc" "$B/mipsel-none-elf-g++"
for t in objcopy ar; do printf '#!/bin/bash\nexec "%s/mipsel-linux-gnu-%s" "$@"\n' "$G" "$t" > "$B/mipsel-none-elf-$t"; done
cp "$B/mipsel-none-elf-ar" "$B/mipsel-none-elf-gcc-ar"; chmod +x "$B"/*
OURS="openbios/boot/psx.s openbios/kernel/flushcache.s openbios/kernel/setjmp.s openbios/kernel/vectors.s openbios/pio/pio.c
  openbios/sio0/busyloop.s openbios/sio0/cardfasttrack.s"
fresh() {
  rm -rf "$1"; cp -R "$WORK/nugget" "$1"; rm -rf "$1/.git"
  (cd "$1" && rm $OURS && git apply "$HERE/nw-clean.patch")
  (cd "$1" && sed -i '' 's/"[^"]*Realtime Kernel OpenBios - build id/"Realtime kernel from OpenBIOS - build id/' openbios/main/main.c &&
    sed -i '' 's/"[^"]*Control PAD Driver"/"Controller driver (pad)"/' openbios/sio0/driver.c)
  (cd "$1" && grep -rln "atomic_signal_fence" openbios shell common modplayer | xargs sed -i '' 's/atomic_signal_fence(memory_order_consume)/__asm__ volatile("")/g')
}
fresh "$WORK/tree-reference"
(cd "$WORK/tree-reference/openbios" && PATH="$B:$PATH" make BOOT_MODE=fast OPENBIOS_SHELL=shell FORMAT=elf32-tradlittlemips -j2 >"$WORK/build-reference.log" 2>&1)
GOT=$(shasum -a 256 "$WORK/tree-reference/openbios/openbios.bin" | cut -d' ' -f1)
[ "$GOT" = "$REFERENCE" ] || { echo "reference build gives $GOT, expected $REFERENCE (see $WORK/build-reference.log)"; exit 1; }
if [ "${1:-}" = --unbranded ] || [ ! -f "$HERE/nw-shell/art.bin" ] || [ ! -f "$HERE/nw-shell/jingle.bin" ]; then
  cp "$WORK/tree-reference/openbios/openbios.bin" "$HERE/openbios-unbranded.bin"
  echo "openbios-unbranded.bin rebuilt: $GOT"
  exit 0
fi
fresh "$WORK/tree"
mkdir "$WORK/tree/nwshell"
cp "$HERE/nw-shell/main.c" "$HERE/nw-shell/art.h" "$HERE/nw-shell/art.bin" "$HERE/nw-shell/jingle.h" "$HERE/nw-shell/jingle.bin" \
  "$HERE/nw-shell/jingle-rom.ld" "$HERE/nw-shell/Makefile" "$WORK/tree/nwshell/"
cp "$HERE/nw-shell/start-shell.c" "$WORK/tree/openbios/shell/shell.c"
(cd "$WORK/tree/nwshell" && PATH="$B:$PATH" make jingle_rom.o FORMAT=elf32-tradlittlemips >"$WORK/build-jingle.log" 2>&1)
(cd "$WORK/tree/openbios" && PATH="$B:$PATH" make OPENBIOS_SHELL=nwshell FORMAT=elf32-tradlittlemips \
  EXTRA_LDSCRIPT="$WORK/tree/nwshell/jingle-rom.ld" LIBRARIES=../nwshell/jingle_rom.o -j2 >"$WORK/build.log" 2>&1)
JINGLE_AT=$("$G/mipsel-linux-gnu-nm" "$WORK/tree/openbios/openbios.elf" | awk '$3 == "_binary_jingle_bin_start" { print $1 }')
[ "$JINGLE_AT" = bfc4c000 ] || { echo "the jingle is not at 0xbfc4c000, where the shell reads it (see $WORK/build.log)"; exit 1; }
symbols() { "$G/mipsel-linux-gnu-nm" -n -S "$1" | grep -v -e ' _binary_shell_bin_' -e ' _binary_jingle_bin_' -e ' __rom_data_start$' || true; }
if ! diff <(symbols "$WORK/tree-reference/openbios/openbios.elf") <(symbols "$WORK/tree/openbios/openbios.elf") >"$WORK/layout.diff"; then
  echo "the kernel's layout differs from the reference BIOS (see $WORK/layout.diff): resume points saved before would break"; exit 1
fi
GOT=$(shasum -a 256 "$WORK/tree/openbios/openbios.bin" | cut -d' ' -f1)
[ "$GOT" = "$EXPECTED" ] || { echo "openbios.bin sha256 $GOT, expected $EXPECTED: not copied (see $WORK/build.log)"; exit 1; }
cp "$WORK/tree/openbios/openbios.bin" "$HERE/openbios.bin"; echo "openbios.bin rebuilt: $GOT"
