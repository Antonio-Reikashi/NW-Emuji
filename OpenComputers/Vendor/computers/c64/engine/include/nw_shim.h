// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_C64_SHIM_H
#define NW_C64_SHIM_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void *nw64_malloc(size_t size);
void *nw64_calloc(size_t count, size_t size);
void *nw64_realloc(void *p, size_t size);
void nw64_free(void *p);
char *nw64_strdup(const char *s);
FILE *nw64_fopen(const char *name, const char *mode);
int nw64_fclose(FILE *f);
void nw64_stop(void) __attribute__((noreturn));
time_t nw64_time(time_t *out);
int nw64_rand(void);
void nw64_srand(unsigned seed);
int nw64_quiet(const char *format, ...) __attribute__((format(printf, 1, 2)));
int nw64_fquiet(FILE *f, const char *format, ...) __attribute__((format(printf, 2, 3)));

#ifndef NW_SHIM_IMPLEMENTATION
#define malloc(n) nw64_malloc(n)
#define calloc(c, n) nw64_calloc(c, n)
#define realloc(p, n) nw64_realloc(p, n)
#define free(p) nw64_free(p)
#undef strdup
#define strdup(s) nw64_strdup(s)
#define fopen(n, m) nw64_fopen(n, m)
#define fclose(f) nw64_fclose(f)
#define setmode nw64_setmode
#define exit(c) nw64_stop()
#define _exit(c) nw64_stop()
#define abort() nw64_stop()
#define time(p) nw64_time(p)
#define localtime(p) gmtime(p)
#define mktime(p) timegm(p)
#define printf(...) nw64_quiet(__VA_ARGS__)
#define perror(s) nw64_quiet("%s", s)
#define puts(s) nw64_quiet("%s", s)
#define putchar(c) nw64_quiet("%d", c)
#define getenv(s) ((char *)0)
#define system(s) (-1)
#define atexit(f) (0)
#define rand() nw64_rand()
#define srand(s) nw64_srand(s)
#define fprintf(f, ...) nw64_fquiet(f, __VA_ARGS__)
#endif

#endif
