#!/bin/zsh
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
H=${0:A:h:h}
REV=32a2b828e20612807531592002da4e7296fd2207
URL=https://github.com/dolphin-emu/dolphin.git
SRC=$H/Vendor/dolphin; PGO=1; JOBS=6; KEEP=0; PACKAGE_ONLY=0; DEC=1; JIT=0; BUILD=$H/Build
while (( $# )); do
  case $1 in
    --source) SRC=$2; shift;; --build-dir) BUILD=${2:A}; shift;; --pgo) PGO=1;; --no-pgo) PGO=0;; --jobs) JOBS=$2; shift;; --keep-build) KEEP=1;;
    --package-only) PACKAGE_ONLY=1; KEEP=1;;
    --decrypted-only) DEC=1;;
    --sideload-jit) JIT=1; DEC=1;;
    *) echo "unknown option $1"; exit 2;;
  esac; shift
done
OUT=$H/../OpenPS2/Vendor/Prebuilt/Dolphin; BSUF=""; DECFLAG=ON
(( DEC )) && { OUT=$H/../OpenPS2/Vendor/Prebuilt/Dolphin-DecryptedOnly; BSUF="-decrypted-only"; }
SLICES=(iphoneos iphonesimulator); JITFLAGS=()
(( JIT )) && { OUT=$H/../OpenPS2/Vendor/Prebuilt/Dolphin-Sideload; BSUF="-sideload"; SLICES=(iphoneos); JITFLAGS=(-DNW_JIT_POOL=${H:h}/OpenPS2/Sources/NWJIT); }
PROFILE=$H/PGO/gc-train.profdata

if [[ ! -d $SRC/Source/Core ]]; then
  git clone --filter=blob:none $URL $SRC
  git -C $SRC checkout -q $REV
  while read -r sub sha; do
    git -C $SRC submodule update --init --depth 1 -- $sub >/dev/null 2>&1 || git -C $SRC submodule update --init -- $sub
    git -C $SRC/$sub checkout -q $sha
  done < $H/Patches/submodules-32a2b828.txt
  for p in $H/Patches/[0-9][0-9]-*.diff; do git -C $SRC apply --whitespace=nowarn $p; done
  for p in $H/Patches/[0-9][0-9]-*.diff; do print -r -- "${p:t} $(shasum -a 256 $p | cut -d' ' -f1)"; done > $SRC/.nw-patch-series
fi
[[ ! -d $SRC/.git || $(git -C $SRC rev-parse HEAD) == $REV ]] || { echo "source is not at $REV"; exit 1; }
if [[ -f $SRC/.nw-patch-series ]]; then
  for p in $H/Patches/[0-9][0-9]-*.diff; do print -r -- "${p:t} $(shasum -a 256 $p | cut -d' ' -f1)"; done |
    cmp -s - $SRC/.nw-patch-series ||
    { echo "$SRC was patched with another series than Patches/ (Tools/fetch_source.sh --reapply)"; exit 1; }
fi
SRC=${SRC:A}

FRAMEGEN=$H/../OpenPS2/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal
FL="-mcpu=apple-a12"
(( PGO )) && FL="$FL -fprofile-instr-use=${PROFILE// /\\ } -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date"
WORKSPACE=${H:h}
prefix_map() { print -r -- "-ffile-prefix-map=${1// /\\ }=$2"; }
for slice in $SLICES; do
  (( PACKAGE_ONLY )) && break
  B=$BUILD/$slice$BSUF
  mkdir -p $B
  MAPS="$(prefix_map $B build) $(prefix_map $SRC dolphin) $(prefix_map $WORKSPACE nxstudio)"
  cmake -S $SRC -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=$slice \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_SYSTEM_PROCESSOR=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
    -DUSE_SYSTEM_LIBS=OFF -DENABLE_LTO=ON -DENABLE_TESTS=OFF -DENABLE_LLVM=OFF -DUSE_MGBA=OFF \
    -DUSE_RETRO_ACHIEVEMENTS=OFF -DENCODE_FRAMEDUMPS=OFF -DENABLE_SDL=OFF -DENABLE_ANALYTICS=OFF \
    -DNW_DECRYPTED_ONLY=$DECFLAG -DMACOS_CODE_SIGNING=OFF -DUSE_BUNDLED_MOLTENVK=OFF -DENABLE_VULKAN=OFF -DENABLE_NOGUI=OFF -DENABLE_QT=OFF \
    -DUSE_UPNP=OFF -DUSE_DISCORD_PRESENCE=OFF -DENABLE_AUTOUPDATE=OFF -DENABLE_CUBEB=OFF -DENABLE_CLI_TOOL=OFF \
    $JITFLAGS -DNW_FRAMEGEN_DIR=$FRAMEGEN -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-rename_section,__TEXT,__const,__DATA_CONST,__const -Wl,-rename_section,__TEXT,__cstring,__DATA_CONST,__cstring -Wl,-rename_section,__TEXT,__gcc_except_tab,__DATA_CONST,__gcc_except_tab" \
    -DCMAKE_C_FLAGS="$FL $MAPS" -DCMAKE_CXX_FLAGS="$FL $MAPS" -DCMAKE_OBJC_FLAGS="$FL $MAPS" \
    -DCMAKE_OBJCXX_FLAGS="$FL $MAPS" -DCMAKE_ASM_FLAGS=-mcpu=apple-a12 > $B/configure.log
  ninja -C $B -j $JOBS DolphinCore > $B/build.log
done

FW_DEV=$BUILD/iphoneos$BSUF/Source/Core/NWDolphin/DolphinCore.framework
FW_SIM=$BUILD/iphonesimulator$BSUF/Source/Core/NWDolphin/DolphinCore.framework
if (( JIT )); then
  nm -gU $FW_DEV/DolphinCore | grep -q _nwd_use_jit_pool || { echo "the pool entry is missing"; exit 1; }
  [[ ! -f $H/Tools/key_audit.py ]] || python3 $H/Tools/key_audit.py $FW_DEV/DolphinCore || { echo "key audit failed"; exit 1; }
  strings -a $FW_DEV/DolphinCore | grep -E -e '/(Users|Volumes)/' | head -5 | grep . && { echo "build paths left"; exit 1; }
  rm -rf $OUT/DolphinCore.xcframework; mkdir -p $OUT
  xcodebuild -create-xcframework -framework $FW_DEV -output $OUT/DolphinCore.xcframework >/dev/null
  (( KEEP )) || rm -rf $BUILD
  echo "Prebuilt: $OUT"; exit 0
fi
for fw in $FW_DEV $FW_SIM; do
  if nm -u $fw/DolphinCore | grep -E "pthread_jit_write_protect_np|_jit_write|sys_icache_invalidate|_mprotect$" ; then
    echo "no-JIT audit failed for $fw"; exit 1
  fi
done

if [[ -f $H/Tools/key_audit.py ]]; then
  python3 $H/Tools/key_audit.py $FW_DEV/DolphinCore $FW_SIM/DolphinCore > $BUILD/key-audit$BSUF.txt ||
    { cat $BUILD/key-audit$BSUF.txt; echo "key audit failed"; exit 1; }
fi
for fw in $FW_DEV $FW_SIM; do
  leaked=$(strings -a $fw/DolphinCore | grep -E -e '/(Users|Volumes)/' -e "/${H:h:t}/" | head -5)
  [[ -z $leaked ]] || { echo "build paths left in $fw/DolphinCore:"; print -r -- $leaked; exit 1; }
done

rm -rf $OUT/DolphinCore.xcframework $OUT/Resources
mkdir -p $OUT/Resources
xcodebuild -create-xcframework -framework $FW_DEV -framework $FW_SIM -output $OUT/DolphinCore.xcframework >/dev/null
EXCLUDES=()
while read -r variant pattern; do
  [[ -z $variant || $variant == \#* ]] && continue
  [[ $variant == all || ( $variant == decrypted-only && $DEC == 1 ) ]] && EXCLUDES+=(--exclude $pattern)
done < $H/Tools/sys_data_excludes.txt
rsync -a $EXCLUDES $SRC/Data/Sys/ $OUT/Resources/Sys/
mkdir -p $OUT/Resources/Licenses
cp $SRC/COPYING $OUT/Resources/Licenses/COPYING.txt
cp $SRC/Externals/licenses.md $OUT/Resources/Licenses/Externals-licenses.md
cp -R $SRC/LICENSES $OUT/Resources/Licenses/SPDX
python3 - "$OUT" "$H" "$REV" "$PGO" "$PROFILE" "$DEC" "$FRAMEGEN" "$BUILD" <<'EOF'
import hashlib,json,pathlib,subprocess,sys
out,h,rev,pgo,profile=pathlib.Path(sys.argv[1]),pathlib.Path(sys.argv[2]),sys.argv[3],sys.argv[4]=='1',pathlib.Path(sys.argv[5])
dec=sys.argv[6]=='1'
framegen=pathlib.Path(sys.argv[7])
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
slices={}
for d in sorted((out/'DolphinCore.xcframework').glob('ios-*')):
    binary=d/'DolphinCore.framework/DolphinCore'
    exported=subprocess.run(['nm','-gU',str(binary)],capture_output=True,text=True).stdout.split()
    slices[d.name]={'sha256':sha(binary),'bytes':binary.stat().st_size,'exportedSymbols':sorted(s for s in exported if s.startswith('_nwd_'))}
doc={'component':'DolphinCore.xcframework','console':'Nintendo GameCube and Wii','license':'GPL-2.0-or-later (Dolphin), combined GPL-3.0-or-later',
 'upstream':'https://github.com/dolphin-emu/dolphin','upstreamRevision':rev,
 'submodules':'OpenDolphin/Patches/submodules-32a2b828.txt',
 'patches':[{'path':'OpenDolphin/Patches/'+p.name,'sha256':sha(p)} for p in sorted((h/'Patches').glob('[0-9][0-9]-*.diff'))],
 'execution':'CachedInterpreter only; JitArm64 and the vertex-loader JIT are not compiled (NW_NO_JIT); AllocateExecutableMemory panics; no MAP_JIT; fastmem and the 64 GiB entry-point map are off',
 'cmake':'Release, ThinLTO, CMAKE_SYSTEM_NAME=iOS, arm64, deployment 18.0, A12 CPU, USE_SYSTEM_LIBS=OFF, Metal only (Vulkan/OpenGL/Qt/SDL/cubeb/libusb/hidapi/UPnP/mGBA/RetroAchievements off)',
 'pgo':{'used':pgo,'profile':'OpenDolphin/PGO/'+profile.name,'sha256':sha(profile)},
 'frameInterpolation':{'source':'OpenPS2/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal/NWFrameInterpolator.mm (CMake NW_FRAMEGEN_DIR, ARC)','sha256':sha(framegen/'NWFrameInterpolator.mm'),
  'headerSha256':sha(framegen/'NWFrameInterpolator.h'),'sharedSources':{p.name:sha(p) for p in sorted(framegen.glob('NWFrame*'))},'kernels':'framegen.metal, compiled by the app into its default.metallib'},
 'slices':slices,'resources':'Resources/Sys = Dolphin Data/Sys without the entries of OpenDolphin/Tools/sys_data_excludes.txt'+(' (all and decrypted-only)' if dec else ' (all)')+'; Resources/Licenses',
 'buildPaths':'-ffile-prefix-map: build folder -> build, Dolphin tree -> dolphin, workspace -> nxstudio'}
doc['variant']='decrypted-only' if dec else 'standard'
doc['cmakeOptions']={'NW_DECRYPTED_ONLY':'ON'}
audit=pathlib.Path(sys.argv[8],'key-audit'+('-decrypted-only' if dec else '')+'.txt')
if audit.is_file(): doc['keyAudit']=audit.read_text()
doc['decryptedOnly']=dec
doc['keyFree']=True
if dec:
    doc['decryptedOnlyPatches']=[{'path':'OpenDolphin/Patches/'+p.name,'sha256':sha(p)} for p in sorted((h/'Patches').glob('*decrypted-only*.diff'))]
    doc['decryptedOnlyDetails']={'removed':'Wii common keys (retail, Korean, RVT), vWii Ancast keys, SD key, default console ECC key and signature, root public keys, WiiConnect24 mail key, keys.bin/OTP import, ticket title-key decryption, encrypted partition reads, WAD content, vWii NFS, NAND import and data.bin save crypto',
        'encryptedImages':'nwd_probe/nwd_boot return NWD_ERR_ENCRYPTED_UNSUPPORTED (-2); GameCube discs, unencrypted Wii discs and WIA/RVZ (stored decrypted) are readable'}
(out/'PROVENANCE.json').write_text(json.dumps(doc,indent=2)+'\n')
print(json.dumps(doc['slices'],indent=1)[:800])
EOF
(( KEEP )) || rm -rf $BUILD
echo "Prebuilt: $OUT"
