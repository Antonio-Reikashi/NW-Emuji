// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nw_retro_pack.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#if NW_RETRO_PACK_ZSTD
#include <zstd.h>
#endif

typedef struct {
    uint32_t h[8];
    uint64_t length;
    uint8_t block[64];
    size_t used;
} sha256_state;

static const uint32_t sha256_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha256_block(sha256_state *s, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + sha256_k[i] + w[i];
        const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha256_init(sha256_state *s) {
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, start, sizeof start);
    s->length = 0;
    s->used = 0;
}

static void sha256_update(sha256_state *s, const uint8_t *p, size_t n) {
    s->length += n;
    if (s->used) {
        const size_t take = n < 64 - s->used ? n : 64 - s->used;
        memcpy(s->block + s->used, p, take);
        s->used += take; p += take; n -= take;
        if (s->used < 64) {
            return;
        }
        sha256_block(s, s->block);
        s->used = 0;
    }
    for (; n >= 64; p += 64, n -= 64) {
        sha256_block(s, p);
    }
    memcpy(s->block, p, n);
    s->used = n;
}

static void sha256_finish(sha256_state *s, char out[65]) {
    const uint64_t bits = s->length * 8;
    s->block[s->used++] = 0x80;
    if (s->used > 56) {
        memset(s->block + s->used, 0, 64 - s->used);
        sha256_block(s, s->block);
        s->used = 0;
    }
    memset(s->block + s->used, 0, 56 - s->used);
    for (int i = 0; i < 8; i++) {
        s->block[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    }
    sha256_block(s, s->block);
    for (int i = 0; i < 8; i++) {
        snprintf(out + 8 * i, 9, "%08x", s->h[i]);
    }
}

void nwrp_sha256_hex(const uint8_t *data, size_t size, char out[65]) {
    sha256_state s;
    sha256_init(&s);
    sha256_update(&s, data, size);
    sha256_finish(&s, out);
}

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static const char comment_tag[] = "NW-Emuji pack 1 ";

static int has_extension(const char *name, const char *extensions) {
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1] || strlen(dot + 1) > 15) {
        return 0;
    }
    char ext[16];
    size_t n = 0;
    for (const char *c = dot + 1; *c; c++) {
        ext[n++] = (char)tolower((unsigned char)*c);
    }
    ext[n] = 0;
    for (const char *p = extensions; *p;) {
        while (*p == ' ') {
            p++;
        }
        const char *end = p;
        while (*end && *end != ' ') {
            end++;
        }
        if ((size_t)(end - p) == n && memcmp(p, ext, n) == 0) {
            return 1;
        }
        p = end;
    }
    return 0;
}

static void parse_comment(const uint8_t *comment, size_t length, nwrp_info *info) {
    char text[200];
    if (length >= sizeof text || length < sizeof comment_tag - 1 || memcmp(comment, comment_tag, sizeof comment_tag - 1) != 0) {
        return;
    }
    memcpy(text, comment, length);
    text[length] = 0;
    char sha[65] = {0}, ext[16] = {0};
    unsigned long long bytes = 0;
    if (sscanf(text + sizeof comment_tag - 1, "sha256=%64[0-9a-f] ext=%15[a-z0-9] bytes=%llu", sha, ext, &bytes) != 3 || strlen(sha) != 64) {
        return;
    }
    if (bytes != info->bytes) {
        return;
    }
    memcpy(info->sha256, sha, sizeof sha);
    memcpy(info->ext, ext, sizeof ext);
    info->ours = 1;
}

typedef struct {
    FILE *file;
    uint64_t file_size;
    uint64_t local_offset;
} member_place;

static int find_member(const char *path, const char *extensions, nwrp_info *info, member_place *place) {
    memset(info, 0, sizeof *info);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NWRP_ERR_OPEN;
    }
    if (fseeko(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NWRP_ERR_OPEN;
    }
    const off_t file_size = ftello(f);
    if (file_size < 22) {
        fclose(f);
        return NWRP_ERR_FORMAT;
    }
    const size_t tail_size = (size_t)(file_size < 22 + 65535 ? file_size : 22 + 65535);
    uint8_t *tail = malloc(tail_size);
    if (!tail) {
        fclose(f);
        return NWRP_ERR_MEMORY;
    }
    int result = NWRP_ERR_FORMAT;
    uint8_t *dir = NULL;
    if (fseeko(f, file_size - (off_t)tail_size, SEEK_SET) != 0 || fread(tail, 1, tail_size, f) != tail_size) {
        result = NWRP_ERR_OPEN;
        goto done;
    }
    long end = -1;
    for (long i = (long)tail_size - 22; i >= 0; i--) {
        if (le32(tail + i) == 0x06054b50 && (size_t)i + 22 + le16(tail + i + 20) == tail_size) {
            end = i;
            break;
        }
    }
    if (end < 0) {
        goto done;
    }
    const uint8_t *eocd = tail + end;
    const uint16_t entries = le16(eocd + 10);
    const uint32_t dir_size = le32(eocd + 12), dir_offset = le32(eocd + 16);
    if (le16(eocd + 4) != 0 || le16(eocd + 6) != 0 || entries != le16(eocd + 8) || entries == 0 || entries > 4096
        || dir_offset == 0xffffffffu || (uint64_t)dir_offset + dir_size > (uint64_t)file_size) {
        goto done;
    }
    dir = malloc(dir_size ? dir_size : 1);
    if (!dir) {
        result = NWRP_ERR_MEMORY;
        goto done;
    }
    if (fseeko(f, dir_offset, SEEK_SET) != 0 || fread(dir, 1, dir_size, f) != dir_size) {
        result = NWRP_ERR_OPEN;
        goto done;
    }
    int found = 0;
    size_t at = 0;
    for (uint16_t i = 0; i < entries; i++) {
        if (at + 46 > dir_size || le32(dir + at) != 0x02014b50) {
            goto done;
        }
        const uint8_t *e = dir + at;
        const uint16_t name_length = le16(e + 28), extra_length = le16(e + 30), comment_length = le16(e + 32);
        if (at + 46 + name_length + extra_length + comment_length > dir_size) {
            goto done;
        }
        char name[256];
        const size_t copy = name_length < sizeof name - 1 ? name_length : sizeof name - 1;
        memcpy(name, e + 46, copy);
        name[copy] = 0;
        const int is_dir = name_length > 0 && e[46 + name_length - 1] == '/';
        if (!is_dir && name_length < sizeof name && has_extension(name, extensions)) {
            const uint16_t flags = le16(e + 8), method = le16(e + 10);
            const uint32_t packed = le32(e + 20), bytes = le32(e + 24), local = le32(e + 42);
            if (found++) {
                result = NWRP_ERR_MEMBER;
                goto done;
            }
            if ((flags & 0x41) != 0 || (method != 0 && method != 8 && method != 93) || packed == 0xffffffffu || bytes == 0xffffffffu || local == 0xffffffffu) {
                goto done;
            }
            memcpy(info->member, name, copy + 1);
            info->bytes = bytes;
            info->packed = packed;
            info->crc32 = le32(e + 16);
            info->method = method;
            place->local_offset = local;
        }
        at += 46u + name_length + extra_length + comment_length;
    }
    if (found != 1) {
        result = NWRP_ERR_MEMBER;
        goto done;
    }
    parse_comment(eocd + 22, le16(eocd + 20), info);
    place->file = f;
    place->file_size = (uint64_t)file_size;
    f = NULL;
    result = NWRP_OK;
done:
    free(dir);
    free(tail);
    if (f) {
        fclose(f);
    }
    return result;
}

int nwrp_inspect(const char *path, const char *extensions, nwrp_info *out) {
    member_place place = {0};
    const int result = find_member(path, extensions, out, &place);
    if (place.file) {
        fclose(place.file);
    }
    return result;
}

int nwrp_load(const char *path, const char *extensions, size_t limit, uint8_t **data, size_t *size, nwrp_info *info) {
    *data = NULL;
    *size = 0;
    member_place place = {0};
    int result = find_member(path, extensions, info, &place);
    if (result != NWRP_OK) {
        return result;
    }
    FILE *f = place.file;
    uint8_t header[30];
    uint8_t *packed = NULL, *out = NULL;
    if (info->bytes > limit) {
        result = NWRP_ERR_LIMIT;
        goto done;
    }
    result = NWRP_ERR_FORMAT;
    if (fseeko(f, (off_t)place.local_offset, SEEK_SET) != 0 || fread(header, 1, 30, f) != 30 || le32(header) != 0x04034b50) {
        goto done;
    }
    const uint64_t start = place.local_offset + 30 + le16(header + 26) + le16(header + 28);
    if (start + info->packed > place.file_size || fseeko(f, (off_t)start, SEEK_SET) != 0) {
        goto done;
    }
    packed = malloc(info->packed ? (size_t)info->packed : 1);
    out = malloc(info->bytes ? (size_t)info->bytes : 1);
    if (!packed || !out) {
        result = NWRP_ERR_MEMORY;
        goto done;
    }
    if (fread(packed, 1, (size_t)info->packed, f) != info->packed) {
        result = NWRP_ERR_OPEN;
        goto done;
    }
    result = NWRP_ERR_DAMAGED;
    if (info->method == 0) {
        if (info->packed != info->bytes) {
            goto done;
        }
        memcpy(out, packed, (size_t)info->bytes);
    } else if (info->method == 93) {
#if NW_RETRO_PACK_ZSTD
        const size_t produced = ZSTD_decompress(out, (size_t)info->bytes, packed, (size_t)info->packed);
        if (ZSTD_isError(produced) || produced != info->bytes) {
            goto done;
        }
#else
        result = NWRP_ERR_FORMAT;
        goto done;
#endif
    } else {
        z_stream z;
        memset(&z, 0, sizeof z);
        if (inflateInit2(&z, -15) != Z_OK) {
            result = NWRP_ERR_MEMORY;
            goto done;
        }
        z.next_in = packed;
        z.avail_in = (uInt)info->packed;
        z.next_out = out;
        z.avail_out = (uInt)info->bytes;
        const int status = inflate(&z, Z_FINISH);
        const uLong produced = z.total_out;
        inflateEnd(&z);
        if (status != Z_STREAM_END || produced != info->bytes) {
            goto done;
        }
    }
    if ((uint32_t)crc32(crc32(0, Z_NULL, 0), out, (uInt)info->bytes) != info->crc32) {
        goto done;
    }
    *data = out;
    *size = (size_t)info->bytes;
    out = NULL;
    result = NWRP_OK;
done:
    free(packed);
    free(out);
    fclose(f);
    return result;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

#define NWRP_STEP ((size_t)4 << 20)

static int deflate_member(const uint8_t *data, size_t size, int level, uint8_t **packed, size_t *packed_size,
                          nwrp_progress progress, void *user) {
    z_stream z;
    memset(&z, 0, sizeof z);
    if (deflateInit2(&z, level < 1 || level > 9 ? 9 : level, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY) != Z_OK) {
        return NWRP_ERR_MEMORY;
    }
    const uLong bound = deflateBound(&z, (uLong)size);
    *packed = malloc(bound);
    if (!*packed) {
        deflateEnd(&z);
        return NWRP_ERR_MEMORY;
    }
    z.next_out = *packed;
    z.avail_out = (uInt)bound;
    int status = Z_OK;
    for (size_t at = 0; status == Z_OK;) {
        const size_t step = size - at < NWRP_STEP ? size - at : NWRP_STEP;
        z.next_in = (Bytef *)(data + at);
        z.avail_in = (uInt)step;
        at += step;
        status = deflate(&z, at == size ? Z_FINISH : Z_NO_FLUSH);
        if (status == Z_OK && progress && !progress(user, at, size)) {
            status = Z_ERRNO;
        }
    }
    *packed_size = z.total_out;
    deflateEnd(&z);
    if (status != Z_STREAM_END) {
        free(*packed);
        *packed = NULL;
        return status == Z_ERRNO ? NWRP_ERR_CANCELED : NWRP_ERR_MEMORY;
    }
    return NWRP_OK;
}

#if NW_RETRO_PACK_ZSTD
static int zstd_member(const uint8_t *data, size_t size, int level, uint8_t **packed, size_t *packed_size,
                       nwrp_progress progress, void *user) {
    ZSTD_CCtx *cctx = ZSTD_createCCtx();
    if (!cctx) {
        return NWRP_ERR_MEMORY;
    }
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, level < 1 || level > 22 ? 19 : level);
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_contentSizeFlag, 1);
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_checksumFlag, 1);
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_windowLog, 27);
    const size_t bound = ZSTD_compressBound(size);
    *packed = malloc(bound);
    if (!*packed) {
        ZSTD_freeCCtx(cctx);
        return NWRP_ERR_MEMORY;
    }
    ZSTD_CCtx_setPledgedSrcSize(cctx, size);
    ZSTD_outBuffer out = { *packed, bound, 0 };
    int result = NWRP_OK;
    for (size_t at = 0; result == NWRP_OK;) {
        const size_t step = size - at < NWRP_STEP ? size - at : NWRP_STEP;
        ZSTD_inBuffer in = { data + at, step, 0 };
        const ZSTD_EndDirective mode = at + step == size ? ZSTD_e_end : ZSTD_e_continue;
        size_t left;
        do {
            left = ZSTD_compressStream2(cctx, &out, &in, mode);
        } while (!ZSTD_isError(left) && (mode == ZSTD_e_end ? left != 0 : in.pos < in.size));
        if (ZSTD_isError(left)) {
            result = NWRP_ERR_MEMORY;
            break;
        }
        at += step;
        if (at == size) {
            break;
        }
        if (progress && !progress(user, at, size)) {
            result = NWRP_ERR_CANCELED;
        }
    }
    ZSTD_freeCCtx(cctx);
    if (result != NWRP_OK) {
        free(*packed);
        *packed = NULL;
        return result;
    }
    *packed_size = out.pos;
    return NWRP_OK;
}
#endif

int nwrp_pack(const char *path, const uint8_t *data, size_t size, const char *member, const char *ext, int method, int level) {
    return nwrp_pack_progress(path, data, size, member, ext, method, level, NULL, NULL);
}

int nwrp_pack_progress(const char *path, const uint8_t *data, size_t size, const char *member, const char *ext, int method, int level,
                       nwrp_progress progress, void *user) {
    const size_t name_length = strlen(member);
    if (size >= 0xffffffffu || name_length == 0 || name_length > 255 || strlen(ext) == 0 || strlen(ext) > 15) {
        return NWRP_ERR_LIMIT;
    }
    uint8_t *packed = NULL;
    size_t packed_size = 0;
    int made;
#if NW_RETRO_PACK_ZSTD
    made = method == NWRP_ZSTD ? zstd_member(data, size, level, &packed, &packed_size, progress, user)
                               : deflate_member(data, size, level, &packed, &packed_size, progress, user);
#else
    if (method == NWRP_ZSTD) {
        return NWRP_ERR_FORMAT;
    }
    made = deflate_member(data, size, level, &packed, &packed_size, progress, user);
#endif
    if (made != NWRP_OK) {
        return made;
    }
    const int stored = packed_size >= size;
    const uint32_t crc = (uint32_t)crc32(crc32(0, Z_NULL, 0), data, (uInt)size);
    const uint32_t member_size = (uint32_t)(stored ? size : packed_size);

    char sha[65], comment[200];
    nwrp_sha256_hex(data, size, sha);
    const int comment_length = snprintf(comment, sizeof comment, "%ssha256=%s ext=%s bytes=%llu", comment_tag, sha, ext, (unsigned long long)size);

    uint8_t local[30], central[46], end[22];
    memset(local, 0, sizeof local);
    put32(local, 0x04034b50);
    const uint16_t version = !stored && method == NWRP_ZSTD ? 63 : 20;
    put16(local + 4, version);
    put16(local + 6, 0x0800);
    put16(local + 8, (uint16_t)(stored ? 0 : method == NWRP_ZSTD ? 93 : 8));
    put16(local + 10, 0);
    put16(local + 12, (1 << 5) | 1);
    put32(local + 14, crc);
    put32(local + 18, member_size);
    put32(local + 22, (uint32_t)size);
    put16(local + 26, (uint16_t)name_length);
    memset(central, 0, sizeof central);
    put32(central, 0x02014b50);
    put16(central + 4, version);
    put16(central + 6, version);
    memcpy(central + 8, local + 6, 22);
    put16(central + 28, (uint16_t)name_length);
    put32(central + 42, 0);
    const uint32_t dir_offset = (uint32_t)(30 + name_length + member_size);
    memset(end, 0, sizeof end);
    put32(end, 0x06054b50);
    put16(end + 8, 1);
    put16(end + 10, 1);
    put32(end + 12, (uint32_t)(46 + name_length));
    put32(end + 16, dir_offset);
    put16(end + 20, (uint16_t)comment_length);

    FILE *f = fopen(path, "wbx");
    if (!f) {
        free(packed);
        return NWRP_ERR_WRITE;
    }
    int ok = fwrite(local, 1, 30, f) == 30 && fwrite(member, 1, name_length, f) == name_length
          && fwrite(stored ? data : packed, 1, member_size, f) == member_size
          && fwrite(central, 1, 46, f) == 46 && fwrite(member, 1, name_length, f) == name_length
          && fwrite(end, 1, 22, f) == 22 && fwrite(comment, 1, (size_t)comment_length, f) == (size_t)comment_length;
    ok = fflush(f) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    free(packed);
    if (!ok) {
        remove(path);
        return NWRP_ERR_WRITE;
    }
    return NWRP_OK;
}
