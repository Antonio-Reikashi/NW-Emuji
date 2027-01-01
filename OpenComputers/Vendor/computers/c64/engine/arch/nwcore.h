// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_C64_CORE_H
#define NW_C64_CORE_H

#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct NWFile {
    char name[64];
    uint8_t *data;
    size_t size;
    size_t capacity;
    size_t limit;
    bool used;
    bool writable;
    bool dirty;
} NWFile;

typedef struct NWBuffer {
    uint8_t *data;
    size_t size;
    size_t capacity;
    bool failed;
} NWBuffer;


void nw_arena_end(void);
size_t nw64_size(const void *p);
void nw_files_close(void);
NWFile *nw_file_find(const char *name);
NWFile *nw_file_make(const char *name, const uint8_t *data, size_t size, bool writable);
void nw_file_drop(NWFile *file);
uint8_t *nw_host_read(const char *path, size_t limit, size_t *size, bool *too_big);
bool nw_host_write(const char *path, const uint8_t *data, size_t size);
void nw_host_free(void *p);
void *nw_host_alloc(size_t size);
jmp_buf *nw_guard_buffer(void);
void nw_guard_leave(void);
const int16_t *nw_sound_peek(void);
bool nw_stopped(void);
void nw_note(const char *format, ...);
extern char nw_message[256];
void nw_say(const char *format, ...);

extern volatile int nw_frame_done;
extern uint64_t nw_frames;
extern int nw_disk_led;
extern int nw_tape_motor;

void nw_sound_frame(void);
size_t nw_sound_take(int16_t *stereo, size_t frames);
size_t nw_sound_ready(void);
void nw_sound_drop(size_t keep);
bool nw_sound_boot(void);

const uint32_t *nw_video_convert(unsigned *width, unsigned *height, unsigned *stride);

void nw_keys_apply(const uint8_t rows[8], bool restore);
void nw_joy_apply(unsigned port, uint32_t mask);
uint32_t nw_joy_get(unsigned port);

unsigned nw_rand_get(void);
void nw_rand_set(unsigned value);

bool nw_state_write(NWBuffer *out);
bool nw_state_read(const uint8_t *data, size_t size);
bool nw_state_check(const uint8_t *data, size_t size);

void nw_buffer_bytes(NWBuffer *b, const void *data, size_t size);
void nw_buffer_u32(NWBuffer *b, uint32_t v);

struct snapshot_s;
struct sound_s;
int nw_sid_write(struct sound_s *sid, struct snapshot_s *s);
int nw_sid_read(struct sound_s *sid, struct snapshot_s *s);

#endif
