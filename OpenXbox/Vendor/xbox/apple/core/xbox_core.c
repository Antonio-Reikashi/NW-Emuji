// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "xbox_core.h"
#include "engine.h"

#include "native/core/core.h"
#include "native/dev/dev.h"
#include "native/dev/usb.h"
#include "native/hle/hle_native.h"
#include "native/state/save.h"
#include "hw/xbox/hle/base.h"
#include "hw/xbox/hle/hle.h"
#include "hw/xbox/hle/vk/back.h"
#include "hw/xbox/hle/vk/back_int.h"
#include "hw/xbox/hle/vk/display.h"
#include "hw/xbox/hle/vk/pipeasync.h"

#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define API __attribute__((visibility("default")))
#define FRAME_NS 16683350ull

extern FILE *nc_log_file;
extern void (*nc_cpu_failed)(const char *why);
extern void (*hle_disp_shown)(uint32_t swap_id);
void *hle_disp_metal(VkImage img);
#ifdef XBOXC_STATIC_VULKAN
PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);
#endif

enum { TURN_RUN, TURN_LOAD, TURN_STOP };

static struct {
    pthread_mutex_t api, mu;
    pthread_mutex_t life;
    bool alive;
    pthread_cond_t cv;
    bool created, active;
    char hdd[PATH_MAX], cache[PATH_MAX], disc[PATH_MAX], state_path[PATH_MAX], error[512];
    xboxc_options opt;
    NcCore core;
    pthread_t keeper;
    int turn, state;
    unsigned boots;
    bool paused, load_failed;
    atomic_uint_fast64_t frames;
    atomic_uint ring_at;
    _Atomic uint64_t ring[128];
    xboxc_frame_fn frame_fn;
    void *frame_ctx;
    uint32_t buttons;
    float lx, ly, rx, ry, lt, rt;
} g = {.api = PTHREAD_MUTEX_INITIALIZER, .mu = PTHREAD_MUTEX_INITIALIZER, .life = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};

static uint64_t now_ns(void)
{
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}

static void say(const char *why)
{
    pthread_mutex_lock(&g.mu);
    snprintf(g.error, sizeof(g.error), "%s", why ? why : "");
    pthread_mutex_unlock(&g.mu);
}

static void state_set(int state)
{
    pthread_mutex_lock(&g.mu);
    g.state = state;
    pthread_cond_broadcast(&g.cv);
    pthread_mutex_unlock(&g.mu);
}

static int state_get(void)
{
    pthread_mutex_lock(&g.mu);
    const int s = g.state;
    pthread_mutex_unlock(&g.mu);
    return s;
}

static void shown(uint32_t swap_id)
{
    const uint64_t n = atomic_fetch_add(&g.frames, 1) + 1;
    atomic_store(&g.ring[atomic_fetch_add(&g.ring_at, 1) % 128], now_ns());
    present_wake();
    if (g.frame_fn) {
        g.frame_fn(g.frame_ctx, n);
    }
}

static void cpu_failed(const char *why)
{
    nc_hle_set_fatal(NC_FATAL_TITLE, why);
}

bool engine_frame_take(FrameView *out)
{
    hle_disp_use_begin();
    HleDispFrame f;
    if (!hle_disp_acquire(&f)) {
        hle_disp_use_end();
        return false;
    }
    *out = (FrameView){f.slot, f.gen, f.swap_id, f.w, f.h, f.value, hle_disp_metal(f.img)};
    if (out->texture) {
        CFRetain(out->texture);
    }
    hle_disp_use_end();
    return true;
}

void engine_frame_wait(const FrameView *f)
{
    for (unsigned i = 0; i < 500 && hle_tl_completed() < f->value && hle_disp_gen() == f->gen; i++) {
        usleep(500);
    }
}

void engine_frame_give(const FrameView *f)
{
    if (hle_disp_gen() == f->gen) {
        hle_disp_release(f->slot);
    }
}

float engine_aspect(void)
{
    uint32_t w = 0, h = 0;
    hle_disp_size(&w, &h);
    const float shape = h ? (float)w / (float)h : 0;
    return shape >= 1.6f ? shape : g.opt.widescreen ? 16.0f / 9.0f : 4.0f / 3.0f;
}

static void alive_set(bool on)
{
    pthread_mutex_lock(&g.life);
    g.alive = on;
    pthread_mutex_unlock(&g.life);
}

static bool folder(const char *path)
{
    return mkdir(path, 0700) == 0 || errno == EEXIST;
}

static void *guest(void *unused)
{
    pthread_setname_np(pthread_self(), "Xbox CPU");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    const int fd = open(g.disc, O_RDONLY | O_CLOEXEC);
    bool up = false;
    if (fd < 0) {
        nc_hle_set_fatal(NC_FATAL_BOOT, "the game's file can't be opened");
    } else {
        up = nc_core_boot(&g.core, fd);
    }
    if (up) {
        pthread_mutex_lock(&g.mu);
        g.boots++;
        pthread_mutex_unlock(&g.mu);
        if (nc_hle_fatal()) {
            up = false;
        }
    }
    if (up) {
        alive_set(true);
        state_set(g.paused ? XBOXC_STATE_PAUSED : XBOXC_STATE_RUNNING);
        nc_core_run(&g.core);
    }
    nc_hle_cpu_leave();
    nc_cpu_thread_done();
    return (void *)(intptr_t)up;
}

static void prepare(bool relaunch, const char *state)
{
    const xboxc_options *o = &g.opt;
    nc_core_set_loadstate(state);
    nc_core_set_relaunch(relaunch);
    nc_core_set_dashboard(false);
    nc_core_set_ram(64);
    nc_io_set_hdd_root(g.hdd);
    nc_hle_set_mode("replace");
    nc_hle_set_base_path(g.cache);
    nc_hle_set_pipeline_options(false, true);
    nc_hle_set_render_scale(o->resolution_scale > 1 ? o->resolution_scale : 1);
    nc_hle_set_render_scale_720p(o->resolution_scale > 2 ? 2 : 1);
    nc_kernel_set_video(NC_VIDEO_480P | (o->high_definition ? NC_VIDEO_720P | NC_VIDEO_1080I : 0) |
                        (o->widescreen ? NC_VIDEO_WIDESCREEN : 0), NC_AV_PACK_HDTV);
    nc_kernel_set_language(o->language);
    static const uint32_t regions[] = {0, NC_AV_REGION_NTSC_M, NC_AV_REGION_NTSC_J, NC_AV_REGION_PAL_I};
    nc_kernel_set_av_region(regions[o->region >= 0 && o->region < 4 ? o->region : 0]);
    time_t t = time(NULL);
    struct tm local;
    localtime_r(&t, &local);
    nc_kernel_set_time_zone((int)(local.tm_gmtoff / 60));
    nc_kernel_set_clock(0);
    nc_dev_apu_set_dsp(o->accurate_audio != 0);
    nc_dev_nv2a_display_period(FRAME_NS);
}

static void *keeper(void *unused)
{
    pthread_setname_np(pthread_self(), "Xbox Keeper");
    bool relaunch = false, loading = false;
    for (;;) {
        prepare(relaunch, loading ? g.state_path : NULL);
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 16u << 20);
        pthread_t cpu;
        void *up = NULL;
        present_start();
        const bool made = pthread_create(&cpu, &attr, guest, NULL) == 0;
        pthread_attr_destroy(&attr);
        if (made) {
            pthread_join(cpu, &up);
        }
        alive_set(false);
        state_set(XBOXC_STATE_STARTING);
        const char *why = nc_hle_fatal();
        if (why) {
            nc_log("xbox", "%s", why);
            say(why);
        }
        relaunch = up && !why && g.core.kernel.relaunch;
        present_stop();
        nc_core_halt(&g.core);
        nc_core_destroy(&g.core);
        nc_core_set_loadstate(NULL);
        pthread_mutex_lock(&g.mu);
        const int turn = g.turn;
        g.turn = TURN_RUN;
        if (turn == TURN_STOP) {
            g.state = XBOXC_STATE_IDLE;
        } else if (turn == TURN_LOAD) {
            loading = true;
            relaunch = false;
            g.state = XBOXC_STATE_STARTING;
        } else if (loading && !up) {
            loading = false;
            g.load_failed = true;
            relaunch = false;
            g.state = XBOXC_STATE_STARTING;
        } else if (relaunch) {
            loading = false;
            g.state = XBOXC_STATE_STARTING;
        } else {
            g.state = XBOXC_STATE_ENDED;
        }
        const int next = g.state;
        pthread_cond_broadcast(&g.cv);
        pthread_mutex_unlock(&g.mu);
        if (next != XBOXC_STATE_STARTING) {
            return NULL;
        }
    }
}

static void leave_title(int turn)
{
    pthread_mutex_lock(&g.mu);
    g.turn = turn;
    const unsigned boots = g.boots;
    for (unsigned i = 0; g.turn == turn && g.state != XBOXC_STATE_IDLE && g.state != XBOXC_STATE_ENDED; i++) {
        const bool up = g.state == XBOXC_STATE_RUNNING || g.state == XBOXC_STATE_PAUSED;
        pthread_mutex_unlock(&g.mu);
        hle_pipe_skip();
        if (up && boots) {
            pthread_mutex_lock(&g.life);
            if (g.alive) {
                nc_core_request_stop(&g.core);
            }
            pthread_mutex_unlock(&g.life);
        }
        pthread_mutex_lock(&g.mu);
        if (g.turn == turn) {
            const struct timespec wait = {0, 20 * 1000 * 1000};
            pthread_cond_timedwait_relative_np(&g.cv, &g.mu, &wait);
        }
    }
    pthread_mutex_unlock(&g.mu);
}

API const char *xboxc_version(void)
{
    return "1.0";
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

API int xboxc_probe(const char *path, xboxc_title *out)
{
    memset(out, 0, sizeof(*out));
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        say("the file can't be opened");
        return XBOXC_E_FAILED;
    }
    NcDisc d;
    if (!nc_disc_open(&d, fd)) {
        close(fd);
        say("no Xbox disc in this file");
        return XBOXC_E_FAILED;
    }
    int result = XBOXC_E_FAILED;
    NcDiscFile f;
    uint8_t head[4096], cert[0x1D0];
    if (nc_disc_find(&d, "\\default.xbe", &f) && f.size >= sizeof(head) && nc_disc_read(&d, &f, 0, head, sizeof(head)) &&
        !memcmp(head, "XBEH", 4)) {
        const uint32_t base = le32(head + 0x104), at = le32(head + 0x118) - base;
        if (at < f.size && f.size - at >= sizeof(cert) && nc_disc_read(&d, &f, at, cert, sizeof(cert))) {
            out->title_id = le32(cert + 8);
            size_t n = 0;
            for (unsigned i = 0; i < 40; i++) {
                const unsigned c = cert[12 + i * 2] | (unsigned)cert[13 + i * 2] << 8;
                if (!c || n + 4 > sizeof(out->name)) {
                    break;
                }
                if (c < 0x80) {
                    out->name[n++] = (char)c;
                } else if (c < 0x800) {
                    out->name[n++] = (char)(0xC0 | c >> 6);
                    out->name[n++] = (char)(0x80 | (c & 63));
                } else if (c < 0xD800 || c > 0xDFFF) {
                    out->name[n++] = (char)(0xE0 | c >> 12);
                    out->name[n++] = (char)(0x80 | (c >> 6 & 63));
                    out->name[n++] = (char)(0x80 | (c & 63));
                }
            }
            out->region = le32(cert + 0xA0);
            out->disc_number = le32(cert + 0xA8);
            result = 0;
        }
    }
    out->compressed = d.zip || d.chd;
    out->image_bytes = nc_disc_bytes(&d);
    nc_disc_close(&d);
    if (result) {
        say("the disc has no Xbox game that can start");
    }
    return result;
}

API int xboxc_create(const xboxc_options *o)
{
    setenv("MVK_CONFIG_LOG_LEVEL", "1", 0);
    if (!o || !o->data_dir || !o->cache_dir) {
        return XBOXC_E_FAILED;
    }
    pthread_mutex_lock(&g.api);
    say("");
    g.opt = *o;
    snprintf(g.hdd, sizeof(g.hdd), "%s/hdd", o->data_dir);
    snprintf(g.cache, sizeof(g.cache), "%s", o->cache_dir);
    bool ok = folder(o->data_dir) && folder(g.hdd) && folder(g.cache);
    for (int i = 0; ok && i <= 5; i++) {
        char p[PATH_MAX + 16];
        snprintf(p, sizeof(p), "%s/Partition%d", g.hdd, i);
        ok = folder(p);
    }
    if (o->log_path && !nc_log_file) {
        nc_log_file = fopen(o->log_path, "w");
        if (nc_log_file) {
            setvbuf(nc_log_file, NULL, _IOLBF, 4096);
        }
    }
    g.opt.data_dir = g.opt.cache_dir = g.opt.log_path = NULL;
#ifdef XBOXC_STATIC_VULKAN
    nc_hle_set_vk_loader((void *)vk_icdGetInstanceProcAddr);
#endif
    hle_disp_setup();
    hle_disp_shown = shown;
    nc_cpu_failed = cpu_failed;
    audio_silent(o->silent != 0);
    g.created = ok;
    if (!ok) {
        say("the console's folders can't be made");
    }
    pthread_mutex_unlock(&g.api);
    return ok ? 0 : XBOXC_E_FAILED;
}

API int xboxc_set_surface(void *layer, uint32_t width, uint32_t height)
{
    present_surface(layer, width, height);
    return 0;
}

typedef struct Extent {
    const NcDisc *disc;
    uint64_t end;
    unsigned depth;
    bool whole;
} Extent;

static bool folder_whole(const NcDisc *d, const NcDiscFile *f, uint64_t end, unsigned depth);

static bool entry_whole(void *ctx, const uint8_t *e, uint32_t off)
{
    Extent *x = ctx;
    (void)off;
    const NcDiscFile f = {le32(e + 4), le32(e + 8), e[12]};
    if (f.size && (uint64_t)f.sector * NC_XDVDFS_SECTOR + f.size > x->end) {
        x->whole = false;
    } else if (f.size && (f.attr & 0x10)) {
        x->whole = folder_whole(x->disc, &f, x->end, x->depth + 1);
    }
    return x->whole;
}

static bool folder_whole(const NcDisc *d, const NcDiscFile *f, uint64_t end, unsigned depth)
{
    if (depth > 32 || f->size > 16u << 20) {
        return true;
    }
    uint8_t *dir = malloc(f->size);
    if (!dir) {
        return true;
    }
    Extent x = {d, end, depth, true};
    if (nc_disc_read(d, f, 0, dir, f->size)) {
        nc_xdvdfs_walk(dir, f->size, entry_whole, &x);
    } else {
        x.whole = false;
    }
    free(dir);
    return x.whole;
}

static bool disc_whole(const char *path)
{
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return true;
    }
    NcDisc d;
    if (!nc_disc_open(&d, fd)) {
        close(fd);
        return true;
    }
    const uint64_t bytes = nc_disc_bytes(&d);
    const NcDiscFile root = {d.root_sector, d.root_size, 0x10};
    const bool whole = bytes > d.part_off && root.size && folder_whole(&d, &root, bytes - d.part_off, 0);
    nc_disc_close(&d);
    return whole;
}

API int xboxc_run(const char *path)
{
    pthread_mutex_lock(&g.api);
    int result = XBOXC_E_FAILED;
    if (path && !disc_whole(path)) {
        say("the disc image is truncated");
    } else if (g.created && !g.active && path) {
        snprintf(g.disc, sizeof(g.disc), "%s", path);
        atomic_store(&g.frames, 0);
        for (unsigned i = 0; i < 128; i++) {
            atomic_store(&g.ring[i], 0);
        }
        g.turn = TURN_RUN;
        g.boots = 0;
        g.paused = g.load_failed = false;
        nc_pause_set(false);
        audio_hold(false);
        g.state = XBOXC_STATE_STARTING;
        if (pthread_create(&g.keeper, NULL, keeper, NULL) == 0) {
            g.active = true;
            pthread_mutex_lock(&g.mu);
            while (g.state == XBOXC_STATE_STARTING) {
                pthread_cond_wait(&g.cv, &g.mu);
            }
            result = g.state == XBOXC_STATE_ENDED ? XBOXC_E_FAILED : 0;
            pthread_mutex_unlock(&g.mu);
            if (result) {
                pthread_join(g.keeper, NULL);
                g.active = false;
            }
        }
        if (result && !g.error[0]) {
            say("the game did not start");
        }
    }
    pthread_mutex_unlock(&g.api);
    return result;
}

API int xboxc_pause(int paused)
{
    pthread_mutex_lock(&g.mu);
    g.paused = paused != 0;
    if (g.state == XBOXC_STATE_RUNNING || g.state == XBOXC_STATE_PAUSED) {
        g.state = g.paused ? XBOXC_STATE_PAUSED : XBOXC_STATE_RUNNING;
    }
    pthread_mutex_unlock(&g.mu);
    nc_pause_set(paused != 0);
    audio_hold(paused != 0);
    return 0;
}

API int xboxc_stop(void)
{
    hle_pipe_skip();
    pthread_mutex_lock(&g.api);
    if (g.active) {
        leave_title(TURN_STOP);
        pthread_join(g.keeper, NULL);
        g.active = false;
        nc_pause_set(false);
        state_set(XBOXC_STATE_IDLE);
    }
    pthread_mutex_unlock(&g.api);
    return 0;
}

API void xboxc_destroy(void)
{
    xboxc_stop();
    pthread_mutex_lock(&g.api);
    g.created = false;
    if (nc_log_file) {
        FILE *f = nc_log_file;
        nc_log_file = NULL;
        fclose(f);
    }
    pthread_mutex_unlock(&g.api);
}

static int16_t axis(float v)
{
    v = v < -1 ? -1 : v > 1 ? 1 : v;
    return (int16_t)lrintf(v * 32767);
}

static uint8_t press(float v)
{
    return (uint8_t)lrintf((v < 0 ? 0 : v > 1 ? 1 : v) * 255);
}

static void pad_send(void)
{
    const uint32_t b = g.buttons;
    NcPadState s = {.buttons = (uint16_t)(b & 0xFF)};
    static const uint32_t face[6] = {XBOXC_BUTTON_A, XBOXC_BUTTON_B, XBOXC_BUTTON_X, XBOXC_BUTTON_Y,
                                     XBOXC_BUTTON_BLACK, XBOXC_BUTTON_WHITE};
    for (int i = 0; i < 6; i++) {
        s.analog[i] = b & face[i] ? 255 : 0;
    }
    s.analog[6] = press(g.lt);
    s.analog[7] = press(g.rt);
    s.lx = axis(g.lx);
    s.ly = axis(g.ly);
    s.rx = axis(g.rx);
    s.ry = axis(g.ry);
    nc_pad_set(0, &s);
}

API void xboxc_set_buttons(uint32_t mask)
{
    g.buttons = mask;
    pad_send();
}

API void xboxc_set_sticks(float lx, float ly, float rx, float ry)
{
    g.lx = lx;
    g.ly = ly;
    g.rx = rx;
    g.ry = ry;
    pad_send();
}

API void xboxc_set_triggers(float left, float right)
{
    g.lt = left;
    g.rt = right;
    pad_send();
}

API void xboxc_get_vibration(float *left, float *right)
{
    uint16_t l = 0, r = 0;
    if (state_get() == XBOXC_STATE_RUNNING) {
        nc_pad_rumble(0, &l, &r);
    }
    *left = l / 65535.0f;
    *right = r / 65535.0f;
}

API int xboxc_get_stats(xboxc_stats *out)
{
    memset(out, 0, sizeof(*out));
    out->state = state_get();
    out->frames = atomic_load(&g.frames);
    const uint64_t now = now_ns();
    const unsigned at = atomic_load(&g.ring_at);
    uint64_t newest = 0, oldest = 0;
    unsigned n = 0;
    for (unsigned i = 1; i <= 127; i++) {
        const uint64_t t = atomic_load(&g.ring[(at - i) % 128]);
        if (!t || t > now || now - t > 1000000000ull || (oldest && t > oldest)) {
            break;
        }
        newest = newest ? newest : t;
        oldest = t;
        n++;
    }
    out->fps = n > 1 && newest > oldest ? (float)((n - 1) * 1e9 / (double)(newest - oldest)) : 0;
    if (n && now - newest > 500000000ull) {
        out->fps = 0;
    }
    present_counts(&out->presented_frames, &out->generated_frames);
    hle_disp_size(&out->width, &out->height);
    out->aspect = engine_aspect();
    return 0;
}

API int xboxc_get_preparation(uint32_t *done, uint32_t *total)
{
    nc_hle_pipeline_progress(done, total);
    return *total != 0;
}

API int xboxc_skip_preparation(void)
{
    hle_pipe_skip();
    return 0;
}

API void xboxc_set_frame_callback(xboxc_frame_fn fn, void *ctx)
{
    g.frame_ctx = ctx;
    g.frame_fn = fn;
}

API int xboxc_set_upscale(int mode)
{
    present_modes(mode < 0 ? 0 : mode, -1);
    return 0;
}

API int xboxc_set_frame_gen(int mode)
{
    present_modes(-1, mode < 0 ? 0 : mode);
    return 0;
}

API int xboxc_capture_frame(uint8_t *pixels, uint32_t capacity, uint32_t *width, uint32_t *height)
{
    int result = XBOXC_E_NOT_NOW;
    pthread_mutex_lock(&g.life);
    if (g.alive && !pixels) {
        hle_disp_size(width, height);
        result = *width ? 0 : XBOXC_E_NOT_NOW;
    } else if (g.alive) {
        uint8_t *front = hle_disp_read_front(width, height);
        if (front) {
            const uint64_t size = (uint64_t)*width * *height * 4;
            result = size <= capacity ? 0 : XBOXC_E_FAILED;
            if (!result) {
                memcpy(pixels, front, size);
            }
            g_free(front);
        }
    }
    pthread_mutex_unlock(&g.life);
    return result;
}

API void xboxc_set_muted(int muted)
{
    audio_muted(muted != 0);
}

API int xboxc_save_state(const char *path)
{
    pthread_mutex_lock(&g.api);
    int result = XBOXC_E_NOT_NOW;
    pthread_mutex_lock(&g.life);
    if (g.alive) {
        const char *why = nc_state_save(path);
        if (why) {
            say(why);
            result = strstr(why, "did not stop") ? XBOXC_E_NOT_NOW : XBOXC_E_FAILED;
        } else {
            result = 0;
        }
    }
    pthread_mutex_unlock(&g.life);
    if (!result) {
        nc_cache_gc(path);
    }
    pthread_mutex_unlock(&g.api);
    return result;
}

API int xboxc_load_state(const char *path)
{
    pthread_mutex_lock(&g.api);
    int result = XBOXC_E_NOT_NOW;
    const int state = state_get();
    if (state == XBOXC_STATE_RUNNING || state == XBOXC_STATE_PAUSED) {
        NcStateInfo info;
        const char *why = nc_state_read_info(path, &info) ? nc_state_compat(path) : "not a state this core can read";
        const bool other = why && strstr(why, "disc");
        why = why ? why : nc_cache_state_check(path);
        if (why) {
            nc_log("xbox", "load: %s", why);
            say(why);
            result = other ? XBOXC_E_STATE_TITLE : XBOXC_E_STATE_FILE;
        } else {
            const bool paused = g.paused;
            snprintf(g.state_path, sizeof(g.state_path), "%s", path);
            pthread_mutex_lock(&g.mu);
            g.load_failed = false;
            g.paused = false;
            pthread_mutex_unlock(&g.mu);
            audio_hold(true);
            leave_title(TURN_LOAD);
            nc_pause_set(false);
            pthread_mutex_lock(&g.mu);
            while (g.state == XBOXC_STATE_STARTING) {
                pthread_cond_wait(&g.cv, &g.mu);
            }
            result = g.state == XBOXC_STATE_ENDED || g.load_failed ? XBOXC_E_STATE_FILE : 0;
            pthread_mutex_unlock(&g.mu);
            const uint64_t from = atomic_load(&g.frames), t0 = now_ns();
            while (atomic_load(&g.frames) < from + 2 && now_ns() - t0 < 1500000000ull) {
                usleep(2000);
            }
            xboxc_pause(paused);
        }
    }
    pthread_mutex_unlock(&g.api);
    return result;
}

API int xboxc_state_info(const char *path, xboxc_state_summary *out)
{
    memset(out, 0, sizeof(*out));
    NcStateInfo info;
    struct stat st;
    if (stat(path, &st) != 0 || !nc_state_read_info(path, &info)) {
        return XBOXC_E_STATE_FILE;
    }
    out->title_id = info.title_id;
    out->loadable = 1;
    out->created_unix = (uint64_t)info.wall_time;
    out->file_size = (uint64_t)st.st_size;
    return 0;
}

API const char *xboxc_last_error(void)
{
    static _Thread_local char text[512];
    pthread_mutex_lock(&g.mu);
    snprintf(text, sizeof(text), "%s", g.error);
    pthread_mutex_unlock(&g.mu);
    return text;
}
