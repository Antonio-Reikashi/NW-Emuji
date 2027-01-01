/*
 * Xbox 360 engine, C interface for the host app.
 * Released under the BSD license - see LICENSE in the root for more details.
 *
 * x360c_create, then x360c_run for a title and x360c_stop to end it; another
 * x360c_run may follow in the same process (x360c_can_restart).
 * Every call returns 0 on success and a negative value on failure unless noted;
 * x360c_last_error describes the last failure on the calling thread.
 */

#ifndef X360_CORE_H_
#define X360_CORE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define X360C_API_VERSION 1

#define X360C_E_FAILED (-1)
#define X360C_E_UNSUPPORTED (-100)

const char* x360c_version(void);

#define X360C_TITLE_EXECUTABLE_FOUND 0x1u
#define X360C_TITLE_ENCRYPTED 0x2u
#define X360C_TITLE_COMPRESSED 0x4u

typedef struct x360c_title {
  char name[128];
  uint32_t title_id;
  uint32_t media_id;
  uint32_t disc_number;
  uint32_t disc_count;
  uint32_t flags;
  uint32_t icon_size;
} x360c_title;

int x360c_unencrypted_only(void);

int x360c_probe(const char* path, x360c_title* out, uint8_t* icon,
                uint32_t icon_capacity);

typedef struct x360c_options {
  const char* data_dir;
  const char* cache_dir;
  const char* log_path;
  int32_t language;
  int32_t log_level;
  const char* profile_name;
  int32_t country;
  int32_t preferred_language;
  uint32_t reserved[4];
} x360c_options;

int x360c_create(const x360c_options* options);

int x360c_set_surface(void* metal_layer, uint32_t width, uint32_t height,
                      float scale);

#define X360C_STAGE_LOADING 1
#define X360C_STAGE_RUNNING 2

typedef void (*x360c_progress_fn)(void* ctx, int stage, uint32_t done,
                                  uint32_t total);

int x360c_run(const char* path, x360c_progress_fn progress, void* ctx);
typedef struct x360c_disc_state {
  uint32_t current;
  uint32_t count;
  uint32_t requested;
  uint32_t serial;
} x360c_disc_state;

#define X360C_E_DISC_TITLE (-20)
#define X360C_E_DISC_COUNT (-21)
#define X360C_E_DISC_NUMBER (-22)
#define X360C_E_DISC_FOLDER (-23)
#define X360C_E_DISC_BUSY (-24)
#define X360C_E_DISC_ENCRYPTED (-25)

int x360c_get_disc_state(x360c_disc_state* out);
int x360c_swap_disc(const char* folder);
int x360c_pause(int paused);
int x360c_set_speed(int times);
int x360c_stop(void);
void x360c_destroy(void);
int x360c_can_restart(void);

#define X360C_BUTTON_DPAD_UP 0x0001u
#define X360C_BUTTON_DPAD_DOWN 0x0002u
#define X360C_BUTTON_DPAD_LEFT 0x0004u
#define X360C_BUTTON_DPAD_RIGHT 0x0008u
#define X360C_BUTTON_START 0x0010u
#define X360C_BUTTON_BACK 0x0020u
#define X360C_BUTTON_LEFT_THUMB 0x0040u
#define X360C_BUTTON_RIGHT_THUMB 0x0080u
#define X360C_BUTTON_LEFT_SHOULDER 0x0100u
#define X360C_BUTTON_RIGHT_SHOULDER 0x0200u
#define X360C_BUTTON_GUIDE 0x0400u
#define X360C_BUTTON_A 0x1000u
#define X360C_BUTTON_B 0x2000u
#define X360C_BUTTON_X 0x4000u
#define X360C_BUTTON_Y 0x8000u

void x360c_set_buttons(uint32_t mask);
void x360c_set_sticks(float lx, float ly, float rx, float ry);
void x360c_set_triggers(float left, float right);
void x360c_get_vibration(float* left, float* right);

#define X360C_STATE_IDLE 0
#define X360C_STATE_RUNNING 1
#define X360C_STATE_PAUSED 2
#define X360C_STATE_TITLE_ENDED 3
#define X360C_STATE_STOPPED 4

typedef struct x360c_stats {
  int32_t state;
  float fps;
  float vblank_hz;
  float cpu_cores;
  uint64_t frames;
  uint64_t guest_instructions;
  uint32_t presented_frames;
  uint32_t generated_frames;
  uint32_t shaders_pending;
  uint32_t reserved[4];
} x360c_stats;

int x360c_get_stats(x360c_stats* out);
int x360c_get_preparation(uint32_t* done, uint32_t* total);
int x360c_skip_preparation(void);

typedef void (*x360c_frame_fn)(void* ctx, uint64_t frame_index);
void x360c_set_frame_callback(x360c_frame_fn fn, void* ctx);

int x360c_set_resolution_scale(int scale);
int x360c_set_upscale(int mode);
int x360c_set_frame_gen(int mode);
int x360c_set_frame_hold(int on);
int x360c_set_quick_poll_waits(int on);

int x360c_capture_frame(uint8_t* pixels, uint32_t capacity, uint32_t* width,
                        uint32_t* height);

void x360c_set_muted(int muted);
void x360c_set_thermal_state(int state);

#define X360C_E_NOT_NOW (-30)
#define X360C_E_STATE_BUILD (-31)
#define X360C_E_STATE_TITLE (-32)
#define X360C_E_STATE_FILE (-33)

typedef struct x360c_state_summary {
  uint32_t title_id;
  uint32_t disc_number;
  uint32_t loadable;
  uint32_t format_version;
  uint64_t created_unix;
  uint64_t file_size;
  uint32_t reserved[8];
} x360c_state_summary;

int x360c_set_save_states(int on);
int x360c_save_state(const char* path);
int x360c_load_state(const char* path);
int x360c_state_info(const char* path, x360c_state_summary* out);

const char* x360c_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
