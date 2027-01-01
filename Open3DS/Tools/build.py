#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse,hashlib,json,os,subprocess,sys,tarfile,io
from static_execution import apply_static_execution
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parent/'UnifiedLauncher/Tools'))
from host_slot import host_slot
PIN='11eceda5e0e682a1f44e396bf954a1b9137097ca'
VULKAN_SELECTED='externals/glslang externals/vma externals/vulkan-headers externals/sirit/sirit externals/spirv-tools externals/spirv-headers'.split()
SELECTED='externals/boost externals/nihstro externals/soundtouch externals/dynarmic externals/fmt externals/enet externals/inih/inih externals/libressl externals/teakra externals/lodepng/lodepng externals/zstd externals/libyuv externals/dds-ktx externals/oaknut dist/compatibility_list externals/xxHash externals/libretro-common/libretro-common externals/cryptopp externals/microtar'.split()
NW_STATE_FORMAT=1
SERIES={'ba9538d2378e':'02d88f929c06','58df017e1971':'02d88f929c06','fa8326b3bdf3':'6f4c17103603'}
WITHHELD=('src/core/hw/default_keys.h','src/core/hle/service/http/ctr-common-1-cert.h','src/core/hle/service/http/ctr-common-1-key.h')
SYSTEM_ARCHIVES='externals/open_source_archives'
WITHHELD+=tuple(f'{SYSTEM_ARCHIVES}/{name}' for name in ('Readme.md','include/bad_word_list.app.romfs.h','include/country_list.app.romfs.h','include/mii.app.romfs.h','include/shared_font.app.romfs.h'))
def stamp_revision(source,patches):
    revision=hashlib.sha1(f'azahar:{PIN}:nw-state-format:{NW_STATE_FORMAT}'.encode()).hexdigest()
    patchset=hashlib.sha256(b''.join(name.encode()+b'\0'+(ROOT/'Patches'/name).read_bytes() for name in patches)).hexdigest()
    tag=f'nw{NW_STATE_FORMAT}-{SERIES.get(patchset[:12],patchset[:12])}'
    for name,value in (('GIT-COMMIT',revision),('GIT-TAG',tag)):
        path=source/name
        if not path.exists() or path.read_text().strip()!=value:path.write_text(value+'\n')
    return revision,tag
def run(args,**kwargs):return subprocess.run(list(map(str,args)),check=True,**kwargs)
PATCHES=['user-path-reentry.patch','fastinterp-diagnostics.patch','software-worker-limit.patch','simulator-private-texel.patch','libretro-vulkan-synchronization.patch','simulator-index-rebase.patch','shader-cache-checkpoint.patch','large-screen-geometry.patch','http-no-builtin-clcert.patch','decrypted-only-without-libressl.patch','nw-shader-prepare-pacing-stats.patch','nw-prepare-skip.patch','nw-savestate-aac-reset.patch','nw-fastinterp-zero-cache.patch','emuji-default-username.patch','emuji-system-archives.patch','nw-system-aac.patch','azahar-surface-recycling.patch','nw-async-unseen-pipelines.patch','nw-keep-unchanged-picture.patch','nw-language-before-start.patch','nw-null-sampler.patch','nw-state-file-type.patch','nw-shader-cache-version.patch','nw-prepare-parallel.patch','nw-fastinterp-planned.patch']
def patchset_digest():
    return hashlib.sha256(b''.join(name.encode()+b'\0'+(ROOT/'Patches'/name).read_bytes() for name in PATCHES)).hexdigest()
def prepare(renderer="software"):
    vendor=ROOT/'Vendor/Azahar'
    checkout=(vendor/'.git').exists()
    if checkout:
        assert subprocess.check_output(['git','-C',vendor,'rev-parse','HEAD'],text=True).strip()==PIN
        assert not subprocess.check_output(['git','-C',vendor,'diff','--name-only'],text=True).strip(),'Dirty Azahar checkout'
    source=ROOT/'Build/Source'
    stamp=source/'.nw-applied-patches'
    if (source/'CMakeLists.txt').exists() and (not stamp.exists() or stamp.read_text().strip()!=patchset_digest()):
        import shutil
        shutil.rmtree(source)
    if not (source/'CMakeLists.txt').exists():
        source.mkdir(parents=True,exist_ok=True)
        if checkout:
            with tarfile.open(fileobj=io.BytesIO(subprocess.check_output(['git','-C',vendor,'archive',PIN]))) as archive:
                archive.extractall(source,members=[m for m in archive.getmembers() if m.name not in WITHHELD],filter='data')
        else:
            import shutil
            skipped=set(SELECTED+VULKAN_SELECTED+list(WITHHELD))
            shutil.copytree(vendor,source,dirs_exist_ok=True,symlinks=True,
                            ignore=lambda folder,names:[n for n in names if (Path(folder)/n).relative_to(vendor).as_posix() in skipped])
    for relative in WITHHELD:
        (source/relative).unlink(missing_ok=True)
    for relative in SELECTED+(VULKAN_SELECTED if renderer=="vulkan" else []):
        target=vendor/relative
        assert (target/'CMakeLists.txt').exists() or any(target.iterdir()),f'Missing dependency: {relative}'
        link=source/relative
        link.parent.mkdir(parents=True,exist_ok=True)
        if link.is_dir() and not link.is_symlink() and not any(link.iterdir()):link.rmdir()
        if not link.exists():link.symlink_to(target.resolve(),target_is_directory=True)
    apply_static_execution(source)
    if not stamp.exists():
        for name in PATCHES:
            patch=ROOT/'Patches'/name
            run(['git','apply','--check',patch],cwd=source)
            run(['git','apply',patch],cwd=source)
        stamp.write_text(patchset_digest()+'\n')
    from make_system_archives import write_headers
    write_headers(source/SYSTEM_ARCHIVES/'include')
    stamp_revision(source,PATCHES)
    return source
if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('platform',choices=['simulator','device','host']);parser.add_argument('--renderer',choices=['software','vulkan'],default='software');parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--decrypted-only',action='store_true',default=True)
    parser.add_argument('--sideload-jit',action='store_true',help='Sideload edition: recompilers through the shared pool, in separate source and build folders')
    parser.add_argument('--pgo',choices=['on','off','generate'],default='on');args=parser.parse_args()
    with host_slot('AZAHAR',wait_seconds=900):
        source=prepare(args.renderer);build=ROOT/'Build'/(args.platform+('-vulkan' if args.renderer=='vulkan' else '')+('-decrypted' if args.decrypted_only else '')+('-sideload' if args.sideload_jit else ''))
        if args.sideload_jit:
            from sideload_jit import sideload_source
            source=sideload_source(source)
        command=['cmake','-S',source,'-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_POLICY_VERSION_MINIMUM=3.5','-DENABLE_LIBRETRO=ON','-DENABLE_VULKAN='+('ON' if args.renderer=='vulkan' else 'OFF'),'-DENABLE_SOFTWARE_RENDERER=ON','-DENABLE_BUILTIN_KEYBLOB=OFF','-DENABLE_TESTS=OFF','-DENABLE_LTO=OFF','-DCITRA_WARNINGS_AS_ERRORS=OFF',f'-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES={ROOT}/Integration/Integrate.cmake',f'-DNW_3DS_INTEGRATION={ROOT}/Integration','-DNW_DECRYPTED_ONLY='+('ON' if args.decrypted_only else 'OFF')]
        command += ['-DNW_SIDELOAD_JIT='+('ON' if args.sideload_jit else 'OFF')]
        pgo=ROOT/'PGO/3ds-train.profdata'
        if args.pgo=='on':
            assert pgo.is_file(),'Missing PGO profile; use --pgo off or regenerate it'
            command += [f'-DNW_PGO_PROFILE={pgo}','-DNW_PGO_GENERATE=OFF']
        else:
            command += ['-DNW_PGO_PROFILE=','-DNW_PGO_GENERATE='+('ON' if args.pgo=='generate' else 'OFF')]
        if args.platform!='host':command += ['-DCMAKE_SYSTEM_NAME=iOS','-DIOS=ON','-DCMAKE_OSX_ARCHITECTURES=arm64','-DCMAKE_OSX_DEPLOYMENT_TARGET=16.0',f'-DCMAKE_OSX_SYSROOT={"iphonesimulator" if args.platform=="simulator" else "iphoneos"}']
        if args.renderer=='vulkan':
            if args.platform=='host':raise SystemExit('The Vulkan renderer supports iOS targets only')
            slice='ios-arm64_x86_64-simulator' if args.platform=='simulator' else 'ios-arm64'
            molten=ROOT/'Vendor/MoltenVK-1.4.1/MoltenVK/MoltenVK/static/MoltenVK.xcframework'/slice/'libMoltenVK.a'
            assert molten.is_file(),'Run Tools/fetch_moltenvk.py before the Vulkan build'
            command += [f'-DNW_MOLTENVK_LIBRARY={molten}']
        run(command);run(['cmake','--build',build,'--target','citra_libretro','-j',args.jobs])
        files=[p for p in (build/'bin').rglob('NW3DSEngine*') if p.is_file() and p.suffix not in {'.plist','.h'}]
        receipt={'revision':PIN,'platform':args.platform,'backend':'FastInterp','renderer':args.renderer,'cpuJitCompiled':args.sideload_jit,'shaderJitCompiled':args.sideload_jit,'unsupportedInstructionCounter':True,'runtimeVerified':False,'releaseAuditComplete':False,'builtInKeyblob':False,'decryptedOnly':args.decrypted_only,'stateRevision':stamp_revision(source,PATCHES)[0],'buildTag':stamp_revision(source,PATCHES)[1],'pgo':args.pgo,'pgoProfileSHA256':hashlib.sha256(pgo.read_bytes()).hexdigest() if args.pgo=='on' else None,'sharedSources':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted((ROOT.parent/'OpenPS2/Vendor/ARMSX2/pcsx2/GS/Renderers/Metal').glob('NWFrame*'))},'artifacts':[{'path':str(p),'sha256':hashlib.sha256(p.read_bytes()).hexdigest()} for p in files]}
        (build/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
