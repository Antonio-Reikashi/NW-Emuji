#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import argparse,json,subprocess
R=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('platform',choices=['device','simulator'])
p.add_argument('-D',dest='defs',action='append',default=[])
p.add_argument('--decrypted-only',choices=['on','off'],default='off')
p.add_argument('--sideload-jit',choices=['on','off'],default='off')
p.add_argument('--pgo',choices=['on','off'],default='on')
p.add_argument('--build-dir',type=Path,default=None);a=p.parse_args()
import os,shlex
a.defs+=[d[2:] if d.startswith('-D') else d for d in shlex.split(os.environ.get('NW_PSP_CMAKE_DEFS',''))]
_defaults=['NW_PSP_IR_DIRECT_THREADED=ON','NW_PSP_IR_DIRECT_LINK=ON','NW_PSP_IR_FUSE_DOWNCOUNT=ON','NW_PSP_IR_SUPERINST=ON','NW_PSP_IR_SUPERINST2=ON','NW_PSP_IR_ADDRFOLD=ON','NW_PSP_IR_LOCAL_SPACE=ON','NW_PSP_IR_THREADED=ON','NW_PSP_IR_PAIRS=ON','NW_PSP_IR_PIN_REGS=OFF','NW_PSP_UNMASKED_MEMORY=OFF','NW_PSP_THREAD_QOS=ON','NW_PSP_SAS_TAKEOVER=ON','NW_TOOLS_DEV_IMPORT=OFF']
_given={d.split('=')[0] for d in a.defs}
a.defs=[d for d in _defaults if d.split('=')[0] not in _given]+a.defs
subprocess.run(['python3',str(R/'Unified/prepare.py')],check=True)
B=a.build_dir.resolve() if a.build_dir else R/'Build'/(('Embedded-Device' if a.platform=='device' else 'Embedded-Simulator')+('-DecryptedOnly' if a.decrypted_only=='on' else '')+('-Sideload' if a.sideload_jit=='on' else ''));B.mkdir(parents=True,exist_ok=True)
revision=json.loads((R/'provenance.json').read_text())['ppssppRevision']
(B/'git-version.cpp').write_text('const char *PPSSPP_GIT_VERSION = "'+revision[:7]+'";\n#define PPSSPP_GIT_VERSION_NO_UPDATE 1\n')
command=['cmake','-S',str(R/'Vendor/ppsspp'),'-B',str(B),'-GXcode','-DCMAKE_TOOLCHAIN_FILE='+str(R/'CMake/iOS.cmake'),'-DIOS_APP_STORE=ON','-DUSE_IAP=OFF','-DHEADLESS=OFF','-DUNITTEST=OFF','-DNW_UNIFIED_ENGINE=ON','-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG -g0','-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -g0','-DCMAKE_XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT=dwarf','-DCMAKE_XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS=NO','-DCMAKE_PROJECT_PPSSPP_INCLUDE='+str(R/'Unified/Integrate.cmake'),
 '-DNW_SYSTEM_CODEC_DIR='+str(R.parent/'OpenVita/OfficialCodec/System'),'-DNW_PSP_SYSTEM_CODECS='+str(R/'Unified/NWSystemCodecs.cpp')]
if a.platform=='simulator':command.append('-DIOS_PLATFORM=SIMULATOR')
command+=['-D'+d for d in a.defs]+['-DNW_DECRYPTED_ONLY='+('ON' if a.decrypted_only=='on' else 'OFF'),'-DNW_SIDELOAD_JIT='+('ON' if a.sideload_jit=='on' else 'OFF')]
profile=R/'PGO/psp-train.profdata'
command.append('-DNW_PSP_PGO_PROFILE='+(str(profile) if a.pgo=='on' and profile.exists() else ''))
with (B/'configure.log').open('w') as log:subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True)
with (B/'build.log').open('w') as log:subprocess.run(['xcodebuild','-project',str(B/'PPSSPP.xcodeproj'),'-scheme','PPSSPP','-configuration','Release','-destination','generic/platform='+('iOS' if a.platform=='device' else 'iOS Simulator'),'-jobs','4','build','CODE_SIGNING_ALLOWED=NO'],stdout=log,stderr=subprocess.STDOUT,check=True)
print(B/'lib/Release/NWPSPEngine.framework')
