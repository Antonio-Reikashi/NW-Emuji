// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/core/disczip.h"
#include "native/core/nc.h"

#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define MAX_PARTS 9
#define MAX_BLOCK (1u << 20)
#define CACHE_BYTES (2u << 20)
#define TOP 0x80000000u

enum { KIND_CSO = 1, KIND_CCI };

typedef struct Part {
    int fd;
    bool own;
    uint64_t start, bytes, first;
    uint32_t *index;
    unsigned shift;
} Part;

struct NcZip {
    int kind, version;
    bool restarts;
    unsigned nparts;
    Part part[MAX_PARTS];
    uint32_t block;
    uint64_t size;
    pthread_mutex_t lock;
    unsigned slots;
    uint64_t *tag;
    uint8_t *data, *in;
    size_t in_cap;
    z_stream inflate;
    bool inflate_ready;
    unsigned errors;
};

static uint64_t rd64(const uint8_t *p)
{
    return nc_rd32(p) | (uint64_t)nc_rd32(p + 4) << 32;
}

static bool read_at(int fd, void *buf, size_t len, uint64_t off)
{
    uint8_t *p = buf;
    while (len) {
        const ssize_t n = pread(fd, p, len, (off_t)off);
        if (n <= 0) {
            return false;
        }
        p += n;
        len -= (size_t)n;
        off += (uint64_t)n;
    }
    return true;
}

static uint64_t file_size(int fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 ? (uint64_t)st.st_size : 0;
}

static int sibling(int fd, unsigned number)
{
    char path[PATH_MAX];
#ifdef F_GETPATH
    if (fcntl(fd, F_GETPATH, path) != 0) {
        return -1;
    }
#else
    char link[64];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
    const ssize_t got = readlink(link, path, sizeof(path) - 1);
    if (got <= 0) {
        return -1;
    }
    path[got] = 0;
#endif
    char *dot = strrchr(path, '.');
    if (!dot || dot - path < 2 || dot[-2] != '.' || dot[-1] != '1') {
        return -1;
    }
    dot[-1] = (char)('0' + number);
    return open(path, O_RDONLY | O_CLOEXEC);
}

long nc_lz4_block(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < n) {
        const unsigned token = in[i++];
        size_t count = token >> 4;
        if (count == 15) {
            unsigned more;
            do {
                if (i >= n) {
                    return -1;
                }
                more = in[i++];
                count += more;
            } while (more == 255);
        }
        if (count > n - i || count > cap - o) {
            return -1;
        }
        memcpy(out + o, in + i, count);
        i += count;
        o += count;
        if (i == n) {
            return (long)o;
        }
        if (n - i < 2) {
            return -1;
        }
        const size_t back = in[i] | (size_t)in[i + 1] << 8;
        i += 2;
        count = token & 15;
        if (count == 15) {
            unsigned more;
            do {
                if (i >= n) {
                    return -1;
                }
                more = in[i++];
                count += more;
            } while (more == 255);
        }
        count += 4;
        if (!back || back > o || count > cap - o) {
            return -1;
        }
        for (; count; count--, o++) {
            out[o] = out[o - back];
        }
    }
    return -1;
}

static bool load_index(Part *p, uint64_t at, uint64_t entries)
{
    if (entries > (1u << 26) || at + entries * 4 > file_size(p->fd)) {
        return false;
    }
    p->index = malloc((size_t)entries * 4);
    return p->index && read_at(p->fd, p->index, (size_t)entries * 4, at);
}

static bool open_cso(NcZip *z)
{
    uint8_t h[24];
    Part *p = &z->part[0];
    if (!read_at(p->fd, h, sizeof(h), 0)) {
        return false;
    }
    z->size = rd64(h + 8);
    z->block = nc_rd32(h + 16);
    z->version = h[20];
    p->shift = h[21];
    if (z->version > 2 || p->shift > 31 || z->block < 2048 || z->block > MAX_BLOCK || z->block & (z->block - 1) || !z->size) {
        return false;
    }
    p->bytes = z->size;
    if (!load_index(p, sizeof(h), (z->size + z->block - 1) / z->block + 1)) {
        return false;
    }
    const uint64_t first = file_size(p->fd);
    uint64_t start = first;
    for (unsigned i = 1; i < MAX_PARTS; i++) {
        const int fd = sibling(p->fd, i + 1);
        if (fd < 0) {
            break;
        }
        z->part[i] = (Part){.fd = fd, .own = true, .start = start};
        start += file_size(fd);
        z->nparts = i + 1;
    }
    const uint64_t blocks = (z->size + z->block - 1) / z->block;
    unsigned at = 0;
    for (uint64_t b = 1; b < blocks; b++) {
        if ((p->index[b] & ~TOP) < (p->index[b - 1] & ~TOP)) {
            if (++at >= z->nparts) {
                nc_log("xbox-disc", "the second file of the image is missing");
                return false;
            }
            z->part[at].first = b;
            z->restarts = true;
        }
    }
    return true;
}

static bool open_cci(NcZip *z)
{
    z->block = 2048;
    z->version = 1;
    for (unsigned i = 0; i < z->nparts; i++) {
        uint8_t h[32];
        Part *p = &z->part[i];
        if (!read_at(p->fd, h, sizeof(h), 0) || memcmp(h, "CCIM", 4) || nc_rd32(h + 4) != 32 || nc_rd32(h + 24) != 2048 ||
            h[28] != 1 || h[29] > 31) {
            return false;
        }
        p->start = z->size;
        p->bytes = rd64(h + 8);
        p->shift = h[29];
        if (!p->bytes || p->bytes % 2048 || !load_index(p, rd64(h + 16), p->bytes / 2048 + 1)) {
            return false;
        }
        z->size += p->bytes;
        if (i + 1 == z->nparts && z->nparts < MAX_PARTS) {
            const int fd = sibling(z->part[0].fd, i + 2);
            if (fd >= 0) {
                z->part[z->nparts++] = (Part){.fd = fd, .own = true};
            }
        }
    }
    return true;
}

NcZip *nc_zip_open(int fd, bool *is_zip)
{
    char magic[4] = "";
    *is_zip = read_at(fd, magic, sizeof(magic), 0) && (!memcmp(magic, "CISO", 4) || !memcmp(magic, "CCIM", 4));
    if (!*is_zip) {
        return NULL;
    }
    NcZip *z = calloc(1, sizeof(*z));
    if (!z) {
        return NULL;
    }
    pthread_mutex_init(&z->lock, NULL);
    z->kind = memcmp(magic, "CISO", 4) ? KIND_CCI : KIND_CSO;
    z->part[0].fd = fd;
    z->nparts = 1;
    bool ok = z->kind == KIND_CSO ? open_cso(z) : open_cci(z);
    if (ok) {
        z->slots = CACHE_BYTES / z->block;
        z->slots = z->slots < 4 ? 4 : z->slots;
        z->tag = calloc(z->slots, sizeof(*z->tag));
        z->data = malloc((size_t)z->slots * z->block);
        z->in_cap = (size_t)z->block * 2 + 64;
        z->in = malloc(z->in_cap);
        ok = z->tag && z->data && z->in;
    }
    if (!ok) {
        nc_log("xbox-disc", "compressed image not readable");
        nc_zip_close(z);
        return NULL;
    }
    nc_log("xbox-disc", "compressed image: %s, %llu bytes, %u parts", z->kind == KIND_CSO ? "CSO" : "CCI",
           (unsigned long long)z->size, z->nparts);
    return z;
}

static bool cso_bytes(NcZip *z, void *buf, size_t len, uint64_t off)
{
    uint8_t *p = buf;
    for (unsigned i = 0; i < z->nparts && len; i++) {
        const uint64_t end = i + 1 < z->nparts ? z->part[i + 1].start : UINT64_MAX;
        if (off >= end) {
            continue;
        }
        const size_t n = end - off < len ? (size_t)(end - off) : len;
        if (!read_at(z->part[i].fd, p, n, off - z->part[i].start)) {
            return false;
        }
        p += n;
        len -= n;
        off += n;
    }
    return !len;
}

static bool inflate_block(NcZip *z, size_t n, uint8_t *out, size_t want)
{
    if (!z->inflate_ready) {
        if (inflateInit2(&z->inflate, -15) != Z_OK) {
            return false;
        }
        z->inflate_ready = true;
    } else if (inflateReset(&z->inflate) != Z_OK) {
        return false;
    }
    z->inflate.next_in = z->in;
    z->inflate.avail_in = (uInt)n;
    z->inflate.next_out = out;
    z->inflate.avail_out = (uInt)want;
    const int r = inflate(&z->inflate, Z_FINISH);
    return !z->inflate.avail_out && (r == Z_STREAM_END || r == Z_BUF_ERROR || r == Z_OK);
}

static bool unpack_lz4(const uint8_t *in, size_t n, uint8_t *out, size_t want, size_t slack, bool last)
{
    if (n > 4) {
        const uint32_t word = nc_rd32(in);
        const size_t len = word & ~TOP;
        if (len <= n - 4 && (last || n - 4 - len < slack)) {
            if (word & TOP) {
                if (len == want) {
                    memcpy(out, in + 4, want);
                    return true;
                }
            } else if (nc_lz4_block(in + 4, len, out, want) == (long)want) {
                return true;
            }
        }
    }
    for (size_t cut = 0; cut < n && cut < slack; cut++) {
        if (nc_lz4_block(in, n - cut, out, want) == (long)want) {
            return true;
        }
    }
    return false;
}

static bool unpack_cci(NcZip *z, uint64_t at, uint8_t *out, size_t want)
{
    unsigned i = 0;
    while (i + 1 < z->nparts && at >= z->part[i + 1].start) {
        i++;
    }
    const Part *p = &z->part[i];
    const uint64_t local = (at - p->start) / z->block;
    const uint32_t e = p->index[local];
    const uint64_t from = (uint64_t)(e & ~TOP) << p->shift, to = (uint64_t)(p->index[local + 1] & ~TOP) << p->shift;
    if (to < from || to - from > z->in_cap) {
        return false;
    }
    if (!(e & TOP)) {
        return read_at(p->fd, out, want, from);
    }
    const size_t n = (size_t)(to - from);
    if (n < 2 || !read_at(p->fd, z->in, n, from) || (size_t)z->in[0] + 1 >= n) {
        return false;
    }
    return nc_lz4_block(z->in + 1, n - 1 - z->in[0], out, want) == (long)want;
}

static bool unpack_cso(NcZip *z, uint64_t block, uint8_t *out, size_t want)
{
    const Part *p = &z->part[0];
    const uint32_t e = p->index[block];
    uint64_t from = (uint64_t)(e & ~TOP) << p->shift, to = (uint64_t)(p->index[block + 1] & ~TOP) << p->shift;
    unsigned i = 0;
    while (z->restarts && i + 1 < z->nparts && z->part[i + 1].first && block >= z->part[i + 1].first) {
        i++;
    }
    const Part *last = &z->part[z->nparts - 1];
    const uint64_t have = z->restarts ? z->part[i].start + file_size(z->part[i].fd) : last->start + file_size(last->fd);
    const bool open_end = to < from, final = block + 1 == (z->size + z->block - 1) / z->block;
    if (z->restarts) {
        from += z->part[i].start;
        to += z->part[i].start;
    }
    if (from >= have) {
        return false;
    }
    if (open_end || to > have) {
        to = have;
    }
    size_t n = (size_t)(to - from < z->in_cap ? to - from : z->in_cap);
    const bool plain = z->version == 2 ? !(e & TOP) && n >= z->block : (e & TOP) != 0;
    if (plain) {
        return cso_bytes(z, out, want, from);
    }
    if (!n || !cso_bytes(z, z->in, n, from)) {
        return false;
    }
    if (z->version == 2 && (e & TOP)) {
        const size_t slack = (size_t)1 << p->shift;
        if (unpack_lz4(z->in, n, out, want, slack, open_end)) {
            return true;
        }
        const uint64_t rest = have - from;
        n = (size_t)(rest < z->in_cap ? rest : z->in_cap);
        return final && cso_bytes(z, z->in, n, from) && unpack_lz4(z->in, n, out, want, slack, true);
    }
    return inflate_block(z, n, out, want);
}

static bool unpack(NcZip *z, uint64_t block, uint8_t *out)
{
    const uint64_t at = block * z->block;
    const size_t want = z->size - at < z->block ? (size_t)(z->size - at) : z->block;
    return z->kind == KIND_CCI ? unpack_cci(z, at, out, want) : unpack_cso(z, block, out, want);
}

bool nc_zip_read(NcZip *z, void *buf, size_t len, uint64_t off)
{
    if (off > z->size || len > z->size - off) {
        return false;
    }
    uint8_t *out = buf;
    bool ok = true;
    pthread_mutex_lock(&z->lock);
    while (ok && len) {
        const uint64_t b = off / z->block;
        const uint32_t at = (uint32_t)(off % z->block);
        const size_t n = len < z->block - at ? len : z->block - at;
        const unsigned s = (unsigned)(b % z->slots);
        uint8_t *data = z->data + (size_t)s * z->block;
        if (z->tag[s] != b + 1) {
            z->tag[s] = 0;
            ok = unpack(z, b, data);
            if (ok) {
                z->tag[s] = b + 1;
            } else if (z->errors++ < 8) {
                nc_log("xbox-disc", "damaged block %llu", (unsigned long long)b);
            }
        }
        if (ok) {
            memcpy(out, data + at, n);
            out += n;
            off += n;
            len -= n;
        }
    }
    pthread_mutex_unlock(&z->lock);
    return ok;
}

uint64_t nc_zip_size(const NcZip *z)
{
    return z->size;
}

void nc_zip_close(NcZip *z)
{
    if (!z) {
        return;
    }
    for (unsigned i = 0; i < z->nparts; i++) {
        if (z->part[i].own) {
            close(z->part[i].fd);
        }
        free(z->part[i].index);
    }
    if (z->inflate_ready) {
        inflateEnd(&z->inflate);
    }
    free(z->tag);
    free(z->data);
    free(z->in);
    pthread_mutex_destroy(&z->lock);
    free(z);
}
