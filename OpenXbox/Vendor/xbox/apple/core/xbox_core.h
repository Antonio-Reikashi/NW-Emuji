// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef XBOX_CORE_H_
#define XBOX_CORE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XBOXC_API_VERSION 1

#define XBOXC_E_FAILED (-1)
#define XBOXC_E_NOT_NOW (-30)
#define XBOXC_E_STATE_TITLE (-32)
#define XBOXC_E_STATE_FILE (-33)
#define XBOXC_E_UNSUPPORTED (-100)

const char* xboxc_version(void);

typedef struct xboxc_title {
  char name[128];
  uint32_t title_id;
  uint32_t disc_number;
  uint32_t region;
  uint32_t compressed;
  uint64_t image_bytes;
  uint32_t reserved[8];
} xboxc_title;

int xboxc_probe(const char* path, xboxc_title* out);

typedef struct xboxc_options {
  const char* data_dir;
  const char* cache_dir;
  const char* log_path;
  int32_t language;
  int32_t region;
  int32_t widescreen;
  int32_t high_definition;
  int32_t resolution_scale;
  int32_t accurate_audio;
  int32_t silent;
  uint32_t reserved[8];
} xboxc_options;

int xboxc_create(const xboxc_options* options);
int xboxc_set_surface(void* metal_layer, uint32_t width, uint32_t height);

int xboxc_run(const char* path);
int xboxc_pause(int paused);
int xboxc_stop(void);
void xboxc_destroy(void);

#define XBOXC_BUTTON_DPAD_UP 0x0001u
#define XBOXC_BUTTON_DPAD_DOWN 0x0002u
#define XBOXC_BUTTON_DPAD_LEFT 0x0004u
#define XBOXC_BUTTON_DPAD_RIGHT 0x0008u
#define XBOXC_BUTTON_START 0x0010u
#define XBOXC_BUTTON_BACK 0x0020u
#define XBOXC_BUTTON_LEFT_THUMB 0x0040u
#define XBOXC_BUTTON_RIGHT_THUMB 0x0080u
#define XBOXC_BUTTON_WHITE 0x0100u
#define XBOXC_BUTTON_BLACK 0x0200u
#define XBOXC_BUTTON_A 0x1000u
#define XBOXC_BUTTON_B 0x2000u
#define XBOXC_BUTTON_X 0x4000u
#define XBOXC_BUTTON_Y 0x8000u

void xboxc_set_buttons(uint32_t mask);
void xboxc_set_sticks(float lx, float ly, float rx, float ry);
void xboxc_set_triggers(float left, float right);
void xboxc_get_vibration(float* left, float* right);

#define XBOXC_STATE_IDLE 0
#define XBOXC_STATE_STARTING 1
#define XBOXC_STATE_RUNNING 2
#define XBOXC_STATE_PAUSED 3
#define XBOXC_STATE_ENDED 4

typedef struct xboxc_stats {
  int32_t state;
  float fps;
  uint64_t frames;
  uint32_t presented_frames;
  uint32_t generated_frames;
  uint32_t shaders_pending;
  uint32_t width;
  uint32_t height;
  float aspect;
  uint32_t reserved[7];
} xboxc_stats;

int xboxc_get_stats(xboxc_stats* out);
int xboxc_get_preparation(uint32_t* done, uint32_t* total);
int xboxc_skip_preparation(void);

typedef void (*xboxc_frame_fn)(void* ctx, uint64_t frame_index);
void xboxc_set_frame_callback(xboxc_frame_fn fn, void* ctx);

int xboxc_set_upscale(int mode);
int xboxc_set_frame_gen(int mode);

int xboxc_capture_frame(uint8_t* pixels, uint32_t capacity, uint32_t* width,
                        uint32_t* height);
void xboxc_set_muted(int muted);

typedef struct xboxc_state_summary {
  uint32_t title_id;
  uint32_t loadable;
  uint64_t created_unix;
  uint64_t file_size;
  uint32_t reserved[8];
} xboxc_state_summary;

int xboxc_save_state(const char* path);
int xboxc_load_state(const char* path);
int xboxc_state_info(const char* path, xboxc_state_summary* out);

const char* xboxc_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
