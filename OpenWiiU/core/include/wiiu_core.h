/*
 * Wii U engine, C interface for the host app.
 * SPDX-License-Identifier: MPL-2.0
 *
 * wiiuc_create, then wiiuc_run for a title and wiiuc_stop to end it.
 * Every call returns 0 on success and a negative value on failure unless noted;
 * wiiuc_last_error describes the last failure on the calling thread.
 *
 * The engine runs only titles stored unencrypted: WUA archives, extracted title
 * folders (code, content, meta) and homebrew (RPX, WUHB). It holds no console
 * keys and has no decryption code.
 */

#ifndef WIIU_CORE_H_
#define WIIU_CORE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIIUC_API_VERSION 1

#define WIIUC_E_FAILED (-1)
#define WIIUC_E_NOT_FOUND (-2)
#define WIIUC_E_ENCRYPTED (-3)
#define WIIUC_E_FORMAT (-4)
#define WIIUC_E_STATE (-5)
#define WIIUC_E_NOT_NOW (-30)
#define WIIUC_E_STATE_BUILD (-31)
#define WIIUC_E_STATE_TITLE (-32)
#define WIIUC_E_STATE_FILE (-33)
#define WIIUC_E_UNSUPPORTED (-100)

const char* wiiuc_version(void);

int wiiuc_unencrypted_only(void);

#define WIIUC_FORMAT_NONE 0
#define WIIUC_FORMAT_WUA 1
#define WIIUC_FORMAT_FOLDER 2
#define WIIUC_FORMAT_RPX 3
#define WIIUC_FORMAT_WUHB 4
#define WIIUC_FORMAT_ENCRYPTED 5

#define WIIUC_TITLE_RUNNABLE 0x1u
#define WIIUC_TITLE_HOMEBREW 0x2u
#define WIIUC_TITLE_HAS_UPDATE 0x4u
#define WIIUC_TITLE_HAS_DLC 0x8u

typedef struct wiiuc_title {
  char name[128];
  uint64_t title_id;
  uint32_t version;
  uint32_t format;
  uint32_t flags;
  uint32_t region;
  uint32_t icon_size;
  uint32_t reserved[5];
} wiiuc_title;

int wiiuc_probe(const char* path, wiiuc_title* out, uint8_t* icon,
                uint32_t icon_capacity);

typedef struct wiiuc_options {
  const char* data_dir;
  const char* cache_dir;
  const char* log_path;
  int32_t language;
  int32_t log_level;
  const char* account_name;
  int32_t region;
  uint32_t reserved[5];
} wiiuc_options;

int wiiuc_create(const wiiuc_options* options);

#define WIIUC_SCREEN_TV 0
#define WIIUC_SCREEN_GAMEPAD 1

int wiiuc_set_surface(int screen, void* metal_layer, uint32_t width,
                      uint32_t height, float scale);

#define WIIUC_STAGE_LOADING 1
#define WIIUC_STAGE_SHADERS 2
#define WIIUC_STAGE_PIPELINES 3
#define WIIUC_STAGE_RUNNING 4

typedef void (*wiiuc_progress_fn)(void* ctx, int stage, uint32_t done,
                                  uint32_t total);

int wiiuc_run(const char* path, wiiuc_progress_fn progress, void* ctx);
void wiiuc_skip_preparation(void);
int wiiuc_pause(int paused);
int wiiuc_set_speed(int times);
int wiiuc_stop(void);
void wiiuc_destroy(void);
int wiiuc_can_restart(void);

#define WIIUC_BUTTON_SYNC 0x00000001u
#define WIIUC_BUTTON_HOME 0x00000002u
#define WIIUC_BUTTON_MINUS 0x00000004u
#define WIIUC_BUTTON_PLUS 0x00000008u
#define WIIUC_BUTTON_R 0x00000010u
#define WIIUC_BUTTON_L 0x00000020u
#define WIIUC_BUTTON_ZR 0x00000040u
#define WIIUC_BUTTON_ZL 0x00000080u
#define WIIUC_BUTTON_DOWN 0x00000100u
#define WIIUC_BUTTON_UP 0x00000200u
#define WIIUC_BUTTON_RIGHT 0x00000400u
#define WIIUC_BUTTON_LEFT 0x00000800u
#define WIIUC_BUTTON_Y 0x00001000u
#define WIIUC_BUTTON_X 0x00002000u
#define WIIUC_BUTTON_B 0x00004000u
#define WIIUC_BUTTON_A 0x00008000u
#define WIIUC_BUTTON_TV 0x00010000u
#define WIIUC_BUTTON_STICK_R 0x00020000u
#define WIIUC_BUTTON_STICK_L 0x00040000u
#define WIIUC_BUTTON_MASK 0x0007FFFFu

void wiiuc_set_buttons(uint32_t mask);
void wiiuc_set_sticks(float lx, float ly, float rx, float ry);
void wiiuc_set_touch(int down, float x, float y);
void wiiuc_set_motion(const float* accel, const float* gyro);
float wiiuc_get_vibration(void);

#define WIIUC_STATE_IDLE 0
#define WIIUC_STATE_RUNNING 1
#define WIIUC_STATE_PAUSED 2
#define WIIUC_STATE_TITLE_ENDED 3
#define WIIUC_STATE_STOPPED 4
#define WIIUC_STATE_PREPARING 5

typedef struct wiiuc_stats {
  int32_t state;
  float fps;
  float cpu_cores;
  uint64_t frames;
  uint32_t shaders_done;
  uint32_t shaders_total;
  uint32_t shaders_pending;
  uint32_t reserved[5];
} wiiuc_stats;

int wiiuc_get_stats(wiiuc_stats* out);

typedef void (*wiiuc_frame_fn)(void* ctx, uint64_t frame_index);
void wiiuc_set_frame_callback(wiiuc_frame_fn fn, void* ctx);

int wiiuc_capture_frame(int screen, uint8_t* pixels, uint32_t capacity,
                        uint32_t* width, uint32_t* height);

int wiiuc_set_scaling(int mode);
int wiiuc_set_filter(int mode);
int wiiuc_set_async_shaders(int mode);
int wiiuc_set_volume(int volume);

void wiiuc_set_muted(int muted);
void wiiuc_set_thermal_state(int state);

int wiiuc_set_option(const char* name, int32_t value);

#define WIIUC_TEXT_NORMAL 0
#define WIIUC_TEXT_NUMBER 1
#define WIIUC_TEXT_PASSWORD 2

typedef struct wiiuc_text_request {
  const char* initial;
  const char* hint;
  uint32_t max_length;
  int32_t type;
  int32_t language;
  int32_t region;
  uint32_t reserved[4];
} wiiuc_text_request;

typedef void (*wiiuc_text_fn)(void* ctx, const wiiuc_text_request* request);
void wiiuc_set_text_input(wiiuc_text_fn fn, void* ctx);
int wiiuc_submit_text(const char* text);

typedef struct wiiuc_audio_stats {
  uint64_t frames_played;
  uint64_t frames_missing;
  uint64_t frames_produced;
  uint64_t gaps;
  uint64_t blocks_dropped;
  uint64_t late_slots;
  uint64_t slot_resets;
  float level_min_ms;
  float level_avg_ms;
  float target_ms;
  float update_gap_max_ms;
  uint32_t max_pull;
  uint32_t output_rate;
  uint32_t reserved[6];
} wiiuc_audio_stats;

int wiiuc_get_audio_stats(wiiuc_audio_stats* out);

typedef struct wiiuc_state_summary {
  uint64_t title_id;
  uint32_t title_version;
  uint32_t format;
  uint64_t created_unix;
  uint64_t file_size;
  int32_t loadable;
  int32_t reason;
  uint32_t reserved[6];
} wiiuc_state_summary;

int wiiuc_save_state(const char* path);
int wiiuc_load_state(const char* path);
int wiiuc_state_info(const char* path, wiiuc_state_summary* out);

const char* wiiuc_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
