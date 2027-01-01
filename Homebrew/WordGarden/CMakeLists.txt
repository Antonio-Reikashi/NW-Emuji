cmake_minimum_required(VERSION 3.16)

if(VITA OR DEFINED ENV{VITASDK} AND CMAKE_TOOLCHAIN_FILE MATCHES "vita")
  include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
endif()

project(WordGarden C)
set(CMAKE_C_STANDARD 99)

set(WG_TITLE "Word Garden")
set(WG_TITLE_ID "NWGD00001")
set(WG_VERSION "01.00")
set(WG_PYTHON "python3" CACHE STRING "Python used to build assets")

if(PSP)
  set(WG_SCALE 0.5)
  set(WG_ASSETS ${CMAKE_SOURCE_DIR}/build/assets-psp)
else()
  set(WG_SCALE 1.0)
  set(WG_ASSETS ${CMAKE_SOURCE_DIR}/build/assets-vita)
endif()

add_custom_command(
  OUTPUT ${WG_ASSETS}/sprites.wga
  COMMAND ${WG_PYTHON} ${CMAKE_SOURCE_DIR}/tools/build_assets.py --scale ${WG_SCALE} --out ${WG_ASSETS}
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/build_assets.py ${CMAKE_SOURCE_DIR}/tools/art.py
          ${CMAKE_SOURCE_DIR}/data/words.json ${CMAKE_SOURCE_DIR}/data/ui_strings.json
  COMMENT "Building Word Garden assets (scale ${WG_SCALE})")
add_custom_target(wg_assets DEPENDS ${WG_ASSETS}/sprites.wga)

set(SRC src/game.c src/gfx.c src/plat_common.c)

if(VITA)
  add_executable(${PROJECT_NAME} ${SRC} src/plat_vita.c)
  add_dependencies(${PROJECT_NAME} wg_assets)
  target_compile_options(${PROJECT_NAME} PRIVATE -O2 -Wall -Wno-unused-function)
  target_link_libraries(${PROJECT_NAME}
    SDL2 SceAppUtil_stub SceSysmodule_stub SceDisplay_stub SceCtrl_stub SceAudio_stub SceAudioIn_stub
    SceGxm_stub SceCommonDialog_stub SceTouch_stub SceHid_stub SceMotion_stub SceIme_stub ScePower_stub
    SceKernelDmacMgr_stub SceAppMgr_stub m pthread)
  vita_create_self(eboot.bin ${PROJECT_NAME} UNSAFE)
  set(WG_PACK
    ${CMAKE_SOURCE_DIR}/livearea/icon0.png=sce_sys/icon0.png
    ${CMAKE_SOURCE_DIR}/livearea/pic0.png=sce_sys/pic0.png
    ${CMAKE_SOURCE_DIR}/livearea/bg.png=sce_sys/livearea/contents/bg.png
    ${CMAKE_SOURCE_DIR}/livearea/startup.png=sce_sys/livearea/contents/startup.png
    ${CMAKE_SOURCE_DIR}/livearea/template.xml=sce_sys/livearea/contents/template.xml
    ${CMAKE_SOURCE_DIR}/LICENSE=LICENSE.txt
    ${CMAKE_SOURCE_DIR}/assets/fonts/OFL.txt=OFL.txt
    ${CMAKE_SOURCE_DIR}/CREDITS.md=CREDITS.txt)
  foreach(f bg sprites text_jp text_it text_en text_ja text_fr text_de text_es text_pt text_ko text_zh text_ar)
    list(APPEND WG_PACK ${WG_ASSETS}/${f}.wga=assets/${f}.wga)
  endforeach()
  set(WG_PACK_ARGS)
  foreach(p ${WG_PACK})
    list(APPEND WG_PACK_ARGS -a ${p})
  endforeach()
  add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/param.sfo
    COMMAND ${VITASDK}/bin/vita-mksfoex -s APP_VER=${WG_VERSION} -s TITLE_ID=${WG_TITLE_ID} -d ATTRIBUTE2=12 ${WG_TITLE} ${CMAKE_BINARY_DIR}/param.sfo
    VERBATIM)
  add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.vpk
    COMMAND ${VITASDK}/bin/vita-pack-vpk -s ${CMAKE_BINARY_DIR}/param.sfo -b ${CMAKE_BINARY_DIR}/eboot.bin ${WG_PACK_ARGS} ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.vpk
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/${WG_TITLE_ID}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/${WG_TITLE_ID}
    COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_BINARY_DIR}/${WG_TITLE_ID} ${CMAKE_COMMAND} -E tar xf ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.vpk
    DEPENDS ${CMAKE_BINARY_DIR}/eboot.bin ${CMAKE_BINARY_DIR}/param.sfo ${WG_ASSETS}/sprites.wga
    COMMENT "Packing ${PROJECT_NAME}.vpk and the unpacked ${WG_TITLE_ID} folder"
    VERBATIM)
  add_custom_target(vpk ALL DEPENDS ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.vpk)
  add_dependencies(vpk eboot.bin-self)
elseif(PSP)
  add_executable(${PROJECT_NAME} ${SRC} src/plat_psp.c)
  add_dependencies(${PROJECT_NAME} wg_assets)
  target_compile_options(${PROJECT_NAME} PRIVATE -O2 -Wall -Wno-unused-function)
  target_link_libraries(${PROJECT_NAME} SDL2main SDL2 m GL pspvram pspaudio pspvfpu pspdisplay pspgu pspge pspdebug pspctrl psphprm psprtc psppower psputility)
  set(WG_PSP_DIR "${CMAKE_BINARY_DIR}/pkg/Word Garden")
  create_pbp_file(
    TARGET ${PROJECT_NAME}
    TITLE "${WG_TITLE}"
    ICON_PATH ${CMAKE_SOURCE_DIR}/livearea/psp_icon0.png
    BACKGROUND_PATH ${CMAKE_SOURCE_DIR}/livearea/psp_pic1.png
    OUTPUT_DIR ${WG_PSP_DIR})
  add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${WG_PSP_DIR}/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${WG_ASSETS} ${WG_PSP_DIR}/assets
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/LICENSE ${WG_PSP_DIR}/LICENSE.txt
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/assets/fonts/OFL.txt ${WG_PSP_DIR}/OFL.txt
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/CREDITS.md ${WG_PSP_DIR}/CREDITS.txt
    VERBATIM)
else()
  find_package(SDL2 REQUIRED)
  add_executable(${PROJECT_NAME} ${SRC} src/plat_desktop.c)
  add_dependencies(${PROJECT_NAME} wg_assets)
  target_compile_options(${PROJECT_NAME} PRIVATE -O2 -Wall -Wno-unused-function)
  target_include_directories(${PROJECT_NAME} PRIVATE ${SDL2_INCLUDE_DIRS} /opt/homebrew/include)
  target_link_libraries(${PROJECT_NAME} ${SDL2_LIBRARIES} m)
endif()
