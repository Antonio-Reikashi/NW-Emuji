#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import os,subprocess,shutil
ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'Build/ArchiveDeps';OUT.mkdir(parents=True,exist_ok=True)
env=os.environ.copy();env['PKG_CONFIG_LIBDIR']='/nonexistent'
def run(args,log):
    subprocess.run([str(x) for x in args],check=True,stdout=log,stderr=subprocess.STDOUT,env=env)
for platform,sdk in [('device','iphoneos'),('simulator','iphonesimulator')]:
    folder=OUT/platform;folder.mkdir(exist_ok=True)
    sdkpath=Path(subprocess.check_output(['xcrun','--sdk',sdk,'--show-sdk-path'],text=True).strip())
    shared=['-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_SYSTEM_NAME=iOS',
            '-DCMAKE_OSX_SYSROOT='+str(sdkpath),'-DCMAKE_OSX_ARCHITECTURES=arm64',
            '-DCMAKE_OSX_DEPLOYMENT_TARGET=18.0','-DCMAKE_C_FLAGS=-mcpu=apple-a12','-DCMAKE_CXX_FLAGS=-mcpu=apple-a12','-DCMAKE_TRY_COMPILE_TARGET_TYPE=EXECUTABLE',
            '-DBUILD_SHARED_LIBS=OFF','-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY',
            '-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY','-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY']
    xz=folder/'xz';archive=folder/'archive'
    with (folder/'build.log').open('w') as log:
        run(['cmake','-S',ROOT/'Vendor/xz','-B',xz,*shared,
             '-DBUILD_TESTING=OFF','-DXZ_NLS=OFF','-DXZ_DOC=OFF','-DXZ_DOXYGEN=OFF',
             '-DXZ_TOOL_XZ=OFF','-DXZ_TOOL_XZDEC=OFF','-DXZ_TOOL_LZMADEC=OFF','-DXZ_TOOL_LZMAINFO=OFF','-DXZ_TOOL_SCRIPTS=OFF',
             '-DXZ_THREADS=no'],log)
        run(['cmake','--build',xz,'--target','liblzma','-j','6'],log)
        run(['cmake','-S',ROOT/'Vendor/libarchive','-B',archive,*shared,
             '-DENABLE_TEST=OFF','-DENABLE_WERROR=OFF','-DENABLE_TAR=OFF','-DENABLE_CPIO=OFF','-DENABLE_CAT=OFF','-DENABLE_UNZIP=OFF',
             '-DENABLE_OPENSSL=OFF','-DENABLE_NETTLE=OFF','-DENABLE_MBEDTLS=OFF','-DENABLE_LIBB2=OFF',
             '-DENABLE_LIBXML2=OFF','-DENABLE_EXPAT=OFF','-DENABLE_PCREPOSIX=OFF','-DENABLE_PCRE2POSIX=OFF',
             '-DENABLE_LZ4=OFF','-DENABLE_LZO=OFF','-DENABLE_ZSTD=OFF','-DENABLE_ACL=OFF','-DENABLE_XATTR=OFF',
             '-DENABLE_ICONV=OFF','-DENABLE_LZMA=ON','-DENABLE_BZip2=ON','-DENABLE_ZLIB=ON',
             '-DHAVE_FUTIMESAT=0','-DHAVE_FORK=0','-DHAVE_VFORK=0','-DHAVE_POSIX_SPAWN=0',
             '-DLIBLZMA_INCLUDE_DIR='+str(ROOT/'Vendor/xz/src/liblzma/api'),
             '-DLIBLZMA_LIBRARY='+str(xz/'liblzma.a'),
             '-DZLIB_LIBRARY='+str(sdkpath/'usr/lib/libz.tbd'),'-DZLIB_INCLUDE_DIR='+str(sdkpath/'usr/include'),
             '-DBZIP2_LIBRARIES='+str(sdkpath/'usr/lib/libbz2.tbd'),'-DBZIP2_INCLUDE_DIR='+str(sdkpath/'usr/include')],log)
        run(['cmake','--build',archive,'--target','archive_static','-j','6'],log)
    print(platform+' archive libraries built',flush=True)
for name,relative,headers in [('Archive','archive/libarchive/libarchive.a',ROOT/'Vendor/libarchive/libarchive'),('LZMA','xz/liblzma.a',ROOT/'Vendor/xz/src/liblzma/api')]:
    public=OUT/'Headers'/name;public.mkdir(parents=True,exist_ok=True)
    if name=='Archive':
        for filename in ['archive.h','archive_entry.h']:shutil.copy2(headers/filename,public/filename)
    else:
        for path in headers.rglob('*.h'):
            target_header=public/path.relative_to(headers);target_header.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(path,target_header)
    target=ROOT/'Vendor'/('NW'+name+'.xcframework')
    if target.exists():shutil.rmtree(target)
    command=['xcodebuild','-create-xcframework']
    for platform in ['device','simulator']:
        command+=['-library',str(OUT/platform/relative),'-headers',str(public)]
    subprocess.run(command+['-output',str(target)],check=True)
print('Archive and LZMA static XCFrameworks ready')
