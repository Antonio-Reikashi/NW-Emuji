// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef NW_DOLPHIN_H
#define NW_DOLPHIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NWD_API __attribute__((visibility("default")))

typedef enum nwd_button : uint32_t
{
  NWD_BTN_A = 1u << 0,
  NWD_BTN_B = 1u << 1,
  NWD_BTN_X = 1u << 2,
  NWD_BTN_Y = 1u << 3,
  NWD_BTN_Z = 1u << 4,
  NWD_BTN_START = 1u << 5,
  NWD_BTN_UP = 1u << 6,
  NWD_BTN_DOWN = 1u << 7,
  NWD_BTN_LEFT = 1u << 8,
  NWD_BTN_RIGHT = 1u << 9,
  NWD_BTN_L = 1u << 10,
  NWD_BTN_R = 1u << 11,
} nwd_button;

typedef enum nwd_option : int32_t
{
  NWD_OPT_INTERNAL_RESOLUTION = 1,
  NWD_OPT_ASPECT = 2,
  NWD_OPT_VOLUME = 3,
  NWD_OPT_SPEED_LIMIT = 4,
  NWD_OPT_DUAL_CORE = 5,
  NWD_OPT_SHADER_MODE = 6,
  NWD_OPT_WAIT_FOR_SHADERS = 7,
  NWD_OPT_SMOOTH_PRESENTATION = 8,
  NWD_OPT_IDLE_SKIP_EXT = 9,
  NWD_OPT_WII_LANGUAGE = 10,
  NWD_OPT_WII_APP_LANGUAGE = 11,
  NWD_OPT_WII_WIDESCREEN = 12,
  NWD_OPT_WII_SENSOR_BAR = 13,
  NWD_OPT_WII_IR_SENSITIVITY = 14,
  NWD_OPT_WII_PAL60 = 15,
  NWD_OPT_WII_SCREENSAVER = 16,
  NWD_OPT_WII_SPEAKER = 17,
  NWD_OPT_WII_GC_PADS = 18,
  NWD_OPT_PREPARE_CAP_SECONDS = 19,
  NWD_OPT_FRAME_INTERPOLATION = 20,
  NWD_OPT_THREAD_QOS = 21,
  NWD_OPT_GPU_IDLE_SPIN_US = 22,
  NWD_OPT_MIXER_SKIP_SILENT = 23,
} nwd_option;

typedef struct nwd_disc_info
{
  char game_id[16];
  char title[256];
  char maker[64];
  uint64_t file_size;
  int32_t is_wii;
  uint32_t banner_width;
  uint32_t banner_height;
} nwd_disc_info;

typedef struct nwd_stats
{
  double fps;
  double vps;
  double speed;
  int32_t running;
  int32_t paused;
  uint64_t idle_skips;
} nwd_stats;

NWD_API int nwd_init(const char* user_dir);
NWD_API const char* nwd_version(void);

#define NWD_ERR_ENCRYPTED_UNSUPPORTED (-2)
NWD_API int nwd_decrypted_only(void);

NWD_API int nwd_probe(const char* path, nwd_disc_info* info, uint32_t* banner_rgba,
                      uint32_t banner_capacity_pixels);

NWD_API int nwd_boot(const char* path, void* metal_layer, const char* savestate);
NWD_API void nwd_surface_changed(void* metal_layer);
NWD_API void nwd_stop(void);
NWD_API int nwd_is_running(void);
NWD_API void nwd_pause(int paused);

NWD_API void nwd_set_pad(int port, uint32_t buttons, float main_x, float main_y, float c_x,
                         float c_y, float l, float r);
NWD_API void nwd_release_input(void);

NWD_API int nwd_save_state(const char* path);
NWD_API int nwd_load_state(const char* path);
NWD_API int nwd_screenshot(const char* png_path, int timeout_ms);

NWD_API void nwd_set_option(int option, int value);

typedef struct nwd_prepare_progress
{
  int32_t preparing;
  uint32_t prepared;
  uint32_t total;
} nwd_prepare_progress;
NWD_API void nwd_get_prepare_progress(nwd_prepare_progress* progress);
NWD_API void nwd_skip_prepare(void);

typedef struct nwd_shader_stats
{
  uint64_t stalls;
  double stall_ms_total;
  double stall_ms_max;
} nwd_shader_stats;
NWD_API void nwd_get_shader_stats(nwd_shader_stats* stats);

typedef enum nwd_disc_type : int32_t
{
  NWD_DISC_UNKNOWN = 0,
  NWD_DISC_GAMECUBE = 1,
  NWD_DISC_WII = 2,
  NWD_DISC_WII_WAD = 3,
} nwd_disc_type;

typedef enum nwd_container : int32_t
{
  NWD_CONTAINER_OTHER = 0,
  NWD_CONTAINER_ISO = 1,
  NWD_CONTAINER_WBFS = 2,
  NWD_CONTAINER_RVZ = 3,
  NWD_CONTAINER_WIA = 4,
  NWD_CONTAINER_CISO = 5,
  NWD_CONTAINER_GCZ = 6,
} nwd_container;

typedef struct nwd_disc_info_ex
{
  uint32_t struct_size;
  int32_t disc_type;
  int32_t container;
  int32_t needs_title_key;
  int32_t region;
  int32_t default_language;
  char game_id[16];
  char title[256];
  char maker[64];
  uint64_t file_size;
  uint32_t banner_width;
  uint32_t banner_height;
} nwd_disc_info_ex;

NWD_API int nwd_probe_ex(const char* path, nwd_disc_info_ex* info, uint32_t* banner_rgba,
                         uint32_t banner_capacity_pixels);

typedef enum nwd_wiimote_button : uint32_t
{
  NWD_WM_A = 1u << 0,
  NWD_WM_B = 1u << 1,
  NWD_WM_1 = 1u << 2,
  NWD_WM_2 = 1u << 3,
  NWD_WM_PLUS = 1u << 4,
  NWD_WM_MINUS = 1u << 5,
  NWD_WM_HOME = 1u << 6,
  NWD_WM_UP = 1u << 7,
  NWD_WM_DOWN = 1u << 8,
  NWD_WM_LEFT = 1u << 9,
  NWD_WM_RIGHT = 1u << 10,
} nwd_wiimote_button;

typedef enum nwd_extension : int32_t
{
  NWD_EXT_NONE = 0,
  NWD_EXT_NUNCHUK = 1,
  NWD_EXT_CLASSIC = 2,
} nwd_extension;

typedef enum nwd_nunchuk_button : uint32_t
{
  NWD_NC_C = 1u << 0,
  NWD_NC_Z = 1u << 1,
} nwd_nunchuk_button;

typedef enum nwd_classic_button : uint32_t
{
  NWD_CC_A = 1u << 0,
  NWD_CC_B = 1u << 1,
  NWD_CC_X = 1u << 2,
  NWD_CC_Y = 1u << 3,
  NWD_CC_ZL = 1u << 4,
  NWD_CC_ZR = 1u << 5,
  NWD_CC_PLUS = 1u << 6,
  NWD_CC_MINUS = 1u << 7,
  NWD_CC_HOME = 1u << 8,
  NWD_CC_UP = 1u << 9,
  NWD_CC_DOWN = 1u << 10,
  NWD_CC_LEFT = 1u << 11,
  NWD_CC_RIGHT = 1u << 12,
  NWD_CC_L = 1u << 13,
  NWD_CC_R = 1u << 14,
} nwd_classic_button;

typedef struct nwd_wiimote_state
{
  uint32_t struct_size;
  uint32_t buttons;
  float ir_x, ir_y;
  int32_t ir_offscreen;
  float tilt_pitch;
  float tilt_roll;
  float shake;
  float swing_x, swing_y;
  int32_t extension;
  uint32_t nc_buttons;
  float nc_x, nc_y;
  float nc_shake;
  uint32_t cc_buttons;
  float cc_lx, cc_ly, cc_rx, cc_ry;
  float cc_l, cc_r;
} nwd_wiimote_state;

NWD_API void nwd_set_wiimote(int player, const nwd_wiimote_state* state);
NWD_API void nwd_get_stats(nwd_stats* stats);

typedef int (*nwd_progress_fn)(void* user, float fraction);

#define NWD_CONVERT_OK 0
#define NWD_CONVERT_UNSUPPORTED (-1)
#define NWD_CONVERT_CANCELED (-3)
#define NWD_CONVERT_READ_FAILED (-4)
#define NWD_CONVERT_WRITE_FAILED (-5)

NWD_API int nwd_can_convert_rvz(const char* path);
NWD_API int nwd_convert_rvz(const char* src, const char* dst, int level, uint32_t chunk_size,
                            nwd_progress_fn progress, void* user);
NWD_API int64_t nwd_plain_size(const char* path);
NWD_API int nwd_convert_plain(const char* src, const char* dst, nwd_progress_fn progress, void* user);
NWD_API int nwd_hash_disc(const char* path, uint64_t length, uint8_t sha1[20], uint64_t* hashed,
                          nwd_progress_fn progress, void* user);

#ifdef __cplusplus
}
#endif

#endif
