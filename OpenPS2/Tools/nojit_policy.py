# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import importlib.util

def verify_metadata_cache_contract(root):
    path = Path(root) / 'Tests/ThreadedVU/prepare_metadata_cache.py'
    spec = importlib.util.spec_from_file_location('nw_metadata_contract', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.verify_production_inputs(Path(root) / 'Vendor/ARMSX2/pcsx2')

def verify_execute_cache_contract(root):
    path = Path(root) / 'Tests/ThreadedVU/prepare_execute_cache.py'
    spec = importlib.util.spec_from_file_location('nw_execute_contract', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.verify_production_inputs(Path(root) / 'Vendor/ARMSX2/pcsx2')

def verify_owned_context_contract(root):
    path = Path(root) / 'Tests/VU1OwnedContext/contract.py'
    spec = importlib.util.spec_from_file_location('nw_owned_context_contract', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    result = module.verify_production_inputs(Path(root) / 'Vendor/ARMSX2/pcsx2')
    if not result['ok']:
        raise RuntimeError('VU1 ownership source contract changed: ' + repr(result['failures']))
    return result

def verify_borrow_metadata_contract(root):
    path = Path(root) / 'Tests/VU1MetadataBorrow/contract.py'
    spec = importlib.util.spec_from_file_location('nw_borrow_metadata_contract', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    result = module.verify_production_inputs(Path(root) / 'Vendor/ARMSX2/pcsx2')
    if not result['ok']:
        raise RuntimeError('VU1 borrowing source contract changed: ' + repr(result['failures']))
    return result

def verify_known_mask_contract(root):
    path = Path(root) / 'Tests/VU1KnownMask/integrate.py'
    spec = importlib.util.spec_from_file_location('nw_known_mask_contract', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.verify_production_inputs(Path(root) / 'Vendor/ARMSX2/pcsx2')

def apply(root):
    import json, subprocess, sys
    manifest = Path(root)/'CMake/CoreImport.json'
    if manifest.exists() and json.loads(manifest.read_text()).get('activeProfile') in ('baseline','previous','release'):
        subprocess.run([sys.executable,str(Path(root)/'Tools/verify_engine_import.py')],check=True)
        return
    verify_metadata_cache_contract(root)
    from vu1_dispatch_policy import apply as apply_vu1_dispatch_policy
    apply_vu1_dispatch_policy(root)
    verify_execute_cache_contract(root)
    verify_owned_context_contract(root)
    verify_borrow_metadata_contract(root)
    verify_known_mask_contract(root)
    cmake=Path(root)/'Vendor/ARMSX2/platforms/ios/CMakeLists.txt'
    source=cmake.read_text()
    marker='\tinclude("${CMAKE_CURRENT_SOURCE_DIR}/../../../../CMake/InterpreterOptions.cmake")\n'
    needle='\tadd_subdirectory(${ARMSX2_ROOT}/pcsx2 ${CMAKE_BINARY_DIR}/pcsx2)'
    if source.count(needle)!=1:raise RuntimeError('Cannot locate the core target for the interpreter experiment')
    options={
        'NW_NOJIT_INLINE_BLOCK_RUNNER':('Static decoded-block EE runner',['Interpreter.cpp']),
        'NW_NOJIT_EE_PROFILE':('Sampled EE and runtime diagnostics',['Interpreter.cpp']),
        'NW_NOJIT_RUNTIME_PROFILE':('Sampled IOP and VU timing',['R3000AInterpreter.cpp','VU0microInterp.cpp','VU1microInterp.cpp']),
        'NW_NOJIT_NOP_DISPATCH':('Skip only semantically empty opcode dispatch',['R3000AInterpreter.cpp','VU0microInterp.cpp','VU1microInterp.cpp']),
        'NW_NOJIT_FPU_AAPCS':('Exact FPU model through ordinary interpreter ABI',['FPU.cpp','VUops.cpp']),
        'NW_NOJIT_FPU_SHORTCUTS':('Exact zero and power-of-two FPU special cases',['FPU.cpp']),
        'NW_NOJIT_VU_PIPELINE':('Single-pass VU pipeline drain',['VUops.cpp']),
        'NW_NOJIT_VU_FMAC_SCAN':('Shared exact FMAC operand hazard scan with legacy clock fallback',['VUops.cpp']),
        'NW_NOJIT_VU_BULK_MAC_COMMIT':('Batch integer MAC/STATUS commit for already-staged VU lanes',['VUops.cpp']),
        'NW_NOJIT_VU_FPU_PROFILE':('Aggregate sampled VU lane and operand diagnostics',['VUops.cpp']),
        'NW_NOJIT_VU_SIMD':('Exact four-lane static SIMD VU interpreter',['VUops.cpp']),
        'NW_NOJIT_VU_SIMD_EXACT32':('Exact normal-range FP32 SIMD specialization',['NWStaticVuFpu.cpp']),
        'NW_NOJIT_FPU_EXACT32':('Exact normal-range scalar FP32 specialization',['FPU.cpp']),
        'NW_NOJIT_VU_SIMD_MASKED':('Exact three-lane SIMD and sanitized zero products',['VUops.cpp','NWStaticVuFpu.cpp']),
        'NW_NOJIT_VU_SIMD_FORCEINLINE':('Static cross-file inlining of SIMD kernels',['NWStaticVuFpu.cpp']),
        'NW_NOJIT_VU_SIMD_ENV_SNAPSHOT':('Reuse one intra-call FPCR trap check in SIMD multiply-accumulate',['NWStaticVuFpu.cpp']),
        'NW_NOJIT_VU1_DISPATCH_TABLES':('Static read-only VU1 leaf dispatch tables',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_REGISTER_METADATA_CACHE':('Raw-word-guarded thread-owned VU1 register metadata cache',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_EXECUTE_CACHE':('Reuse static VU1 execute leaf addresses on PC/raw-word cache hits',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_OWNED_CONTEXT':('Single-executor VU1 derived context instead of per-instruction TLS',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU_FMAC_PAIR_ENQUEUE':('Compose one exact pipeline record for known dual-FMAC instruction pairs',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_BORROW_METADATA':('Borrow ready VU1 metadata with const readers and nested local cache entries',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_CONFLICT_PLAN':('Cache known VU1 pair conflict decisions',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_CACHED_BLOCKS':('Experimental scheduled static VU1 blocks',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_PENDING_QP':('Already-pending Q/P results in static cached VU1 blocks',['VU1microInterp.cpp']),
        'NW_NOJIT_VU_SCOPED_NORMAL':('Closed VU1 block FPCR reuse',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_CACHED_FAST_INDEX':('Direct cached VU1 state index',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_DEFERRED_CONTROLS':('Closed VU1 block deferred queue controls',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_DEFERRED_HEADERS':('Closed VU1 block deferred FMAC headers',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_CACHED_LOI':('Static VU1 cached I and LOI pairs',['VU1microInterp.cpp']),
        'NW_NOJIT_VU1_CACHED_READ_Q':('Static VU1 cached upper Q reads',['VU1microInterp.cpp']),
        'NWCACHED_CROSS_EXACT':('Exact vector cross arithmetic in cached VU1 blocks',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU_WORKLOAD_CAPTURE':('Simulator-only bounded VU workload capture',['VU1microInterp.cpp','NWVU1WorkloadCapture.cpp']),
        'NW_NOJIT_IOP_IDLE_SKIP':('Bounded exact pure-idle IOP interpreter loop skip',['R3000AInterpreter.cpp']),
        'NW_NOJIT_VU1_PAIR_FMAC_SCAN':('Share one exact VU1 upper/lower FMAC hazard scan on ready metadata pairs',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_KNOWN_MASK':('Precompiled known-mask VU1 broadcast leaves',['VU1microInterp.cpp','VUops.cpp']),
        'NW_NOJIT_VU1_BORROW_RAW_STORAGE':('Use lazy trivial storage without per-pair optional flags',['VU1microInterp.cpp']),
        'NW_NOJIT_VU_NORMAL_PROFILE':('Experimental bounded normal arithmetic profile with precise fallback',['VUops.cpp','VU1microInterp.cpp']),
        'NW_NOJIT_VU_NORMAL_FULLMASK':('Static full-mask bounded-normal vector entries',['VUops.cpp']),
        'NW_NOJIT_VU_NORMAL_KNOWNMASK':('Static XYZ/W bounded-normal vector entries',['VUops.cpp']),
        'NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS':('Aggregate experimental normal-profile exercise diagnostics',['VUops.cpp']),
        'NW_ENERGY_SLEEP_PACING':('Sleep to the frame deadline instead of active spinning',['VMManager.cpp']),
        'NW_NOJIT_FRAME_BENCHMARK':('Fixed emulated-frame benchmark diagnostics',['PerformanceMetrics.cpp']),
    }
    addition='\n'+marker+'\n'
    addition+='\toption(NW_NOJIT_MTVU_INTERPRETER "Experimental VU1 interpreter worker" OFF)\n\tif(NW_NOJIT_MTVU_INTERPRETER)\n\t\ttarget_compile_definitions(PCSX2 PUBLIC NW_NOJIT_MTVU_INTERPRETER=1)\n\tendif()\n' 
    for name,(description,files) in options.items():
        addition+=f'\toption({name} "{description}" OFF)\n\tif({name})\n'
        for file in files:
            addition+=f'\t\tset_property(SOURCE ${{ARMSX2_ROOT}}/pcsx2/{file} TARGET_DIRECTORY PCSX2\n\t\t\tAPPEND PROPERTY COMPILE_DEFINITIONS {name}=1)\n'
        addition+='\tendif()\n'
    addition+='''
	if(NW_NOJIT_VU1_EXECUTE_CACHE AND NOT NW_NOJIT_VU1_REGISTER_METADATA_CACHE)
		message(FATAL_ERROR "VU1 execute cache requires the raw-word-guarded metadata cache")
	endif()
	if(NW_NOJIT_VU1_PENDING_QP AND NOT NW_NOJIT_VU1_CACHED_BLOCKS)
		message(FATAL_ERROR "Pending VU1 Q/P requires the validated Simulator cached block interpreter")
	endif()
if(NW_NOJIT_VU_SCOPED_NORMAL)
  get_filename_component(_NW_SCOPED_PLAYER_ROOT "${ARMSX2_ROOT}/../.." ABSOLUTE)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(_NW_SCOPED_VERIFY "${_NW_SCOPED_PLAYER_ROOT}/Tools/verify_vu_scoped_fp.py")
  set(_NW_SCOPED_PINS "${_NW_SCOPED_PLAYER_ROOT}/Tools/vu_scoped_fp_pins.json")
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${_NW_SCOPED_VERIFY}" --root "${_NW_SCOPED_PLAYER_ROOT}"
    RESULT_VARIABLE _NW_SCOPED_RESULT
    OUTPUT_VARIABLE _NW_SCOPED_OUTPUT
    ERROR_VARIABLE _NW_SCOPED_ERROR
  )
  if(NOT "${_NW_SCOPED_RESULT}" STREQUAL "0")
    message(FATAL_ERROR "Scoped FP source review gate failed: ${_NW_SCOPED_OUTPUT} ${_NW_SCOPED_ERROR}")
  endif()
  # Reconfigure/reverify after any pinned input changes, including a source
  # edit after a successful configure. Requires CMake >=3.19 (string JSON).
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_NW_SCOPED_VERIFY}" "${_NW_SCOPED_PINS}")
  file(READ "${_NW_SCOPED_PINS}" _NW_SCOPED_PIN_JSON)
  string(JSON _NW_SCOPED_PIN_COUNT LENGTH "${_NW_SCOPED_PIN_JSON}" files)
  math(EXPR _NW_SCOPED_PIN_LAST "${_NW_SCOPED_PIN_COUNT}-1")
  foreach(_NW_SCOPED_PIN_INDEX RANGE 0 ${_NW_SCOPED_PIN_LAST})
    string(JSON _NW_SCOPED_PIN_PATH MEMBER "${_NW_SCOPED_PIN_JSON}" files ${_NW_SCOPED_PIN_INDEX})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
      "${_NW_SCOPED_PLAYER_ROOT}/${_NW_SCOPED_PIN_PATH}")
  endforeach()
endif()

	if(NWCACHED_CROSS_EXACT AND NOT NW_NOJIT_VU1_CACHED_BLOCKS)
		message(FATAL_ERROR "Cached cross arithmetic requires cached VU1 blocks")
	endif()
	if(NW_NOJIT_VU1_CACHED_FAST_INDEX AND NOT NW_NOJIT_VU1_CACHED_BLOCKS)
		message(FATAL_ERROR "Fast VU1 index requires cached VU1 blocks")
	endif()
	if(NW_NOJIT_VU1_DEFERRED_CONTROLS AND NOT NW_NOJIT_VU1_CACHED_BLOCKS)
		message(FATAL_ERROR "Deferred VU1 controls require Simulator cached VU1 blocks")
	endif()
	if(NW_NOJIT_VU1_DEFERRED_HEADERS)
		if(ARMSX2_REAL_DEVICE OR NOT CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator" OR
		   NOT NW_IOS_STATIC_EXECUTION OR NOT NW_NOJIT_VU1_CACHED_BLOCKS OR
		   NOT NW_NOJIT_VU1_DEFERRED_CONTROLS)
			message(FATAL_ERROR "Deferred VU1 headers require Simulator static cached blocks and deferred controls")
		endif()
	endif()
	if(NW_NOJIT_VU1_CACHED_LOI AND (ARMSX2_REAL_DEVICE OR
	   NOT CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator" OR NOT NW_IOS_STATIC_EXECUTION OR
	   NOT NW_NOJIT_VU1_CACHED_BLOCKS))
		message(FATAL_ERROR "Cached VU1 LOI requires Simulator static cached blocks")
	endif()
	if(NW_NOJIT_VU1_CACHED_READ_Q AND (ARMSX2_REAL_DEVICE OR
	   NOT CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator" OR NOT NW_IOS_STATIC_EXECUTION OR
	   NOT NW_NOJIT_VU1_CACHED_BLOCKS))
		message(FATAL_ERROR "Cached VU1 upper Q reads require Simulator static cached blocks")
	endif()
	if(NW_NOJIT_VU_SCOPED_NORMAL AND NOT NW_NOJIT_VU1_CACHED_BLOCKS)
		message(FATAL_ERROR "Scoped Normal requires Simulator cached VU1 blocks")
	endif()
	if(NW_NOJIT_VU1_CACHED_BLOCKS)
		if(ARMSX2_REAL_DEVICE OR NOT NW_IOS_STATIC_EXECUTION OR NW_NOJIT_VU_WORKLOAD_CAPTURE OR
		   NW_NOJIT_RUNTIME_PROFILE OR NW_NOJIT_EE_PROFILE OR NW_NOJIT_VU_FPU_PROFILE OR NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS OR
		   NOT NW_NOJIT_MTVU_INTERPRETER OR NOT NW_NOJIT_VU1_OWNED_CONTEXT OR
		   NOT NW_NOJIT_VU1_BORROW_METADATA OR NOT NW_NOJIT_VU1_EXECUTE_CACHE OR
		   NOT NW_NOJIT_VU_NORMAL_PROFILE OR NOT NW_NOJIT_VU_NORMAL_FULLMASK OR NOT NW_NOJIT_VU_NORMAL_KNOWNMASK)
			message(FATAL_ERROR "Cached VU1 blocks require the validated Simulator static execution prerequisites")
		endif()
		if(NW_NOJIT_VU1_PENDING_QP)
			set(_NW_VU1_CACHED_STATE_CAPACITY 16384)
		else()
			set(_NW_VU1_CACHED_STATE_CAPACITY 4096)
		endif()
		set_property(SOURCE "${ARMSX2_ROOT}/pcsx2/VU1microInterp.cpp" TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_DEFINITIONS NW_NOJIT_VU_NORMAL_FULLMASK=1 NW_NOJIT_VU_NORMAL_KNOWNMASK=1 NW_VU1_CACHED_STATE_CAPACITY=${_NW_VU1_CACHED_STATE_CAPACITY})
	endif()
	if(NW_NOJIT_VU_WORKLOAD_CAPTURE)
		if(ARMSX2_REAL_DEVICE)
			message(FATAL_ERROR "VU workload capture is a Simulator-only diagnostic")
		endif()
		target_sources(PCSX2 PRIVATE "${ARMSX2_ROOT}/pcsx2/NWVU1WorkloadCapture.cpp")
	endif()
	if(NW_NOJIT_IOP_IDLE_SKIP AND NOT NW_IOS_STATIC_EXECUTION)
		message(FATAL_ERROR "The IOP idle skip requires static execution")
	endif()
	if(NW_NOJIT_IOP_IDLE_SKIP)
		set_property(SOURCE "${ARMSX2_ROOT}/pcsx2/R3000AInterpreter.cpp" APPEND PROPERTY
			COMPILE_DEFINITIONS NW_IOS_STATIC_EXECUTION=$<BOOL:${NW_IOS_STATIC_EXECUTION}>)
	endif()
	if(NW_NOJIT_VU1_PAIR_FMAC_SCAN AND (NOT NW_IOS_STATIC_EXECUTION OR NOT NW_NOJIT_VU1_BORROW_METADATA))
		message(FATAL_ERROR "The VU1 pair FMAC scan requires static execution and borrowed metadata")
	endif()
	if(NW_NOJIT_VU1_KNOWN_MASK AND (NOT NW_IOS_STATIC_EXECUTION OR NOT NW_NOJIT_VU1_EXECUTE_CACHE OR NOT NW_NOJIT_VU1_REGISTER_METADATA_CACHE))
		message(FATAL_ERROR "Known-mask VU1 leaves require static execution, execute cache and metadata cache")
	endif()
	if(NW_NOJIT_VU1_OWNED_CONTEXT AND (NOT NW_IOS_STATIC_EXECUTION OR NOT NW_NOJIT_VU1_REGISTER_METADATA_CACHE))
		message(FATAL_ERROR "Owned VU1 context requires static execution and raw-word-guarded metadata cache")
	endif()
	if(NW_NOJIT_VU_FMAC_PAIR_ENQUEUE AND NOT NW_NOJIT_VU1_REGISTER_METADATA_CACHE)
		message(FATAL_ERROR "Dual-FMAC enqueue requires known raw-word-guarded metadata")
	endif()
	if(NW_NOJIT_VU1_BORROW_METADATA AND (NOT NW_NOJIT_VU1_REGISTER_METADATA_CACHE OR NOT NW_NOJIT_VU1_OWNED_CONTEXT))
		message(FATAL_ERROR "Borrowed VU1 metadata requires the owned context and raw-word-guarded cache")
	endif()
	if(NW_NOJIT_VU1_CONFLICT_PLAN AND (NOT NW_NOJIT_VU1_REGISTER_METADATA_CACHE OR NOT NW_NOJIT_VU1_BORROW_METADATA OR NOT NW_NOJIT_VU1_OWNED_CONTEXT))
		message(FATAL_ERROR "VU1 conflict plans require metadata cache, borrowing and owned context")
	endif()
	if(NW_NOJIT_VU1_BORROW_RAW_STORAGE AND NOT NW_NOJIT_VU1_BORROW_METADATA)
		message(FATAL_ERROR "Lazy VU1 storage requires borrowed metadata")
	endif()
	if(NW_NOJIT_VU_NORMAL_FULLMASK AND NOT NW_NOJIT_VU_NORMAL_PROFILE)
		message(FATAL_ERROR "Full-mask entries require the bounded normal profile")
	endif()
	if(NW_NOJIT_VU_NORMAL_KNOWNMASK AND (NOT NW_IOS_STATIC_EXECUTION OR NOT NW_NOJIT_VU_NORMAL_PROFILE OR NOT NW_NOJIT_VU_SIMD OR NOT NW_NOJIT_VU_NORMAL_FULLMASK))
		message(FATAL_ERROR "XYZ/W kernels require static execution, normal profile, SIMD and full-mask kernels")
	endif()
	if(NW_NOJIT_VU_NORMAL_KNOWNMASK)
		set(nw_normal_known_mask_source ${ARMSX2_ROOT}/../../StaticArithmetic/NWStaticVuNormalKnownMask.cpp)
		target_sources(PCSX2 PRIVATE ${nw_normal_known_mask_source})
		set_property(SOURCE ${nw_normal_known_mask_source} TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_DEFINITIONS NW_NOJIT_VU_NORMAL_KNOWNMASK=1)
		set_property(SOURCE ${nw_normal_known_mask_source} TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_OPTIONS -frounding-math -ffp-exception-behavior=strict -ffp-contract=off)
		if(NW_NOJIT_VU_THINLTO)
			set_property(SOURCE ${nw_normal_known_mask_source} TARGET_DIRECTORY PCSX2
				APPEND PROPERTY COMPILE_OPTIONS -flto=thin)
		endif()
	endif()
	if(NW_NOJIT_VU_NORMAL_PROFILE)
		set(nw_normal_source ${ARMSX2_ROOT}/../../StaticArithmetic/NWStaticVuNormalProfile.cpp)
		target_sources(PCSX2 PRIVATE ${nw_normal_source})
		set_property(SOURCE ${nw_normal_source} TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_DEFINITIONS NW_NOJIT_VU_NORMAL_PROFILE=1)
		set_property(SOURCE ${nw_normal_source} TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_OPTIONS -frounding-math -ffp-exception-behavior=strict -ffp-contract=off)
		if(NW_NOJIT_VU_THINLTO)
			set_property(SOURCE ${nw_normal_source} TARGET_DIRECTORY PCSX2
				APPEND PROPERTY COMPILE_OPTIONS -flto=thin)
		endif()
	endif()
	if(NW_NOJIT_VU_NORMAL_FULLMASK)
		set(nw_normal_fullmask_source ${ARMSX2_ROOT}/../../StaticArithmetic/NWStaticVuNormalFullMask.cpp)
		target_sources(PCSX2 PRIVATE ${nw_normal_fullmask_source})
		set_property(SOURCE ${nw_normal_fullmask_source} TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_DEFINITIONS NW_NOJIT_VU_NORMAL_FULLMASK=1)
		set_property(SOURCE ${nw_normal_fullmask_source} TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_OPTIONS -frounding-math -ffp-exception-behavior=strict -ffp-contract=off)
		if(NW_NOJIT_VU_THINLTO)
			set_property(SOURCE ${nw_normal_fullmask_source} TARGET_DIRECTORY PCSX2
				APPEND PROPERTY COMPILE_OPTIONS -flto=thin)
		endif()
	endif()
	if(NW_NOJIT_VU_SIMD)
		target_sources(PCSX2 PRIVATE ${ARMSX2_ROOT}/pcsx2/NWStaticVuFpu.cpp)
	endif()
	if(NW_NOJIT_VU_SIMD_EXACT32 AND NOT NW_NOJIT_VU_SIMD)
		message(FATAL_ERROR "The FP32 SIMD specialization requires NW_NOJIT_VU_SIMD")
	endif()
	if(NW_NOJIT_VU_SIMD_ENV_SNAPSHOT AND NOT NW_NOJIT_VU_SIMD)
		message(FATAL_ERROR "The intra-call SIMD environment snapshot requires NW_NOJIT_VU_SIMD")
	endif()
	if(NW_NOJIT_VU_SIMD_MASKED AND NOT NW_NOJIT_VU_SIMD_EXACT32)
		message(FATAL_ERROR "Masked SIMD requires the validated FP32 SIMD specialization")
	endif()
	if(NW_NOJIT_VU_SIMD_FORCEINLINE AND (NOT NW_NOJIT_VU_SIMD OR NOT NW_NOJIT_VU_THINLTO))
		message(FATAL_ERROR "SIMD kernel inlining requires SIMD and selective ThinLTO")
	endif()
	option(NW_NOJIT_VU_THINLTO "Selective static cross-file optimization of VU and exact FPU" OFF)
	option(NW_NOJIT_VU_FLAGS_THINLTO "Include exact MAC/STATUS flag helpers in selective ThinLTO" OFF)
	if(NW_NOJIT_VU_FLAGS_THINLTO AND NOT NW_NOJIT_VU_THINLTO)
		message(FATAL_ERROR "VU flag inlining requires selective ThinLTO")
	endif()
	if(NW_NOJIT_VU_FLAGS_THINLTO)
		set_property(SOURCE ${ARMSX2_ROOT}/pcsx2/VUflags.cpp TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_OPTIONS -flto=thin)
	endif()
	if(NW_NOJIT_VU_THINLTO)
		foreach(nw_vu_source FPU.cpp VUops.cpp VU0microInterp.cpp VU1microInterp.cpp NWStaticVuFpu.cpp)
			set_property(SOURCE ${ARMSX2_ROOT}/pcsx2/${nw_vu_source} TARGET_DIRECTORY PCSX2
				APPEND PROPERTY COMPILE_OPTIONS -flto=thin)
		endforeach()
	endif()
	if(NW_NOJIT_FPU_AAPCS OR NW_NOJIT_FPU_SHORTCUTS OR NW_NOJIT_VU_THINLTO OR NW_NOJIT_VU_SIMD OR NW_NOJIT_FPU_EXACT32)
		foreach(nw_math_source FPU.cpp VUops.cpp VU0microInterp.cpp VU1microInterp.cpp NWStaticVuFpu.cpp)
			set_property(SOURCE ${ARMSX2_ROOT}/pcsx2/${nw_math_source} TARGET_DIRECTORY PCSX2
				APPEND PROPERTY COMPILE_OPTIONS -frounding-math -ffp-exception-behavior=strict -ffp-contract=off)
		endforeach()
	endif()
	include(${ARMSX2_ROOT}/../../StaticArithmetic/NWHotCPUTarget.cmake)
	option(NW_SIMULATOR_METAL_FEEDBACK_COPY "Simulator-only conservative per-primitive framebuffer-copy prototype" OFF)
	if(NW_SIMULATOR_METAL_FEEDBACK_COPY)
		if(ARMSX2_REAL_DEVICE)
			message(FATAL_ERROR "Framebuffer-copy prototype is restricted to Simulator")
		endif()
		set_property(SOURCE ${ARMSX2_ROOT}/pcsx2/GS/Renderers/Metal/GSDeviceMTL.mm TARGET_DIRECTORY PCSX2
			APPEND PROPERTY COMPILE_DEFINITIONS NW_SIMULATOR_METAL_FEEDBACK_COPY=1)
	endif()
	# End Wayfinder static interpreter options
'''
    assert (Path(root)/'CMake/InterpreterOptions.cmake').exists()
    result=source
    if marker not in source:
        head,tail=source.split(needle,1)
        result=head+needle+'\n'+marker+'\n'+tail.lstrip('\n')
    if result!=cmake.read_text():cmake.write_text(result)
