#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import argparse,subprocess,os,shutil
R=Path(__file__).resolve().parents[1];I=R/'Vendor/ARMSX2/platforms/ios'
p=argparse.ArgumentParser();p.add_argument('platform',choices=['simulator','device']);p.add_argument('--sign',action='store_true');p.add_argument('--jit',action='store_true',help='Enable debugger-assisted JIT only in a development-signed device build');p.add_argument('--decoded-interpreter',action='store_true',help='Opt into the static decoded-block EE interpreter prototype; no executable code generation');p.add_argument('--team',default=None);
p.add_argument('--profile-interpreter',action='store_true',help='Sample EE/IOP/VU costs; diagnostics only, default OFF')
p.add_argument('--three-ds-renderer',choices=['software','vulkan'],default='vulkan',help='Reviewed experimental 3DS framework renderer')
p.add_argument('--experimental-device-3ds',action='store_true',help='Explicit signed-device 3DS development tests; no public distribution enablement')
p.add_argument('--experimental-engine-slices',action='store_true',help='Simulator-only 3DS and Vita CPU bring-up components; no game availability claim')
p.add_argument('--distribution',choices=['unified','split'],default='unified',help='Unified PS2/PSP/Vita/3DS host by default; split preserves the standalone permissive Collection')
p.add_argument('--emuji-retro', action=argparse.BooleanOptionalAction, default=None, help='Bundle the native retro cores (default for the unified build)')
p.add_argument('--jobs',type=int,choices=range(1,9),default=2,help='Maximum parallel compiler jobs (1..8)')
p.add_argument('--fpu-aapcs',action='store_true',help='Opt into exact FPU interpreter ABI optimization')
p.add_argument('--nop-dispatch',action='store_true',help='Opt into NOP dispatch optimization')
p.add_argument('--frame-benchmark',action='store_true',help='Enable validated fixed emulated-frame timing diagnostics')
p.add_argument('--vu-thinlto',action='store_true',help='Opt into static cross-file optimization for VU and exact FPU only')
p.add_argument('--vu-flags-thinlto',action='store_true',help='Include exact MAC/STATUS flag helpers in selective ThinLTO')
p.add_argument('--hot-cpu',choices=['OFF','apple-a10','apple-a12'],default='OFF',help='Opt-in CPU target for the VU/math cluster; default preserves the existing baseline')
p.add_argument('--hot-tune',default='',help='Independent Apple CPU tuning token, validated by the cross compiler')
p.add_argument('--hot-cpu-include-mtvu',action='store_true',help='Also retarget MTVU queue atomics in the CPU experiment')
p.add_argument('--fpu-shortcuts',action='store_true',help='Opt into exact FPU special cases; experimental')
p.add_argument('--vu-pipeline',action='store_true',help='Opt into single-pass VU pipeline drain; experimental')
p.add_argument('--vu-fmac-scan',action='store_true',help='Opt into a shared FMAC read-operand scan with exact legacy fallback; experimental')
p.add_argument('--profile-vu-fpu',action='store_true',help='Record aggregate sampled VU masks and operand classes; diagnostics only')
p.add_argument('--vu-simd',action='store_true',help='Opt into the exact static SIMD VU interpreter; experimental')
p.add_argument('--vu-simd-exact32',action='store_true',help='Opt into the proven normal-range FP32 SIMD specialization; experimental')
p.add_argument('--fpu-exact32',action='store_true',help='Opt into the exact scalar FP32 specialization; experimental')
p.add_argument('--vu-simd-masked',action='store_true',help='Opt into exact three-lane SIMD and sanitized zero products; experimental')
p.add_argument('--vu-simd-forceinline',action='store_true',help='Opt into static cross-file SIMD kernel inlining; requires selective ThinLTO')
p.add_argument('--vu-simd-env-snapshot',action='store_true',help='Reuse one FPCR trap check within each SIMD multiply-accumulate; requires --vu-simd')
p.add_argument('--vu1-dispatch-tables',action='store_true',help='Opt into immutable VU1 leaf dispatch tables; no code generation or mutable decode cache')
p.add_argument('--vu1-register-metadata-cache',action='store_true',help='Opt into raw-word-guarded VU1 register metadata reuse; derived data only, experimental')
p.add_argument('--vu1-execute-cache',action='store_true',help='Reuse VU1 execute leaf addresses on guarded PC/raw-word hits; requires metadata cache')
p.add_argument('--vu1-owned-context',action='store_true',help='Use single-executor VU1 derived data with boundary ownership; static execution and metadata cache required')
p.add_argument('--vu-fmac-pair-enqueue',action='store_true',help='Compose one exact record for known dual-FMAC pairs; metadata cache required')
p.add_argument('--vu1-borrow-metadata',action='store_true',help='Borrow ready decoded VU1 records; owned context and metadata cache required')
p.add_argument('--vu1-conflict-plan',action='store_true',help='Cache known upper/lower register conflict decisions; requires borrowing, owned context and metadata cache')
p.add_argument('--vu1-pair-fmac-scan',action='store_true',help='Experimental shared VU1 upper/lower FMAC hazard scan; static execution and borrowed metadata required')
p.add_argument('--dev-hooks',action='store_true',help='Development launch arguments for Simulator UI tests (--nw-*); never for release')
p.add_argument('--vu1-cached-blocks',action='store_true',help='Experimental static scheduled VU1 blocks; Simulator validation only')
p.add_argument('--vu1-pending-qp',action='store_true',help='Allow already-pending VU1 Q/P results in cached blocks; requires --vu1-cached-blocks, Simulator only')
p.add_argument('--vu1-scoped-fp',action='store_true',help='Experimental closed-block FPCR scope; requires Simulator cached blocks')
p.add_argument('--vu1-fast-index',action='store_true',help='Experimental direct cached VU1 state index; requires cached blocks')
p.add_argument('--vu1-deferred-controls',action='store_true',help='Experimental closed-block VU1 queue-control commit; requires Simulator cached blocks')
p.add_argument('--vu1-deferred-headers',action='store_true',help='Experimental deferred FMAC headers; requires Simulator cached blocks and deferred controls')
p.add_argument('--vu1-cached-loi',action='store_true',help='Experimental cached VU1 I/LOI pairs; requires Simulator static cached blocks')
p.add_argument('--vu1-cached-read-q',action='store_true',help='Experimental cached VU1 upper Q reads; requires Simulator static cached blocks')
p.add_argument('--vu1-cross-exact',action='store_true',help='Experimental exact vector cross arithmetic in cached VU1 blocks')
p.add_argument('--capture-vu-workload',action='store_true',help='Simulator-only bounded VU workload diagnostic; never performance measurement')
p.add_argument('--iop-idle-skip',action='store_true',help='Experimental exact bounded IOP pure-idle loop skip; static execution only')
p.add_argument('--vu1-known-mask',action='store_true',help='Opt into precompiled VU1 broadcast leaves for known XYZ/W masks; static execution and execute cache required')
p.add_argument('--vu1-borrow-raw-storage',action='store_true',help='Use lazy trivial storage for borrowed metadata; --vu1-borrow-metadata required')
p.add_argument('--vu-bulk-mac-commit',action='store_true',help='Opt into exact integer MAC/STATUS packing for already-staged VU lanes')
p.add_argument('--vu-normal-profile',action='store_true',help='Compile the experimental bounded normal-arithmetic profile; runtime opt-in still required, changes accuracy')
p.add_argument('--vu-normal-fullmask',action='store_true',help='Opt into vector-argument full-mask normal kernels; requires --vu-normal-profile and --vu-simd')
p.add_argument('--vu-normal-known-mask',action='store_true',help='Opt into bounded Normal XYZ/W vector kernels; requires static execution, normal profile, SIMD and full-mask kernels')
p.add_argument('--profile-vu-normal',action='store_true',help='Enable aggregate normal-profile diagnostics; for functional validation, not release timing')
p.add_argument('--mtvu-interpreter',action='store_true',help='Opt into the experimental threaded VU1 interpreter; runtime MTVU setting still applies')
p.add_argument('--energy-sleep-pacing',action='store_true',help='Opt into public-API sleep-based frame pacing on Apple platforms')
p.add_argument('--apple-thread-qos',action='store_true',help='Experimental public Apple worker QoS; Simulator validation only')
p.add_argument('--vu-static-v2',action='store_true',help='Experimental precise static VU record runner; Simulator validation only')
p.add_argument('--simulator-metal-feedback-copy',action='store_true',help='Simulator-only conservative framebuffer-copy compatibility prototype; may be very slow')
p.add_argument('--engine-profile', choices=['release','previous','baseline','static','legacy'], default=None, help='Default: release (static engine with PGO); legacy retains individual experiment switches')
p.add_argument('--native-metal-3ds-framework',type=Path,help='Local NW3DSEngine.framework built with native Metal presentation')
p.add_argument('--native-metal-libraries',type=Path,help='Directory produced by MetalNative/build.py, for engines built with NW_NATIVE_METAL_DIR')
p.add_argument('--configure-only',action='store_true',help='Prepare and configure both targets without compiling or launching')
p.add_argument('--gamecube',choices=['auto','on','off'],default='auto',help='Nintendo GameCube (prebuilt DolphinCore.xcframework, CachedInterpreter, no JIT): auto = ON for Simulator test builds only')
p.add_argument('--sideload-jit',choices=['on','off'],default='off',help='Sideload IPA flavour: JIT through the debugging tool when the user enables it, interpreters otherwise; Ko-fi instead of in-app contributions. Never for the store build')
p.add_argument('--switch',choices=['on','off'],default='off',help='Nintendo Switch engine; off leaves it out of the app and of the source export (see Tools/set_switch.py) (Vendor/Prebuilt/Switch/NXCore.xcframework built by OpenNX/Tools/build_engine.py, no JIT, unencrypted NUP containers only); without it Settings › Console says the console is not in this version')
p.add_argument('--engines-on-demand',action='store_true',help='The app does not link the Nintendo Switch engine: it opens it when the first Switch game starts (Settings › Console)')
p.add_argument('--x360',choices=['on','off'],default='off',help='Xbox 360 engine (Vendor/Prebuilt/X360/NWX360Core.xcframework), opened on demand')
p.add_argument('--x360-frameworks',type=Path,help='Development builds: folder with the NWX360Core.xcframework of an engine under test')
p.add_argument('--xbox',choices=['on','off'],default='off',help='Xbox engine (Vendor/Prebuilt/Xbox/NWXboxCore.xcframework), opened on demand')
p.add_argument('--xbox-frameworks',type=Path,help='Development builds: folder with the NWXboxCore.xcframework of an engine under test')
p.add_argument('--wiiu',choices=['on','off'],default='off',help='Wii U engine (Vendor/Prebuilt/WiiU/NWWiiUCore.xcframework), opened on demand')
p.add_argument('--wiiu-frameworks',type=Path,help='Development builds: folder with the NWWiiUCore.xcframework of an engine under test')
p.add_argument('--emuji-bios',choices=['on','off'],nargs='?',const='on',default='on',help='Emuji BIOS (NW-Emuji\'s own PS2 BIOS) compiled into the core, default on; it runs only when the player turns on "BIOS Emuji" (runtime switch [EmuCore] NWEmujiBios, passed by the bridge at boot). off: the old compile-time OFF core, for comparison builds')
p.add_argument('--out-name',default=None,help='Xcode build folder under Build/ (default Device or Simulator); a new name gives a build with no leftovers from earlier ones')
p.add_argument('--bundle-id',default='com.nihongowayfinder.play.psp.preview',help='App bundle identifier; the App Store build uses com.reikashiway.nwemuji')
p.add_argument('--decrypted-only',choices=['on'],default='on',help='on: decrypted dumps only (no console keys, no licence/firmware/content decryption; *-DecryptedOnly engine variants). Required for releases; development builds default to off')
import local_config,importlib.util,sys
p.add_argument('--no-overlays',action='store_true',help='Ignore the private build overlays of this machine (release builds)')
overlays=[]
if '--no-overlays' not in sys.argv:
 for folder in local_config.overlays():
  spec=importlib.util.spec_from_file_location(f'nw_build_overlay_{len(overlays)}',folder/'overlay.py')
  module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);module.add_arguments(p);overlays.append(module)
args=p.parse_args()
display_name='Emuji' if args.bundle_id=='com.reikashiway.nwemuji' or args.sideload_jit=='on' else 'NW-Emuji'
overlay_flags=['-UCMAKE_PROJECT_ARMSX2iOS_INCLUDE','-UNW_SWITCH_FRAMEWORKS','-UNW_X360_FRAMEWORKS','-UNW_XBOX_FRAMEWORKS','-UNW_WIIU_FRAMEWORKS']+(['-DNW_XBOX_FRAMEWORKS='+str(args.xbox_frameworks.resolve())] if args.xbox_frameworks else [])+(['-DNW_X360_FRAMEWORKS='+str(args.x360_frameworks.resolve())] if args.x360_frameworks else [])+(['-DNW_WIIU_FRAMEWORKS='+str(args.wiiu_frameworks.resolve())] if args.wiiu_frameworks else [])+[flag for module in overlays for flag in module.app_cmake_args(args,p)]
switch=args.switch=='on'
if switch and args.jit:p.error('--switch on runs without JIT')
if args.native_metal_3ds_framework:
    if (not args.native_metal_libraries or not args.experimental_engine_slices
            or args.decrypted_only!='off' or args.three_ds_renderer!='vulkan'):
        p.error('--native-metal-3ds-framework requires the Vulkan 3DS development build and --native-metal-libraries')
    framework=args.native_metal_3ds_framework.resolve()
    if framework.name!='NW3DSEngine.framework' or not (framework/'NW3DSEngine').is_file():
        p.error(f'Missing 3DS framework binary in {framework}')
    overlay_flags.append('-DNW_NATIVE_METAL_3DS_FRAMEWORK='+str(framework))
else:
    overlay_flags.append('-UNW_NATIVE_METAL_3DS_FRAMEWORK')
if args.native_metal_libraries:
    library_root=args.native_metal_libraries.resolve()
    sdk='iphoneos' if args.platform=='device' else 'iphonesimulator'
    for version in (3,4):
        path=library_root/sdk/f'NWMetal{version}.metallib'
        if not path.is_file():p.error(f'Missing native shader library {path}')
    overlay_flags.append('-DNW_NATIVE_METAL_LIBRARIES='+str(library_root))
else:
    overlay_flags.append('-UNW_NATIVE_METAL_LIBRARIES')
args.team=args.team or os.environ.get('NWPS2_DEVELOPMENT_TEAM') or (local_config.get('team') if args.platform=='device' and args.sideload_jit=='off' else None) or ''
if args.sign and not args.team:local_config.require('team','A signed device build')
from engine_profile import apply_profile, option_defaults
profile_flags=apply_profile(args,p)
option_flags=option_defaults()
cached_device_allowed=args.engine_profile in ('static','baseline','previous','release')

if args.vu_static_v2 and ((args.platform!='simulator' and not cached_device_allowed) or args.jit or args.capture_vu_workload or args.vu1_scoped_fp or not all([args.vu1_cached_blocks,args.vu1_dispatch_tables,args.vu1_cached_loi,args.vu_simd])):p.error('--vu-static-v2 requires static Simulator cached blocks, dispatch tables, LOI and SIMD; capture and old scoped-FP must be off')
if args.simulator_metal_feedback_copy and args.platform!='simulator':p.error('--simulator-metal-feedback-copy is restricted to Simulator')
if args.apple_thread_qos and args.platform!='simulator':p.error('--apple-thread-qos is restricted to Simulator')
if args.hot_cpu == 'OFF' and (args.hot_tune or args.hot_cpu_include_mtvu):p.error('--hot-tune and --hot-cpu-include-mtvu require --hot-cpu')
if args.vu1_execute_cache and not args.vu1_register_metadata_cache:p.error('--vu1-execute-cache requires --vu1-register-metadata-cache')
if args.vu1_pending_qp and not args.vu1_cached_blocks:p.error('--vu1-pending-qp requires --vu1-cached-blocks')
if args.vu1_scoped_fp and not args.vu1_cached_blocks:p.error('--vu1-scoped-fp requires --vu1-cached-blocks')
if args.vu1_fast_index and not args.vu1_cached_blocks:p.error('--vu1-fast-index requires --vu1-cached-blocks')
if args.vu1_deferred_controls and not args.vu1_cached_blocks:p.error('--vu1-deferred-controls requires --vu1-cached-blocks')
if args.vu1_deferred_headers and ((args.platform!='simulator' and not cached_device_allowed) or args.jit or not args.vu1_cached_blocks or not args.vu1_deferred_controls):p.error('--vu1-deferred-headers requires Simulator static --vu1-cached-blocks and --vu1-deferred-controls')
if args.vu1_cached_loi and ((args.platform!='simulator' and not cached_device_allowed) or args.jit or not args.vu1_cached_blocks):p.error('--vu1-cached-loi requires Simulator static --vu1-cached-blocks')
if args.vu1_cached_read_q and ((args.platform!='simulator' and not cached_device_allowed) or args.jit or not args.vu1_cached_blocks):p.error('--vu1-cached-read-q requires Simulator static --vu1-cached-blocks')
if args.vu1_cross_exact and not args.vu1_cached_blocks:p.error('--vu1-cross-exact requires --vu1-cached-blocks')
if args.vu1_cached_blocks and ((args.platform!='simulator' and not cached_device_allowed) or args.jit or args.capture_vu_workload or not all([args.mtvu_interpreter,args.vu1_owned_context,args.vu1_borrow_metadata,args.vu1_execute_cache,args.vu_normal_profile,args.vu_normal_fullmask,args.vu_normal_known_mask])):p.error('--vu1-cached-blocks requires Simulator static MTVU/owned/borrowed/execute-cache and all Normal providers; capture must be off')
if args.capture_vu_workload and args.platform!='simulator':p.error('--capture-vu-workload is Simulator-only')
if args.iop_idle_skip and args.jit:p.error('--iop-idle-skip requires static execution')
if args.vu1_pair_fmac_scan and (args.jit or not args.vu1_borrow_metadata):p.error('--vu1-pair-fmac-scan requires static execution and --vu1-borrow-metadata')
if args.vu1_known_mask and (args.jit or not args.vu1_execute_cache or not args.vu1_register_metadata_cache):p.error('--vu1-known-mask requires static execution, --vu1-execute-cache and --vu1-register-metadata-cache')
if args.vu1_owned_context and (args.jit or not args.vu1_register_metadata_cache):p.error('--vu1-owned-context requires static execution and --vu1-register-metadata-cache')
if args.vu_fmac_pair_enqueue and not args.vu1_register_metadata_cache:p.error('--vu-fmac-pair-enqueue requires --vu1-register-metadata-cache')
if args.vu1_borrow_metadata and not (args.vu1_owned_context and args.vu1_register_metadata_cache):p.error('--vu1-borrow-metadata requires --vu1-owned-context and --vu1-register-metadata-cache')
if args.vu1_conflict_plan and not (args.vu1_register_metadata_cache and args.vu1_borrow_metadata and args.vu1_owned_context):p.error('--vu1-conflict-plan requires --vu1-register-metadata-cache, --vu1-borrow-metadata and --vu1-owned-context')
if args.vu1_borrow_raw_storage and not args.vu1_borrow_metadata:p.error('--vu1-borrow-raw-storage requires --vu1-borrow-metadata')
if args.vu_normal_fullmask and not (args.vu_normal_profile and args.vu_simd):p.error('--vu-normal-fullmask requires --vu-normal-profile and --vu-simd')
if args.vu_normal_known_mask and (args.jit or not (args.vu_normal_profile and args.vu_simd and args.vu_normal_fullmask)):p.error('--vu-normal-known-mask requires static execution, --vu-normal-profile, --vu-simd and --vu-normal-fullmask')
if args.profile_vu_normal and not args.vu_normal_profile:p.error('--profile-vu-normal requires --vu-normal-profile')
if args.vu_flags_thinlto and not args.vu_thinlto:p.error('--vu-flags-thinlto requires --vu-thinlto')
if args.vu_simd_exact32 and not args.vu_simd:p.error('--vu-simd-exact32 requires --vu-simd')
if args.vu_simd_masked and not args.vu_simd_exact32:p.error('--vu-simd-masked requires --vu-simd-exact32')
if args.vu_simd_forceinline and not (args.vu_simd and args.vu_thinlto):p.error('--vu-simd-forceinline requires --vu-simd and --vu-thinlto')
if args.vu_simd_env_snapshot and not args.vu_simd:p.error('--vu-simd-env-snapshot requires --vu-simd')
if args.experimental_device_3ds and not (args.platform=='device' and (args.sign or args.sideload_jit=='on') and args.experimental_engine_slices):p.error('--experimental-device-3ds requires device --sign --experimental-engine-slices')
if args.experimental_engine_slices and args.platform!='simulator' and not args.experimental_device_3ds:p.error('Device components require --experimental-device-3ds and Simulator validation first')
if args.jit and (args.platform!='device' or not args.sign):p.error('--jit requires device --sign')
if args.emuji_retro is None:args.emuji_retro=args.distribution=='unified'
if args.emuji_retro and args.distribution!='unified':p.error('--emuji-retro requires --distribution unified')
if args.sideload_jit=='on' and (args.decrypted_only!='on' or args.jit):p.error('--sideload-jit on is a release flavour: it requires --decrypted-only on and excludes --jit')
if args.jit and args.mtvu_interpreter:p.error('The experimental interpreter worker is only validated in static-execution builds')
subprocess.run(['python3',str(R/'Tools/prepare.py'),'--switch',args.switch],check=True)
if not args.configure_only:subprocess.run(['python3',str(R.parent/'OpenPlayer/Unified/build.py'),args.platform,'--decrypted-only','off','--sideload-jit',args.sideload_jit]+(['-D','NW_TOOLS_DEV_IMPORT=ON'] if args.dev_hooks else []),check=True)
device=args.platform=='device';which='device' if device else 'sim';sdk='iphoneos' if device else 'iphonesimulator';core=I/f'build/core-{which}'
shared=['-DNW_PLAYER_ENGINE_PROFILE='+args.engine_profile,'-DNW_VU_STATIC_V2='+('ON' if args.vu_static_v2 else 'OFF'),'-DNW_APPLE_THREAD_QOS='+('ON' if args.apple_thread_qos else 'OFF'),'-DNW_NOJIT_HOT_CPU='+args.hot_cpu,'-DNW_NOJIT_HOT_TUNE='+args.hot_tune,'-DNW_NOJIT_HOT_CPU_INCLUDE_MTVU='+('ON' if args.hot_cpu_include_mtvu else 'OFF'),'-DCMAKE_SYSTEM_NAME=iOS','-DCMAKE_OSX_ARCHITECTURES=arm64','-DCMAKE_BUILD_TYPE=Release','-DARMSX2_IOS_DEPLOYMENT_TARGET=18.0','-DARMSX2_REAL_DEVICE='+('ON' if device else 'OFF'),'-DARMSX2_ENABLE_JIT_ENTITLEMENTS=OFF','-DNW_IOS_STATIC_EXECUTION='+('OFF' if args.jit else 'ON'),'-DNW_SIDELOAD_JIT='+args.sideload_jit.upper(),'-DNW_NOJIT_VU_THINLTO='+('ON' if args.vu_thinlto else 'OFF'),'-DNW_NOJIT_VU_FLAGS_THINLTO='+('ON' if args.vu_flags_thinlto else 'OFF'),'-DNW_NOJIT_MTVU_INTERPRETER='+('ON' if args.mtvu_interpreter else 'OFF')]
def run(command,name):
 with (R/name).open('w') as log:subprocess.run([str(x) for x in command],stdout=log,stderr=subprocess.STDOUT,check=True)
experiments=['-D'+name+'='+('ON' if enabled else 'OFF') for name,enabled in [('NW_NOJIT_EE_PROFILE',args.profile_interpreter),('NW_NOJIT_RUNTIME_PROFILE',args.profile_interpreter),('NW_NOJIT_FPU_AAPCS',args.fpu_aapcs),('NW_NOJIT_FPU_SHORTCUTS',args.fpu_shortcuts),('NW_NOJIT_VU_PIPELINE',args.vu_pipeline),('NW_NOJIT_VU_FMAC_SCAN',args.vu_fmac_scan),('NW_NOJIT_VU_BULK_MAC_COMMIT',args.vu_bulk_mac_commit),('NW_NOJIT_VU_FPU_PROFILE',args.profile_vu_fpu),('NW_NOJIT_VU_SIMD',args.vu_simd),('NW_NOJIT_VU_SIMD_EXACT32',args.vu_simd_exact32),('NW_NOJIT_FPU_EXACT32',args.fpu_exact32),('NW_NOJIT_VU_SIMD_MASKED',args.vu_simd_masked),('NW_NOJIT_VU_SIMD_FORCEINLINE',args.vu_simd_forceinline),('NW_NOJIT_VU_SIMD_ENV_SNAPSHOT',args.vu_simd_env_snapshot),('NW_NOJIT_VU1_DISPATCH_TABLES',args.vu1_dispatch_tables),('NW_NOJIT_VU1_REGISTER_METADATA_CACHE',args.vu1_register_metadata_cache),('NW_NOJIT_VU1_EXECUTE_CACHE',args.vu1_execute_cache),('NW_NOJIT_VU1_OWNED_CONTEXT',args.vu1_owned_context),('NW_NOJIT_VU_FMAC_PAIR_ENQUEUE',args.vu_fmac_pair_enqueue),('NW_NOJIT_VU1_BORROW_METADATA',args.vu1_borrow_metadata),('NW_NOJIT_VU1_BORROW_RAW_STORAGE',args.vu1_borrow_raw_storage),('NW_NOJIT_VU1_CONFLICT_PLAN',args.vu1_conflict_plan),('NW_NOJIT_VU1_CACHED_BLOCKS',args.vu1_cached_blocks),('NW_NOJIT_VU1_PENDING_QP',args.vu1_pending_qp),('NW_NOJIT_VU_SCOPED_NORMAL',args.vu1_scoped_fp),('NW_NOJIT_VU1_CACHED_FAST_INDEX',args.vu1_fast_index),('NW_NOJIT_VU1_DEFERRED_CONTROLS',args.vu1_deferred_controls),('NW_NOJIT_VU1_DEFERRED_HEADERS',args.vu1_deferred_headers),('NW_NOJIT_VU1_CACHED_LOI',args.vu1_cached_loi),('NW_NOJIT_VU1_CACHED_READ_Q',args.vu1_cached_read_q),('NWCACHED_CROSS_EXACT',args.vu1_cross_exact),('NW_NOJIT_VU_WORKLOAD_CAPTURE',args.capture_vu_workload),('NW_NOJIT_IOP_IDLE_SKIP',args.iop_idle_skip),('NW_NOJIT_VU1_PAIR_FMAC_SCAN',args.vu1_pair_fmac_scan),('NW_NOJIT_VU1_KNOWN_MASK',args.vu1_known_mask),('NW_NOJIT_VU_NORMAL_PROFILE',args.vu_normal_profile),('NW_NOJIT_VU_NORMAL_FULLMASK',args.vu_normal_fullmask),('NW_NOJIT_VU_NORMAL_KNOWNMASK',args.vu_normal_known_mask),('NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS',args.profile_vu_normal),('NW_ENERGY_SLEEP_PACING',args.energy_sleep_pacing),('NW_NOJIT_NOP_DISPATCH',args.nop_dispatch),('NW_NOJIT_FRAME_BENCHMARK',args.frame_benchmark),('NW_SIMULATOR_METAL_FEEDBACK_COPY',args.simulator_metal_feedback_copy),('NW_EMUJI_BIOS',args.emuji_bios=='on')]]
run(['cmake','-G','Ninja','-S',I,'-B',core,*option_flags,*shared,*experiments,*profile_flags,'-DARMSX2_CORE_ONLY=ON','-DARMSX2_IOS_DSYM=OFF','-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON','-DLTO_PCSX2_CORE=OFF','-DNW_NOJIT_INLINE_BLOCK_RUNNER='+('ON' if args.decoded_interpreter else 'OFF')],f'core-{which}-configure.log')
if not args.configure_only:run(['cmake','--build',core,'--target','armsx2_core_libs','--parallel',str(args.jobs)],f'core-{which}-build.log')
out=R/'Build'/(args.out_name or ('Device' if device else 'Simulator'))
run(['cmake','-G','Xcode','-S',I,'-B',out,*option_flags,*shared,*profile_flags,*overlay_flags,'-DNW_3DS_RENDERER='+args.three_ds_renderer,'-DNW_EXPERIMENTAL_DEVICE_3DS='+('ON' if args.experimental_device_3ds else 'OFF'),'-DNW_EXPERIMENTAL_ENGINE_SLICES='+('ON' if args.experimental_engine_slices else 'OFF'),'-DNW_UNIFIED_COLLECTION='+('ON' if args.distribution=='unified' else 'OFF'),'-DNW_EMUJI_RETRO='+('ON' if args.emuji_retro else 'OFF'),'-DNW_TOOLS_DEV_IMPORT='+('ON' if args.dev_hooks else 'OFF'),'-DNW_PLAYER_DEVELOPMENT_JIT='+('ON' if args.jit else 'OFF'),'-DNW_DECRYPTED_ONLY='+('ON' if args.decrypted_only=='on' else 'OFF'),'-DNW_SWITCH='+('ON' if switch else 'OFF'),'-DNW_ENGINES_ON_DEMAND='+('ON' if args.engines_on_demand else 'OFF'),'-DNW_X360='+args.x360.upper(),'-DNW_XBOX='+args.xbox.upper(),'-DNW_WIIU='+args.wiiu.upper(),'-DNW_DOLPHIN='+('ON' if (args.gamecube=='on' or (args.gamecube=='auto' and args.platform=='simulator')) else 'OFF'),'-DARMSX2_BUNDLE_IDENTIFIER='+args.bundle_id,'-DARMSX2_DISPLAY_NAME='+display_name,'-DARMSX2_DEVELOPMENT_TEAM='+args.team],f'app-{which}-configure.log')
extra=['-sdk',sdk,'-jobs',str(args.jobs)]
if args.sign:extra+=['-allowProvisioningUpdates','CODE_SIGN_STYLE=Automatic','DEVELOPMENT_TEAM='+args.team]
else:extra+=['CODE_SIGNING_ALLOWED=NO','CODE_SIGNING_REQUIRED=NO']
shutil.rmtree(out/f'Release-{sdk}/ARMSX2iOS.app',ignore_errors=True)
if not args.configure_only:run(['cmake','--build',out,'--config','Release','--target','ARMSX2iOS','--',*extra],f'app-{which}-build.log')
if not args.configure_only and device and (R/'Tools/scrub_build_paths.py').is_file():
 check=subprocess.run(['python3',str(R/'Tools/scrub_build_paths.py'),str(out/f'Release-{sdk}/Emuji.app'),'--check'],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
 if check.returncode:print('warning: build-machine paths left in the app (Tools/scrub_build_paths.py --check):\n'+check.stdout[-1500:])
print('Configured '+str(out) if args.configure_only else out/f'Release-{sdk}/Emuji.app')
