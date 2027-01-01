// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NWOfficialVita NWOfficialVita;
enum { NW_OFFICIAL_ABI_VERSION = 1 };
typedef enum NWOfficialResult {
    NW_OFFICIAL_OK = 0,
    NW_OFFICIAL_INVALID_ARGUMENT = 1,
    NW_OFFICIAL_INVALID_STATE = 2,
    NW_OFFICIAL_STORAGE_ERROR = 3,
    NW_OFFICIAL_CORE_ERROR = 4,
    NW_OFFICIAL_UNSUPPORTED = 5,
    NW_OFFICIAL_CANCELLED = 6,
    NW_OFFICIAL_ENCRYPTED_UNSUPPORTED = 7
} NWOfficialResult;
typedef enum NWOfficialPauseReason {
    NW_OFFICIAL_PAUSE_USER = 1,
    NW_OFFICIAL_PAUSE_MENU = 2,
    NW_OFFICIAL_PAUSE_BACKGROUND = 4,
    NW_OFFICIAL_PAUSE_THERMAL = 8
} NWOfficialPauseReason;

typedef struct NWOfficialCreateInfo {
    uint32_t struct_size;
    uint32_t abi_version;
    const char *storage_root;
    const char *vita_root;
    const char *assets_root;
} NWOfficialCreateInfo;

typedef struct NWOfficialStatus {
    uint32_t struct_size;
    uint32_t abi_version;
    uint8_t initialized;
    uint8_t running;
    uint8_t paused;
    uint8_t main_firmware;
    uint8_t font_firmware;
    uint8_t preinstalled_firmware;
    uint8_t uses_jit;
    uint8_t cpu_execution_available;
} NWOfficialStatus;

typedef struct NWOfficialInput {
    uint32_t struct_size;
    uint32_t buttons;
    uint32_t buttons_extended;
    float left_x, left_y, right_x, right_y;
} NWOfficialInput;

typedef enum NWOfficialRotation {
    NW_OFFICIAL_ROTATION_0 = 0,
    NW_OFFICIAL_ROTATION_90 = 1,
    NW_OFFICIAL_ROTATION_180 = 2,
    NW_OFFICIAL_ROTATION_270 = 3
} NWOfficialRotation;
typedef struct NWOfficialTouchPoint {
    uint32_t id;
    float x, y;
    float pressure;
} NWOfficialTouchPoint;
typedef struct NWOfficialTouchInput {
    uint32_t struct_size;
    NWOfficialRotation rotation;
    uint32_t front_count, rear_count;
    NWOfficialTouchPoint front[8], rear[8];
} NWOfficialTouchInput;
typedef struct NWOfficialMotionInput {
    uint32_t struct_size;
    NWOfficialRotation rotation;
    uint64_t timestamp_us;
    float acceleration_g[3];
    float angular_velocity_radians[3];
    uint32_t available;
} NWOfficialMotionInput;

typedef void (*NWOfficialCaptureCallback)(void *context, const uint8_t *rgba,
    uint32_t width, uint32_t height, size_t row_bytes);

typedef int (*NWOfficialImportProgress)(void *context, float fraction);
typedef struct NWOfficialImportedTitle {
    uint32_t struct_size;
    char title_id[10];
    char content_id[49];
    char title[256];
    char version[32];
    uint8_t committed;
} NWOfficialImportedTitle;
typedef void (*NWOfficialImportCompletion)(void *context, NWOfficialResult,
    const NWOfficialImportedTitle *, const char *error);
typedef struct NWOfficialRuntimeMetrics {
    uint32_t struct_size;
    uint32_t abi_version;
    uint64_t guest_frame_submissions;
    uint64_t host_presents;
    uint64_t completed_gpu_batches;
    uint64_t guest_vblank_ticks;
    uint64_t cpu_completed_instructions;
    uint64_t cpu_completed_blocks;
    uint64_t cpu_backend_elapsed_ns;
    uint64_t sample_interval_ns;
    uint64_t active_elapsed_ns;
    double guest_submission_fps;
    double host_present_fps;
    double cpu_backend_cores;
    double system_speed_percent;
    uint8_t renderer_thread_alive;
    uint8_t cpu_counters_available;
    uint8_t system_speed_available;
    uint8_t paused;
} NWOfficialRuntimeMetrics;
typedef struct NWOfficialFrameTimes {
    uint32_t struct_size;
    uint64_t frames;
    uint64_t scenes;
    uint64_t render_passes;
    uint64_t pass_splits;
    uint64_t command_buffers;
    uint64_t command_buffer_us;
    uint64_t frame_slot_wait_us;
    uint64_t frame_slot_wait_max_us;
    uint64_t gpu_sync_waits;
    uint64_t gpu_sync_wait_us;
    uint64_t guest_gpu_wait_us;
    uint64_t drawable_wait_us;
} NWOfficialFrameTimes;
typedef struct NWOfficialPacing {
    uint32_t struct_size;
    uint32_t display_locked;
    uint64_t shown;
    uint64_t even;
    uint64_t uneven;
    uint64_t late;
    uint64_t holds[8];
    uint64_t guest_frames;
    uint64_t guest_on_time;
    uint64_t guest_vblanks;
} NWOfficialPacing;
typedef enum NWOfficialSessionEventType {
    NW_OFFICIAL_SESSION_NO_EVENT = 0,
    NW_OFFICIAL_SESSION_STOP_REQUESTED = 1,
    NW_OFFICIAL_SESSION_PROCESS_EXIT = 2,
    NW_OFFICIAL_SESSION_RELAUNCH_REQUIRED = 3,
    NW_OFFICIAL_SESSION_RENDERER_STOPPED = 4
} NWOfficialSessionEventType;
typedef struct NWOfficialSessionEvent {
    uint32_t struct_size;
    NWOfficialSessionEventType type;
    int32_t exit_code;
    char title_id[10];
} NWOfficialSessionEvent;

NWOfficialResult NWOfficialVitaCreate(const NWOfficialCreateInfo *, NWOfficialVita **,
    char *error, size_t error_capacity);
NWOfficialResult NWOfficialVitaDestroy(NWOfficialVita *);
NWOfficialResult NWOfficialVitaGetStatus(NWOfficialVita *, NWOfficialStatus *);
int NWOfficialVitaFirmwareHLEAvailable(void);
NWOfficialResult NWOfficialVitaStart(NWOfficialVita *, const char *installed_title_id);
NWOfficialResult NWOfficialVitaSetPause(NWOfficialVita *, NWOfficialPauseReason, int enabled);
NWOfficialResult NWOfficialVitaSetSpeed(NWOfficialVita *, uint32_t times);
NWOfficialResult NWOfficialVitaSetInputIntercepted(NWOfficialVita *, int intercepted);
NWOfficialResult NWOfficialVitaSubmitInput(NWOfficialVita *, const NWOfficialInput *);
NWOfficialResult NWOfficialVitaSubmitTouch(NWOfficialVita *, const NWOfficialTouchInput *);
NWOfficialResult NWOfficialVitaSubmitMotion(NWOfficialVita *, const NWOfficialMotionInput *);
int NWOfficialVitaIsImporting(NWOfficialVita *);
NWOfficialResult NWOfficialVitaPollSession(NWOfficialVita *, NWOfficialSessionEvent *);
NWOfficialResult NWOfficialVitaGetRuntimeMetrics(NWOfficialVita *, NWOfficialRuntimeMetrics *);
NWOfficialResult NWOfficialVitaGetFrameTimes(NWOfficialVita *, NWOfficialFrameTimes *);
NWOfficialResult NWOfficialVitaGetPacing(NWOfficialVita *, NWOfficialPacing *);
NWOfficialResult NWOfficialVitaStop(NWOfficialVita *);
NWOfficialResult NWOfficialVitaRelaunch(NWOfficialVita *);
NWOfficialResult NWOfficialVitaRequestCapture(NWOfficialVita *, NWOfficialCaptureCallback, void *context);
size_t NWOfficialVitaCopyLastError(NWOfficialVita *, char *error, size_t error_capacity);
NWOfficialResult NWOfficialVitaSaveState(NWOfficialVita *, const char *path);
NWOfficialResult NWOfficialVitaLoadState(NWOfficialVita *, const char *path);
const char *NWOfficialVitaStateRevision(void);
const char *NWOfficialVitaUpstreamCommit(void);
int NWOfficialVitaDecryptedOnly(void);

#ifdef __cplusplus
}
#endif
