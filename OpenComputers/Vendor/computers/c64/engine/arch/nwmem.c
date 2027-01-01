// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nw_shim.h"
#include "nwcore.h"
#include <setjmp.h>
#include <sys/stat.h>

typedef struct Block {
    struct Block *next;
    struct Block *prev;
    size_t size;
    size_t mark;
} Block;

#define MARK 0x4e57433634424c4bULL
#define MAX_FILES 40
#define MAX_OPEN 48

typedef struct Open {
    FILE *stream;
    NWFile *file;
    size_t position;
    bool writes;
    bool used;
} Open;

static Block head = { &head, &head, 0, MARK };
static NWFile files[MAX_FILES];
static Open opened[MAX_OPEN];
static unsigned seed = 1;
static jmp_buf guard;
static bool guarded;
static bool stopped;
char nw_message[256];

void nw_say(const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    vsnprintf(nw_message, sizeof nw_message, format, ap);
    va_end(ap);
}

void nw_note(const char *format, ...)
{
}

jmp_buf *nw_guard_buffer(void)
{
    guarded = true;
    return &guard;
}

void nw_guard_leave(void)
{
    guarded = false;
}

bool nw_stopped(void)
{
    return stopped;
}

void nw64_stop(void)
{
    stopped = true;
    if (guarded) {
        guarded = false;
        longjmp(guard, 1);
    }
    for (;;) {
        pause();
    }
}

void *nw64_malloc(size_t size)
{
    Block *b;
    if (size > (size_t)256 << 20) {
        return NULL;
    }
    b = calloc(1, sizeof(Block) + (size ? size : 1));
    if (!b) {
        return NULL;
    }
    b->size = size;
    b->mark = MARK;
    b->next = head.next;
    b->prev = &head;
    head.next->prev = b;
    head.next = b;
    return b + 1;
}

size_t nw64_size(const void *p)
{
    return p ? ((const Block *)p - 1)->size : 0;
}

void *nw64_calloc(size_t count, size_t size)
{
    if (size && count > ((size_t)256 << 20) / size) {
        return NULL;
    }
    return nw64_malloc(count * size);
}

void nw64_free(void *p)
{
    Block *b;
    if (!p) {
        return;
    }
    b = (Block *)p - 1;
    if (b->mark != MARK) {
        return;
    }
    b->mark = 0;
    b->prev->next = b->next;
    b->next->prev = b->prev;
    free(b);
}

void *nw64_realloc(void *p, size_t size)
{
    void *q;
    size_t old;
    if (!p) {
        return nw64_malloc(size);
    }
    old = ((Block *)p - 1)->size;
    q = nw64_malloc(size);
    if (!q) {
        return NULL;
    }
    memcpy(q, p, old < size ? old : size);
    nw64_free(p);
    return q;
}

char *nw64_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *q = nw64_malloc(n);
    if (q) {
        memcpy(q, s, n);
    }
    return q;
}

void nw_arena_end(void)
{
    while (head.next != &head) {
        nw64_free(head.next + 1);
    }
}

int nw64_rand(void)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 16) & 0x7fff) << 15 | (int)((seed * 69069u + 1) >> 17);
}

unsigned nw_rand_get(void)
{
    return seed;
}

void nw_rand_set(unsigned value)
{
    seed = value;
}

void nw64_srand(unsigned value)
{
}

time_t nw64_time(time_t *out)
{
    time_t t = 946728000 + (time_t)(nw_frames / 50);
    if (out) {
        *out = t;
    }
    return t;
}

int nw64_quiet(const char *format, ...)
{
    return 0;
}

int nw64_fquiet(FILE *f, const char *format, ...)
{
    int r;
    va_list ap;
    if (!f || f == stdout || f == stderr) {
        return 0;
    }
    va_start(ap, format);
    r = vfprintf(f, format, ap);
    va_end(ap);
    return r;
}

NWFile *nw_file_find(const char *name)
{
    if (!name) {
        return NULL;
    }
    for (int i = 0; i < MAX_FILES; i++) {
        if (files[i].used && !strcmp(files[i].name, name)) {
            return &files[i];
        }
    }
    return NULL;
}

NWFile *nw_file_make(const char *name, const uint8_t *data, size_t size, bool writable)
{
    NWFile *f = nw_file_find(name);
    if (!f) {
        for (int i = 0; i < MAX_FILES && !f; i++) {
            if (!files[i].used) {
                f = &files[i];
            }
        }
    } else {
        nw_file_drop(f);
    }
    if (!f || strlen(name) >= sizeof f->name) {
        return NULL;
    }
    memset(f, 0, sizeof *f);
    f->capacity = size + 4096;
    f->data = nw64_malloc(f->capacity);
    if (!f->data) {
        return NULL;
    }
    if (size) {
        memcpy(f->data, data, size);
    }
    strcpy(f->name, name);
    f->size = size;
    f->limit = size + (1u << 20);
    f->writable = writable;
    f->used = true;
    return f;
}

void nw_file_drop(NWFile *file)
{
    if (!file || !file->used) {
        return;
    }
    for (int i = 0; i < MAX_OPEN; i++) {
        if (opened[i].used && opened[i].file == file) {
            opened[i].file = NULL;
        }
    }
    nw64_free(file->data);
    memset(file, 0, sizeof *file);
}

static int vread(void *cookie, char *out, int count)
{
    Open *o = cookie;
    size_t left;
    if (!o->file || o->position >= o->file->size || count <= 0) {
        return 0;
    }
    left = o->file->size - o->position;
    if ((size_t)count < left) {
        left = (size_t)count;
    }
    memcpy(out, o->file->data + o->position, left);
    o->position += left;
    return (int)left;
}

static int vwrite(void *cookie, const char *in, int count)
{
    Open *o = cookie;
    NWFile *f = o->file;
    size_t end;
    if (!f || !o->writes || count <= 0) {
        return -1;
    }
    end = o->position + (size_t)count;
    if (end > f->limit) {
        return -1;
    }
    if (end > f->capacity) {
        size_t capacity = end + 65536;
        uint8_t *p = nw64_realloc(f->data, capacity);
        if (!p) {
            return -1;
        }
        f->data = p;
        f->capacity = capacity;
    }
    if (end > f->size) {
        f->size = end;
        f->dirty = true;
        memcpy(f->data + o->position, in, (size_t)count);
    } else if (memcmp(f->data + o->position, in, (size_t)count)) {
        f->dirty = true;
        memcpy(f->data + o->position, in, (size_t)count);
    }
    o->position = end;
    return count;
}

static fpos_t vseek(void *cookie, fpos_t offset, int whence)
{
    Open *o = cookie;
    int64_t base = 0;
    if (!o->file) {
        return -1;
    }
    if (whence == SEEK_CUR) {
        base = (int64_t)o->position;
    } else if (whence == SEEK_END) {
        base = (int64_t)o->file->size;
    }
    base += offset;
    if (base < 0 || base > (int64_t)o->file->limit) {
        return -1;
    }
    o->position = (size_t)base;
    return base;
}

static int vclose(void *cookie)
{
    ((Open *)cookie)->used = false;
    return 0;
}

FILE *nw64_fopen(const char *name, const char *mode)
{
    NWFile *f = nw_file_find(name);
    bool writes = mode[0] != 'r' || strchr(mode, '+') != NULL;
    if (!f || mode[0] != 'r' || (writes && !f->writable)) {
        return NULL;
    }
    for (int i = 0; i < MAX_OPEN; i++) {
        Open *o = &opened[i];
        if (!o->used) {
            memset(o, 0, sizeof *o);
            o->file = f;
            o->writes = writes;
            o->stream = funopen(o, vread, writes ? vwrite : NULL, vseek, vclose);
            if (!o->stream) {
                return NULL;
            }
            o->used = true;
            if (writes) {
                setvbuf(o->stream, NULL, _IONBF, 0);
            }
            return o->stream;
        }
    }
    return NULL;
}

int nw64_fclose(FILE *f)
{
    if (!f) {
        return EOF;
    }
    for (int i = 0; i < MAX_OPEN; i++) {
        if (opened[i].used && opened[i].stream == f) {
            return fclose(f);
        }
    }
    return EOF;
}

void nw_files_close(void)
{
    for (int i = 0; i < MAX_OPEN; i++) {
        if (opened[i].used) {
            fclose(opened[i].stream);
        }
    }
    for (int i = 0; i < MAX_FILES; i++) {
        nw_file_drop(&files[i]);
    }
}

uint8_t *nw_host_read(const char *path, size_t limit, size_t *size, bool *too_big)
{
    struct stat st;
    uint8_t *p = NULL;
    FILE *f;
    *size = 0;
    if (too_big) {
        *too_big = false;
    }
    if (!path || stat(path, &st) || !S_ISREG(st.st_mode)) {
        return NULL;
    }
    if (st.st_size < 0 || (uint64_t)st.st_size > limit) {
        if (too_big) {
            *too_big = true;
        }
        return NULL;
    }
    f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    p = malloc((size_t)st.st_size + 1);
    if (p) {
        *size = fread(p, 1, (size_t)st.st_size, f);
        p[*size] = 0;
    }
    fclose(f);
    return p;
}

void nw_host_free(void *p)
{
    free(p);
}

bool nw_host_write(const char *path, const uint8_t *data, size_t size)
{
    char temp[1100];
    FILE *f;
    bool ok;
    if (snprintf(temp, sizeof temp, "%s.new", path) >= (int)sizeof temp) {
        return false;
    }
    f = fopen(temp, "wb");
    if (!f) {
        return false;
    }
    ok = fwrite(data, 1, size, f) == size;
    ok = fclose(f) == 0 && ok;
    if (ok) {
        ok = rename(temp, path) == 0;
    }
    if (!ok) {
        remove(temp);
    }
    return ok;
}

void nw_buffer_bytes(NWBuffer *b, const void *data, size_t size)
{
    if (b->failed) {
        return;
    }
    if (b->size + size > b->capacity) {
        size_t capacity = (b->size + size) * 3 / 2 + 65536;
        uint8_t *p = nw64_realloc(b->data, capacity);
        if (!p) {
            b->failed = true;
            return;
        }
        b->data = p;
        b->capacity = capacity;
    }
    if (size) {
        memcpy(b->data + b->size, data, size);
    }
    b->size += size;
}

void nw_buffer_u32(NWBuffer *b, uint32_t v)
{
    uint8_t c[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    nw_buffer_bytes(b, c, 4);
}

void *nw_host_alloc(size_t size)
{
    return malloc(size);
}
