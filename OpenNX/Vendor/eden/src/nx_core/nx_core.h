// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NX_CORE_H
#define NX_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NXC_OK = 0,
    NXC_E_ARGUMENT = -1,
    NXC_E_STATE = -2,
    NXC_E_CONTAINER = -3,
    NXC_E_LOAD = -4,
    NXC_E_GPU = -5,
    NXC_E_NO_CPU = -6,
    NXC_E_UNSUPPORTED = -7,
    NXC_E_STOPPED = -8,
    NXC_E_SPACE = -9,
    NXC_E_STATE_BUSY = -10,
    NXC_E_STATE_VIDEO = -11,
    NXC_E_STATE_APPLET = -12,
    NXC_E_STATE_NETWORK = -13,
    NXC_E_STATE_WRONG_GAME = -14,
    NXC_E_STATE_VERSION = -15,
    NXC_E_STATE_DAMAGED = -16,
    NXC_E_STATE_GAME_SAVING = -17,
    NXC_E_STATE_SAVE_DATA = -18,
    NXC_E_STATE_STORAGE = -19,
    NXC_E_STATE_NO_SPACE = -20,
    NXC_E_STATE_GAME_VERSION = -21,
    NXC_E_STATE_MEMORY = -22,
    NXC_E_GPU_LOST = -23,
    NXC_E_PROGRAM = -24,
};

enum {
    NXC_BTN_A = 1u << 0,
    NXC_BTN_B = 1u << 1,
    NXC_BTN_X = 1u << 2,
    NXC_BTN_Y = 1u << 3,
    NXC_BTN_LSTICK = 1u << 4,
    NXC_BTN_RSTICK = 1u << 5,
    NXC_BTN_L = 1u << 6,
    NXC_BTN_R = 1u << 7,
    NXC_BTN_ZL = 1u << 8,
    NXC_BTN_ZR = 1u << 9,
    NXC_BTN_PLUS = 1u << 10,
    NXC_BTN_MINUS = 1u << 11,
    NXC_BTN_LEFT = 1u << 12,
    NXC_BTN_UP = 1u << 13,
    NXC_BTN_RIGHT = 1u << 14,
    NXC_BTN_DOWN = 1u << 15,
    NXC_BTN_HOME = 1u << 18,
    NXC_BTN_CAPTURE = 1u << 19,
};

enum {
    NXC_STAGE_OPEN = 0,
    NXC_STAGE_LOAD = 1,
    NXC_STAGE_SHADERS_PREPARE = 2,
    NXC_STAGE_SHADERS_BUILD = 3,
    NXC_STAGE_RUNNING = 4,
    NXC_STAGE_FILES = 5,
};

typedef struct nxc_title {
    uint64_t program_id;
    uint32_t version;
    uint32_t package_count;
    uint64_t file_count;
    uint64_t content_bytes;
    char title[512];
    char display_version[64];
    uint32_t icon_size;
    char error[256];
} nxc_title;

typedef struct nxc_stats {
    double fps;
    double speed;
    double frame_ms;
    uint64_t resident_bytes;
} nxc_stats;

typedef struct nxc_options {
    const char* user_dir;
    const char* cache_dir;
    const char* vulkan_path;
    float resolution_scale;
    int docked;
    int async_shaders;
    int language;
    int gpu_accuracy;
    int audio_stretch;
} nxc_options;

typedef void (*nxc_progress_fn)(void* ctx, int stage, uint32_t done, uint32_t total);

int nxc_probe(const char* path, nxc_title* out, uint8_t* icon, uint32_t icon_capacity);

int nxc_verify(const char* path, nxc_progress_fn progress, void* ctx, const volatile int* cancel);

enum {
    NXC_PACK_OK = 0,
    NXC_PACK_CANCELED = -1,
    NXC_PACK_NO_SPACE = -2,
    NXC_PACK_WRITE_FAILED = -3,
    NXC_PACK_READ_FAILED = -4,
    NXC_PACK_UNSUPPORTED = -5,
    NXC_PACK_VERIFY_FAILED = -6,
    NXC_PACK_NO_MEMORY = -7,
};

typedef struct nxc_pack_result {
    uint64_t input_bytes;
    uint64_t output_bytes;
    uint8_t digest[32];
    uint32_t blocks;
} nxc_pack_result;

typedef int (*nxc_pack_progress_fn)(void* ctx, uint64_t done, uint64_t total);

int nxc_compress(const char* source, const char* destination, int level, int threads,
                 nxc_pack_progress_fn progress, void* ctx, nxc_pack_result* result);

int nxc_compress_verify(const char* path, const nxc_pack_result* expected,
                        nxc_pack_progress_fn progress, void* ctx);

int nxc_compress_estimate(const char* source, uint64_t* estimated_bytes);

int nxc_create(const nxc_options* options);

int nxc_set_surface(void* metal_layer, uint32_t width, uint32_t height, float scale);

int nxc_run(const char* path, nxc_progress_fn progress, void* ctx);

int nxc_pause(int paused);
int nxc_skip_preparation(void);
int nxc_stop(void);
void nxc_destroy(void);

void nxc_set_buttons(uint32_t mask);
void nxc_set_sticks(float lx, float ly, float rx, float ry);
void nxc_touch(int id, int down, float x, float y);

int nxc_get_stats(nxc_stats* out);
int nxc_get_shaders_pending(void);

int nxc_set_frame_gen(int mode);

int nxc_set_direct_presentation(int enabled);

int nxc_set_docked(int docked);
int nxc_set_async_shaders(int enabled);
int nxc_set_gpu_accuracy(int level);
int nxc_set_audio_stretch(int enabled);
int nxc_set_rest_in_waits(int enabled);
int nxc_set_fused_pairs(int enabled);
int nxc_set_paced_waits(int enabled);
int nxc_set_timed_wait_stores(int enabled);
int nxc_set_wait_turns_chained(int enabled);
int nxc_set_wait_snapshots_exact(int enabled);
int nxc_set_watched_reads_direct(int enabled);
int nxc_set_versioned_uploads(int enabled);
int nxc_set_deferred_download_flushes(int enabled);
int nxc_set_short_sleeps(int enabled);
int nxc_set_native_copy_loops(int enabled);
int nxc_set_native_float_loops(int enabled);
int nxc_set_block_samples(int enabled);
int nxc_set_split_depth_passes(int enabled);
enum {
    NXC_GPU_FRESH_MEMORY = 0,
    NXC_GPU_DEPTH_PARTS = 1,
    NXC_GPU_COMPUTE_CONSTANTS = 2,
    NXC_GPU_EARLY_UPLOADS = 3,
    NXC_GPU_FILLS_WAIT = 4,
};
int nxc_set_gpu_shortcut(int which, int enabled);
int nxc_set_driver_report(int enabled);

enum {
    NXC_FILTER_SMOOTH = 0,
    NXC_FILTER_SHARP = 1,
    NXC_FILTER_SHARPEST = 2,
};
int nxc_set_present_filter(int filter);

int nxc_set_resolution_scale(float scale);

void nxc_trim_memory(void);

void nxc_set_thermal_state(int state);

typedef struct nxc_text_request {
    const char* header;
    const char* sub;
    const char* guide;
    const char* initial;
    const char* ok;
    uint32_t max_length;
    uint32_t min_length;
    int password;
    int cancel_allowed;
    int is_inline;
    int refused;
} nxc_text_request;

typedef void (*nxc_text_fn)(void* ctx, const nxc_text_request* request);

void nxc_set_text_input(nxc_text_fn handler, void* ctx);

int nxc_submit_text(const char* text);

int nxc_capture_frame(uint8_t* pixels, uint32_t capacity, uint32_t* width, uint32_t* height);

int nxc_save_state(const char* path);
typedef struct nxc_state_info {
    int64_t created_at;
    uint32_t changed_saves;
    int32_t other_language;
    int32_t other_dock_mode;
} nxc_state_info;
int nxc_check_state(const char* path, nxc_state_info* info);
int nxc_check_state_version(const char* path);
typedef struct nxc_state_report {
    int32_t saving;
    int32_t result;
    uint32_t stopped_ms;
    uint32_t total_ms;
    uint64_t file_bytes;
    uint64_t footprint_before;
    uint64_t footprint_peak;
    uint64_t footprint_after;
} nxc_state_report;
int nxc_get_state_report(nxc_state_report* out);
int nxc_load_state(const char* path);
void nxc_set_muted(int muted);
int nxc_state_load_failed(void);
void nxc_note(const char* text);

int nxc_unencrypted_only(void);
int nxc_set_sd_directory(const char* path);

const char* nxc_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
