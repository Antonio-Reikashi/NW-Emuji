// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include <sys/types.h>

#include "archdep.h"
#include "archdep_access.h"
#include "archdep_current_dir.h"
#include "archdep_dir.h"
#include "archdep_exit.h"
#include "archdep_expand_path.h"
#include "archdep_file_exists.h"
#include "archdep_file_size.h"
#include "archdep_fseeko.h"
#include "archdep_ftello.h"
#include "archdep_mkstemp_fd.h"
#include "archdep_remove.h"
#include "archdep_rename.h"
#include "archdep_stat.h"
#include "archdep_tick.h"
#include "lib.h"
#include "log.h"
#include "sysfile.h"
#include "uiapi.h"
#include "video.h"
#include "video-sound.h"
#include "videoarch.h"
#include "palette.h"
#include "video-render.h"
#include "viewport.h"
#include "vsync.h"
#include "vsyncapi.h"
#include "zfile.h"

#include "nwcore.h"

volatile int nw_frame_done;
uint64_t nw_frames;

FILE *zfile_fopen(const char *name, const char *mode) { return fopen(name, mode); }
int zfile_fclose(FILE *stream) { return fclose(stream); }
int zfile_close_action(const char *filename, zfile_action_t action, const char *request) { return 0; }
void zfile_shutdown(void) {}

int archdep_access(const char *path, int mode)
{
    NWFile *f = nw_file_find(path);
    if (!f || ((mode & ARCHDEP_ACCESS_W_OK) && !f->writable)) {
        return -1;
    }
    return 0;
}

bool archdep_file_exists(const char *path) { return nw_file_find(path) != NULL; }

int archdep_stat(const char *path, size_t *len, unsigned int *isdir)
{
    NWFile *f = nw_file_find(path);
    if (isdir) {
        *isdir = 0;
    }
    if (len) {
        *len = f ? f->size : 0;
    }
    return f ? 0 : -1;
}

off_t archdep_file_size(FILE *stream)
{
    off_t end;
    off_t at = ftello(stream);
    if (at < 0 || fseeko(stream, 0, SEEK_END) != 0) {
        return -1;
    }
    end = ftello(stream);
    fseeko(stream, at, SEEK_SET);
    return end;
}

int archdep_fseeko(FILE *stream, off_t offset, int whence) { return fseeko(stream, offset, whence); }
off_t archdep_ftello(FILE *stream) { return ftello(stream); }

int archdep_expand_path(char **out, const char *name)
{
    *out = lib_strdup(name);
    return 0;
}

static NWFile *support(const char *name)
{
    char path[64];
    if (!name) {
        return NULL;
    }
    if (!strncmp(name, "kernal", 6)) {
        name = "kernal";
    } else if (!strncmp(name, "basic", 5)) {
        name = "basic";
    } else if (!strncmp(name, "chargen", 7)) {
        name = "chargen";
    } else if (!strncmp(name, "dos1541", 7)) {
        name = "dos1541";
    } else if (!strncmp(name, "dos1571", 7)) {
        name = "dos1571";
    } else if (!strncmp(name, "dos1581", 7)) {
        name = "dos1581";
    } else {
        return NULL;
    }
    snprintf(path, sizeof path, "/rom/%s", name);
    return nw_file_find(path);
}

int sysfile_load(const char *name, const char *subpath, uint8_t *dest, int minsize, int maxsize)
{
    NWFile *f = support(name);
    size_t low = (size_t)(minsize < 0 ? -minsize : minsize);
    size_t n;
    if (!f || f->size < low || f->size > (size_t)maxsize) {
        return -1;
    }
    n = f->size;
    if (minsize >= 0 && n < (size_t)maxsize) {
        dest += (size_t)maxsize - n;
    }
    memcpy(dest, f->data, n);
    return (int)n;
}

int sysfile_locate(const char *name, const char *subpath, char **path)
{
    NWFile *f = support(name);
    if (path) {
        *path = f ? lib_strdup(f->name) : NULL;
    }
    return f ? 0 : -1;
}

FILE *sysfile_open(const char *name, const char *subpath, char **path, const char *mode)
{
    NWFile *f = support(name);
    if (path) {
        *path = f ? lib_strdup(f->name) : NULL;
    }
    return f ? fopen(f->name, "rb") : NULL;
}

int sysfile_init(const char *emu_id) { return 0; }
void sysfile_shutdown(void) {}
int sysfile_resources_init(void) { return 0; }
void sysfile_resources_shutdown(void) {}

void archdep_vice_exit(int code) { nw64_stop(); }

static double refresh = 50.0;
static void (*frame_hook)(void);

typedef struct Later {
    vsync_callback_func_t call;
    void *param;
} Later;

static Later later[32];
static unsigned later_count;

void vsync_on_vsync_do(vsync_callback_func_t call, void *param)
{
    if (later_count < 32) {
        later[later_count].call = call;
        later[later_count++].param = param;
    }
}

static void run_later(void)
{
    unsigned n = later_count;
    later_count = 0;
    for (unsigned i = 0; i < n; i++) {
        later[i].call(later[i].param);
    }
}

void vsync_do_vsync(struct video_canvas_s *c)
{
    nw_frames++;
    nw_frame_done = 1;
    if (frame_hook) {
        frame_hook();
    }
    run_later();
}

void vsync_do_end_of_line(void) {}
bool vsync_should_skip_frame(struct video_canvas_s *canvas) { return true; }
void vsync_init(void (*hook)(void)) { frame_hook = hook; }
void vsync_shutdown(void) {}
void vsync_suspend_speed_eval(void) {}
void vsync_reset_hook(void) { run_later(); }
int vsync_resources_init(void) { return 0; }
void vsync_set_machine_parameter(double rate, long cycles) { refresh = rate; }
double vsync_get_refresh_frequency(void) { return refresh; }
void vsync_set_warp_mode(int val) {}
int vsync_get_warp_mode(void) { return 0; }

tick_t tick_now(void) { return (tick_t)(nw_frames * 20000); }
tick_t tick_now_after(tick_t previous) { return tick_now(); }
tick_t tick_now_delta(tick_t previous) { return tick_now() - previous; }
tick_t tick_per_second(void) { return 1000000; }

static video_canvas_t *screen;
static uint32_t colours[256];
static uint32_t shown[520 * 320];

void video_arch_canvas_init(struct video_canvas_s *canvas)
{
    canvas->videoconfig->rendermode = 0;
}

video_canvas_t *video_canvas_create(video_canvas_t *canvas, unsigned int *width, unsigned int *height, int mapped)
{
    canvas->created = 1;
    screen = canvas;
    if (canvas->palette) {
        video_canvas_set_palette(canvas, canvas->palette);
    }
    return canvas;
}

void video_canvas_refresh(struct video_canvas_s *canvas, unsigned int xs, unsigned int ys, unsigned int xi, unsigned int yi, unsigned int w, unsigned int h) {}
void video_canvas_resize(struct video_canvas_s *canvas, char resize_canvas) {}
char video_canvas_can_resize(struct video_canvas_s *canvas) { return 0; }
int video_arch_resources_init(void) { return 0; }
void video_arch_resources_shutdown(void) {}
void video_shutdown(void) {}
void video_render_initconfig(video_render_config_t *config) {}
void video_sound_init(void) {}

void video_canvas_destroy(struct video_canvas_s *canvas)
{
    screen = NULL;
}

int video_canvas_set_palette(struct video_canvas_s *canvas, struct palette_s *palette)
{
    canvas->palette = palette;
    if (palette) {
        for (unsigned i = 0; i < palette->num_entries && i < 256; i++) {
            const palette_entry_t *e = &palette->entries[i];
            colours[i] = 0xff000000u | (uint32_t)e->blue << 16 | (uint32_t)e->green << 8 | e->red;
        }
    }
    return 0;
}

const uint32_t *nw_video_convert(unsigned *width, unsigned *height, unsigned *stride)
{
    unsigned w = 0;
    unsigned h = 0;
    if (screen && screen->draw_buffer->draw_buffer) {
        draw_buffer_t *d = screen->draw_buffer;
        geometry_t *g = screen->geometry;
        viewport_t *v = screen->viewport;
        w = g->screen_size.width;
        h = g->last_displayed_line - g->first_displayed_line + 1;
        if (w > 520) {
            w = 520;
        }
        if (h > 320) {
            h = 320;
        }
        (void)v;
        for (unsigned y = 0; y < h; y++) {
            const uint8_t *in = d->draw_buffer + (size_t)(y + g->first_displayed_line) * d->draw_buffer_width
                + g->extra_offscreen_border_left;
            uint32_t *out = shown + (size_t)y * w;
            for (unsigned x = 0; x < w; x++) {
                out[x] = colours[in[x]];
            }
        }
    }
    *width = w;
    *height = h;
    *stride = w;
    return shown;
}

void video_render_main(struct video_render_config_s *config, uint8_t *src, uint8_t *trg, int width, int height,
                       int xs, int ys, int xt, int yt, int pitchs, int pitcht, viewport_t *viewport) {}

ui_jam_action_t ui_jam_dialog(const char *format, ...) { return 0; }
void ui_error(const char *format, ...) {}
void ui_message(const char *format, ...) {}
const char *get_system_path(void) { return ""; }
int monitor_resources_init(void) { return 0; }
int ui_resources_init(void) { return 0; }
