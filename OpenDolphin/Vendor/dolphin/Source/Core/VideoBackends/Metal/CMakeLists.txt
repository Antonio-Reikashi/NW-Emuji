add_library(videometal
  MRCHelpers.h
  MTLBoundingBox.mm
  MTLBoundingBox.h
  MTLGfx.mm
  MTLGfx.h
  MTLMain.mm
  MTLObjectCache.h
  MTLObjectCache.mm
  MTLPerfQuery.mm
  MTLPerfQuery.h
  MTLPipeline.mm
  MTLPipeline.h
  MTLShader.mm
  MTLShader.h
  MTLStateTracker.mm
  MTLStateTracker.h
  MTLTexture.mm
  MTLTexture.h
  MTLUtil.mm
  MTLUtil.h
  MTLVertexFormat.mm
  MTLVertexFormat.h
  MTLVertexManager.mm
  MTLVertexManager.h
  VideoBackend.h
)

find_library(METAL_LIBRARY Metal)
find_library(QUARTZCORE_LIBRARY QuartzCore)

target_link_libraries(videometal
PUBLIC
  common
  videocommon
PRIVATE
  spirv_cross
  ${FOUNDATION_LIBRARY}
  ${METAL_LIBRARY}
  ${QUARTZCORE_LIBRARY}
)

target_compile_options(videometal PRIVATE -fno-objc-arc)

set(NW_FRAMEGEN_DIR "" CACHE PATH "Directory of NWFrameInterpolator.mm (frame interpolation)")
if(NW_FRAMEGEN_DIR)
  if(NOT EXISTS "${NW_FRAMEGEN_DIR}/NWFrameInterpolator.mm")
    message(FATAL_ERROR "NW_FRAMEGEN_DIR has no NWFrameInterpolator.mm: ${NW_FRAMEGEN_DIR}")
  endif()
  target_sources(videometal PRIVATE "${NW_FRAMEGEN_DIR}/NWFrameInterpolator.mm"
    "${NW_FRAMEGEN_DIR}/NWFrameUpscaler.mm")
  set_source_files_properties("${NW_FRAMEGEN_DIR}/NWFrameInterpolator.mm" "${NW_FRAMEGEN_DIR}/NWFrameUpscaler.mm"
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  set_source_files_properties("${NW_FRAMEGEN_DIR}/NWFrameInterpolator.mm" PROPERTIES COMPILE_DEFINITIONS NW_FRAMEGEN_SYSTEM)
  target_include_directories(videometal PRIVATE "${NW_FRAMEGEN_DIR}")
  target_compile_definitions(videometal PRIVATE NW_FRAMEGEN=1)
  find_library(VIDEOTOOLBOX_LIBRARY VideoToolbox)
  find_library(COREVIDEO_LIBRARY CoreVideo)
  find_library(COREMEDIA_LIBRARY CoreMedia)
  target_link_libraries(videometal PRIVATE ${VIDEOTOOLBOX_LIBRARY} ${COREVIDEO_LIBRARY} ${COREMEDIA_LIBRARY})
endif()
