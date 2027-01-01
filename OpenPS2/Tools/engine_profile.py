# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def option_defaults():
    declared = re.compile(r'option\(\s*((?:NW_NOJIT_|NW_MTVU_|NWCACHED_)\w+)\s+"[^"]*"\s+(ON|OFF)\s*\)', re.S)
    sources = [*sorted((ROOT/'CMake').glob('*.cmake')), ROOT/'Vendor/ARMSX2/platforms/ios/CMakeLists.txt']
    found = {}
    for source in sources:
        if source.is_file():
            for name, value in declared.findall(source.read_text(errors='ignore')):
                found.setdefault(name, value)
    return ['-D'+name+'='+value for name,value in sorted(found.items())]

def apply_profile(args, parser):
    args.engine_profile = args.engine_profile or ('legacy' if args.jit else 'release')
    profile_file = {'release':'EngineProfile-Release.json','previous':'EngineProfile-Previous.json','baseline':'EngineProfile-Baseline.json'}.get(args.engine_profile,'EngineProfile-Static.json')
    pinned = json.loads((ROOT/'CMake'/profile_file).read_text())['flags']
    if args.engine_profile in ('static','baseline'):
        newer = json.loads((ROOT/'CMake/EngineProfile-Previous.json').read_text())['flags']
        pinned = {**{key:'OFF' for key,value in newer.items() if value in ('ON','OFF')}, **pinned}
    if args.engine_profile == 'static':
        newer = json.loads((ROOT/'CMake/EngineProfile-Previous.json').read_text())['flags']
        pinned = {**{key:'OFF' for key,value in newer.items() if value in ('ON','OFF')}, **pinned,
                  'NW_PGO_MODE':'OFF','NW_PGO_PROFDATA':''}
    if args.vu_static_v2:
        parser.error('Static VU V2 has been superseded by the static engine; use --engine-profile static')
    if args.engine_profile == 'legacy':
        older = {'NW_NOJIT_VU1_LEAN2','NW_NOJIT_VU1_LEAN3','NW_NOJIT_VU1_LEAN4',
                 'NW_NOJIT_VU1_PLANNED_STALL','NW_NOJIT_VU1_SKIP_NOP',
                 'NW_NOJIT_VU1_BLOCK_CHAIN','NW_MTVU_GS_SPIN','NW_MTVU_GS_WFE',
                 'NW_NOJIT_VU1_ENTRY_ID_PROVEN','NW_NOJIT_FRAME_PMC',
                 'NW_NOJIT_VU1_LEAN_PAIR','NW_NOJIT_VU1_MICRO_GENERATION',
                 'NW_NOJIT_VU1_CACHED_FDIV_EFU','NW_NOJIT_VU1_CACHED_QP_READS',
                 'NW_NOJIT_VU1_CACHED_BRANCH','NW_NOJIT_VU1_TRUSTED_PAIR',
                 'NW_NOJIT_VU1_PENDING_LIVE_INLINE','NW_NOJIT_VU1_TRUSTED_EXIT',
                 'NW_NOJIT_VU1_PENDING_LIVE_EXIT','NW_NOJIT_VU1_CACHED_REJECT_MEMO',
                 'NW_VU1_CACHED_LARGE_POOL','NW_DEVICE_CACHED_EXPERIMENT'}
        newer = json.loads((ROOT/'CMake/EngineProfile-Baseline.json').read_text())['flags']
        older.update(key for key,value in newer.items() if value in ('ON','OFF') and key.startswith(('NW_NOJIT_', 'NW_MTVU_')))
        return ['-D'+key+'=OFF' for key in sorted(older)]+['-DNW_VU1_CACHED_SETS=','-DNW_PGO_MODE=OFF','-DNW_PGO_PROFDATA=']
    if args.jit or args.capture_vu_workload or args.profile_interpreter or args.profile_vu_fpu or args.profile_vu_normal:
        parser.error('Pinned engine profiles require static execution without workload/profiling instrumentation; choose legacy for diagnostics')
    frame_benchmark_requested = args.frame_benchmark
    aliases = {
        'NW_NOJIT_INLINE_BLOCK_RUNNER':'decoded_interpreter',
        'NW_NOJIT_VU1_CACHED_FAST_INDEX':'vu1_fast_index',
        'NW_NOJIT_VU_SCOPED_NORMAL':'vu1_scoped_fp',
        'NW_NOJIT_VU1_CACHED_READ_Q':'vu1_cached_read_q',
        'NW_NOJIT_VU_NORMAL_KNOWNMASK':'vu_normal_known_mask',
        'NW_NOJIT_MTVU_INTERPRETER':'mtvu_interpreter',
        'NW_NOJIT_VU_THINLTO':'vu_thinlto',
        'NW_NOJIT_VU_FLAGS_THINLTO':'vu_flags_thinlto',
        'NW_NOJIT_HOT_CPU':'hot_cpu', 'NW_NOJIT_HOT_TUNE':'hot_tune',
        'NW_NOJIT_HOT_CPU_INCLUDE_MTVU':'hot_cpu_include_mtvu',
        'NWCACHED_CROSS_EXACT':'vu1_cross_exact',
    }
    for key,value in pinned.items():
        attribute = aliases.get(key, key.removeprefix('NW_NOJIT_').lower())
        if hasattr(args, attribute):
            setattr(args, attribute, value=='ON' if value in ('ON','OFF') else value)
    flags = dict(pinned)
    import os
    for item in filter(None, os.environ.get('NW_PROFILE_OVERRIDES', '').split(',')):
        key, _, value = item.strip().partition('=')
        if not key.startswith(('NW_', 'NWCACHED_')) or not _:
            parser.error('Invalid NW_PROFILE_OVERRIDES entry: ' + item)
        flags[key] = value
    if flags.get('NW_PGO_PROFDATA') and not Path(flags['NW_PGO_PROFDATA']).is_absolute():
        flags['NW_PGO_PROFDATA']=str(ROOT/flags['NW_PGO_PROFDATA'])
    if frame_benchmark_requested:
        args.frame_benchmark = True
        flags['NW_NOJIT_FRAME_BENCHMARK'] = 'ON'
    flags['NW_DEVICE_CACHED_EXPERIMENT']='ON' if args.platform=='device' else 'OFF'
    return ['-D'+key+'='+value for key,value in sorted(flags.items())]
