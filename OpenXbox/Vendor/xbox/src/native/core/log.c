/*
 * hakuX-lr native core — logging to stderr and the Android log.
 */
#include "native/core/nc.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

FILE *nc_log_file;
static long g_log_bytes;

void nc_log_line(const char *tag, const char *text)
{
    if (!nc_log_file) {
        fprintf(stderr, "%s: %s\n", tag, text);
    } else if (__atomic_fetch_add(&g_log_bytes, (long)strlen(text) + 32, __ATOMIC_RELAXED) < (4 << 20)) {
        fprintf(nc_log_file, "%s: %s\n", tag, text);
    }
}

void nc_log(const char *tag, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    nc_log_line(tag, buf);
#ifdef __ANDROID__
    __android_log_write(ANDROID_LOG_INFO, tag, buf);
#endif
}

void nc_dump_line(int fd, const char *line, size_t len)
{
    if (fd >= 0) {
        write(fd, line, len);
        return;
    }
    char tag[64] = "hakuX-lr-native";
    const char *colon = memchr(line, ':', len);
    if (colon && (size_t)(colon - line) < sizeof(tag)) {
        memcpy(tag, line, (size_t)(colon - line));
        tag[colon - line] = '\0';
        len -= (size_t)(colon - line) + 1;
        line = colon + 1;
    }
    while (len && *line == ' ') {
        line++;
        len--;
    }
    while (len && line[len - 1] == '\n') {
        len--;
    }
    nc_log(tag, "%.*s", (int)len, line);
}
