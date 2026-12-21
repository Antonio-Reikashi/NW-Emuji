// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#define NW_CONFIG_SHARED(X) \
 X(Resolution, "resolution-multiplier", resolution_multiplier, 1, 1, 3, 1) \
 X(Anisotropy, "anisotropic-filtering", anisotropic_filtering, 1, 1, 16, 0) \
 X(TextureCache, "texture-cache", texture_cache, 1, 0, 1, 1) \
 X(HighAccuracy, "high-accuracy", high_accuracy, 0, 0, 1, 1) \
 X(DisableSurfaceSync, "disable-surface-sync", disable_surface_sync, 1, 0, 1, 0) \
 X(AsyncPipelines, "async-pipeline-compilation", async_pipeline_compilation, 1, 0, 1, 0) \
 X(VSync, "v-sync", v_sync, 1, 0, 1, 0) \
 X(Volume, "audio-volume", audio_volume, 100, 0, 100, 0) \
 X(NGS, "ngs-enable", ngs_enable, 1, 0, 1, 1) \
 X(PSTV, "pstv-mode", pstv_mode, 0, 0, 1, 1) \
 X(SystemLanguage, "sys-lang", sys_lang, 1, 0, 19, 0) \
 X(ConfirmButton, "sys-button", sys_button, 1, 0, 1, 0) \
 X(DateFormat, "sys-date-format", sys_date_format, 2, 0, 2, 0) \
 X(TimeFormat, "sys-time-format", sys_time_format, 0, 0, 1, 0) \
 X(Modules, "modules-mode", modules_mode, 0, 0, 2, 1) \
 X(ImportTextures, "import-textures", import_textures, 0, 0, 1, 0)
#define NW_CONFIG_SHARED_V25(X) \
 X(DialogLanguage, "dialog-lang", dialog_lang, -1, -1, 19, 0)
#define NW_CONFIG_SHARED_V26(X) \
 X(FrameInterpolation, "frame-interpolation", frame_interpolation, 0, 0, 2, 0)
#define NW_CONFIG_SHARED_V27(X) \
 X(LanguageFromRegion, "language-from-region", language_from_region, 0, 0, 1, 1)
#define NW_CONFIG_GLOBAL(X) \
 X(ShowShaders, "show-compile-shaders", show_compile_shaders, 0, 0, 1, 0) \
 X(Performance, "performance-overlay", performance_overlay, 0, 0, 1, 0) \
 X(PerformanceDetail, "performance-overlay-detail", performance_overlay_detail, 0, 0, 3, 0) \
 X(PerformancePosition, "performance-overlay-position", performance_overlay_position, 0, 0, 5, 0) \
 X(AnalogMultiplier, "controller-analog-multiplier", controller_analog_multiplier, 1, .5, 2, 0) \
 X(LogLevel, "log-level", log_level, 3, 0, 6, 0)
#define NW_CONFIG_IOS(X) \
 X(ThermalProtection, "ios-thermal-protection", unused, 1, 0, 1, 0) \
 X(PrecompileShaders, "ios-precompile-shaders", unused, 1, 0, 1, 1) \
 X(Deadzone, "ios-stick-deadzone", unused, .08, 0, .3, 0) \
 X(RunSnap, "ios-stick-run-snap", unused, 1, 0, 1, 0) \
 X(ControlsOpacity, "ios-controls-opacity", unused, .55, .2, 1, 0) \
 X(ControlsSize, "ios-controls-size", unused, 1, .85, 1.2, 0) \
 X(Haptics, "ios-haptics", unused, 1, 0, 1, 0) \
 X(Mirrored, "ios-controls-mirrored", unused, 0, 0, 1, 0) \
 X(TouchMode, "ios-touch-mode", unused, 0, 0, 3, 0)
