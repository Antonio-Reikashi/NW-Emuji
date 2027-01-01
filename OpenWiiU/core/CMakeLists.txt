# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.24)
project(NWWiiUCore C CXX OBJC OBJCXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(NW_WIIU_MEASURE "Per-core host cycle counters (Mac test builds)" OFF)
set(NW_WIIU_PREFIX_MAP "" CACHE STRING "List of from=to path replacements")

set(NW_WIIU_CODEC ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/nw_syscodec CACHE PATH "System video decoder sources")

set(SRC ${NW_WIIU_SOURCE}/src)
set(DEP ${NW_WIIU_SOURCE}/dependencies)
set(HERE ${CMAKE_CURRENT_SOURCE_DIR})

file(GLOB_RECURSE ALL_SOURCES CONFIGURE_DEPENDS
	${SRC}/Cafe/*.cpp ${SRC}/Cafe/*.mm ${SRC}/Cemu/*.cpp ${SRC}/Common/*.cpp ${SRC}/config/*.cpp
	${SRC}/util/*.cpp ${SRC}/audio/*.cpp ${SRC}/input/*.cpp)

set(EXCLUDE_PATTERNS
	"/gui/" "/imgui/" "/Latte/Renderer/OpenGL/" "/Latte/Renderer/Vulkan/"
	"/Espresso/Recompiler/"
	"/Cemu/napi/" "/Cemu/ncrypto/" "/Cemu/nex/" "/Cemu/Tools/DownloadManager/" "/Cemu/DiscordPresence/"
	"/Filesystem/FST/" "/Filesystem/WUD/" "fscDeviceWud.cpp"
	"iosu_crypto.cpp" "/IOSU/ccr_nfc/" "boss_service.cpp" "/nn_idbe/" "/nn_nfp/" "/nlibcurl/" "/nlibnss/" "/nn_olv/"
	"H264DecBackendAVC.cpp" "BackendLibusb.cpp" "libusbWrapper.cpp" "SkylanderXbox360.cpp" "nsyshid/Dimensions.cpp" "nsyshid/Infinity.cpp" "nsyshid/Skylander.cpp" "nsyshid/BackendEmulated.cpp"
	"/input/api/SDL/" "/input/api/DSU/" "/input/api/Wiimote/" "/input/api/XInput/" "/input/api/DirectInput/" "/input/api/GameCube/"
	"CubebAPI.cpp" "CubebInputAPI.cpp" "DirectSoundAPI.cpp" "XAudio27API.cpp" "XAudio2API.cpp" "audio/IAudioAPI.cpp"
	"_win32.cpp" "/windows/" "Win.cpp" "SystemInfoLinux.cpp" "SystemInfoStub.cpp" "ELFSymbolTable.cpp"
	"LatteOverlay.cpp" "ScreenSaver"
	"/main.cpp" "mainLLE.cpp" "LaunchSettings.cpp"
	"/Debugger/GDBStub.cpp" "/util/Socket/" "/nsysnet/nsysnet.cpp" "/libs/ntag/ntag.cpp" "util/crypto/aes128.cpp"
	"FiberUnix.cpp" "FiberWin.cpp" "Renderer/Metal/MetalLayer.mm" "Renderer/MetalView.mm"
)
set(ENGINE_SOURCES "")
foreach(f ${ALL_SOURCES})
	set(skip FALSE)
	foreach(p ${EXCLUDE_PATTERNS})
		string(FIND "${f}" "${p}" pos)
		if(NOT pos EQUAL -1)
			set(skip TRUE)
		endif()
	endforeach()
	if(NOT skip)
		list(APPEND ENGINE_SOURCES ${f})
	endif()
endforeach()

file(GLOB HOST_SOURCES CONFIGURE_DEPENDS ${HERE}/src/*.cpp ${HERE}/src/*.mm ${HERE}/src/*.S)
if(NOT NW_WIIU_MEASURE)
	list(REMOVE_ITEM HOST_SOURCES ${HERE}/src/measure.cpp)
endif()
option(NW_WIIU_UCONTEXT "Guest-thread fibers on the system context switch; OFF (default): own arm64 switch without the system calls of swapcontext" OFF)
if(NW_WIIU_UCONTEXT)
	list(REMOVE_ITEM HOST_SOURCES ${HERE}/src/fiber_nw.cpp ${HERE}/src/fiber_switch_arm64.S)
	list(APPEND HOST_SOURCES ${SRC}/util/Fiber/FiberUnix.cpp)
endif()
set(IMGUI_SOURCES ${DEP}/imgui/imgui.cpp ${DEP}/imgui/imgui_draw.cpp ${DEP}/imgui/imgui_tables.cpp ${DEP}/imgui/imgui_widgets.cpp ${SRC}/imgui/imgui_extension.cpp ${SRC}/imgui/imgui_impl_metal.mm)
set(ZARCHIVE_SOURCES ${DEP}/ZArchive/src/zarchivereader.cpp ${DEP}/ZArchive/src/zarchivewriter.cpp ${DEP}/ZArchive/src/sha_256.c)
file(GLOB ZSTD_SOURCES ${NW_WIIU_ZSTD}/lib/common/*.c ${NW_WIIU_ZSTD}/lib/compress/*.c ${NW_WIIU_ZSTD}/lib/decompress/*.c)

file(GLOB CODEC_SOURCES CONFIGURE_DEPENDS ${NW_WIIU_CODEC}/*.cpp)
add_library(NWWiiUCore SHARED ${ENGINE_SOURCES} ${HOST_SOURCES} ${CODEC_SOURCES} ${IMGUI_SOURCES} ${ZARCHIVE_SOURCES} ${ZSTD_SOURCES}
	${NW_WIIU_DEPS}/pugixml/pugixml.cpp ${SRC}/resource/CafeDefaultFont.cpp ${HERE}/include/wiiu_core.h)

target_include_directories(NWWiiUCore PRIVATE
	${HERE}/include ${HERE}/src ${HERE}/shim ${NW_WIIU_INTERP}
	${SRC} ${SRC}/Cafe ${SRC}/input ${SRC}/gui/interface ${DEP}/ZArchive/include ${DEP}/imgui ${DEP}/metal-cpp
	${NW_WIIU_DEPS}/boost ${NW_WIIU_DEPS}/fmt/include ${NW_WIIU_DEPS}/glm ${NW_WIIU_DEPS}/pugixml ${NW_WIIU_DEPS}/rapidjson
	${NW_WIIU_ZSTD}/lib ${NW_WIIU_CODEC})

target_compile_definitions(NWWiiUCore PRIVATE
	EMULATOR_VERSION_MAJOR=2 EMULATOR_VERSION_MINOR=0 EMULATOR_VERSION_PATCH=0
	_XOPEN_SOURCE FMT_HEADER_ONLY NW_WIIU_HOST=1 NW_WIIU_CORE=1 NWCI_NOCOUNT=1 BOOST_NOWIDE_NO_LIB ENABLE_METAL IMGUI_IMPL_METAL_CPP
	ZSTD_DISABLE_ASM=1 $<$<BOOL:${NW_WIIU_MEASURE}>:NW_WIIU_MEASURE=1>)
target_compile_options(NWWiiUCore PRIVATE
	$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-include ${HERE}/shim/nw_platform.h -Wno-multichar -Wno-invalid-offsetof -Wno-switch -Wno-ignored-attributes -Wno-deprecated-enum-enum-conversion -Wno-ambiguous-reversed-operator -Wno-deprecated-declarations -Wno-nan-infinity-disabled>
	-fno-strict-aliasing -fvisibility=hidden)
foreach(m ${NW_WIIU_PREFIX_MAP})
	target_compile_options(NWWiiUCore PRIVATE "-ffile-prefix-map=${m}")
endforeach()
target_precompile_headers(NWWiiUCore PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SRC}/Common/precompiled.h>)
set_source_files_properties(${CODEC_SOURCES} ${ZARCHIVE_SOURCES} ${ZSTD_SOURCES} ${NW_WIIU_DEPS}/pugixml/pugixml.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

target_link_libraries(NWWiiUCore PRIVATE z
	"-framework Foundation" "-framework CoreFoundation" "-framework Metal" "-framework QuartzCore" "-framework AudioToolbox"
	"-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox")
target_link_options(NWWiiUCore PRIVATE -Wl,-exported_symbols_list,${HERE}/exports.txt -Wl,-dead_strip)

set_target_properties(NWWiiUCore PROPERTIES
	FRAMEWORK TRUE
	FRAMEWORK_VERSION A
	MACOSX_FRAMEWORK_IDENTIFIER org.nwemuji.wiiucore
	MACOSX_FRAMEWORK_SHORT_VERSION_STRING 0.1.0
	MACOSX_FRAMEWORK_BUNDLE_VERSION 1
	PUBLIC_HEADER ${HERE}/include/wiiu_core.h
	XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)

set(NW_FONTS ${NW_WIIU_SOURCE}/bin/resources/sharedFonts)
add_custom_command(TARGET NWWiiUCore POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NW_FONTS}/CafeCn.ttf $<TARGET_FILE_DIR:NWWiiUCore>/NotoSansSC-Medium.ttf
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NW_FONTS}/CafeKr.ttf $<TARGET_FILE_DIR:NWWiiUCore>/NotoSansKR-Medium.ttf
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NW_FONTS}/CafeStd.ttf $<TARGET_FILE_DIR:NWWiiUCore>/NotoSansJP-Medium.ttf
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NW_FONTS}/CafeTw.ttf $<TARGET_FILE_DIR:NWWiiUCore>/NotoSansTC-Medium.ttf)
