/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NATIVE_COMPAT_APPLE_H
#define NATIVE_COMPAT_APPLE_H
#if defined(__APPLE__) && !defined(__ASSEMBLER__)

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif

#include <errno.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <semaphore.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CLOCK_MONOTONIC_COARSE CLOCK_MONOTONIC
#define TIMER_ABSTIME 1
#define st_atim st_atimespec
#define st_mtim st_mtimespec
#define st_ctim st_ctimespec

static inline int gettid(void)
{
    return (int)pthread_mach_thread_np(pthread_self());
}

static inline int nc_apple_setname(pthread_t t, const char *name)
{
    return pthread_equal(t, pthread_self()) ? pthread_setname_np(name) : 0;
}
#define pthread_setname_np(t, name) nc_apple_setname(t, name)

static inline int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t c)
{
    (void)a;
    (void)c;
    return 0;
}

static inline int pthread_getcpuclockid(pthread_t t, clockid_t *c)
{
    (void)t;
    (void)c;
    return ENOTSUP;
}

static inline int64_t nc_apple_until(const struct timespec *at, clockid_t clock)
{
    struct timespec now;
    clock_gettime(clock, &now);
    return ((int64_t)at->tv_sec - now.tv_sec) * 1000000000ll + (at->tv_nsec - now.tv_nsec);
}

static inline int nc_apple_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *at)
{
    const int64_t ns = nc_apple_until(at, CLOCK_MONOTONIC);
    if (ns <= 0) {
        return ETIMEDOUT;
    }
    const struct timespec rel = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    return pthread_cond_timedwait_relative_np(c, m, &rel);
}
#define pthread_cond_timedwait(c, m, at) nc_apple_cond_timedwait(c, m, at)

static inline int clock_nanosleep(clockid_t clock, int flags, const struct timespec *at, struct timespec *left)
{
    if (!(flags & TIMER_ABSTIME)) {
        return nanosleep(at, left) == 0 ? 0 : errno;
    }
    for (;;) {
        const int64_t ns = nc_apple_until(at, clock);
        if (ns <= 0) {
            return 0;
        }
        const struct timespec rel = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
        if (nanosleep(&rel, NULL) != 0 && errno == EINTR) {
            return EINTR;
        }
    }
}

typedef struct nc_sem_t {
    pthread_mutex_t m;
    pthread_cond_t c;
    unsigned n;
} nc_sem_t;

static inline int nc_sem_init(nc_sem_t *s, int shared, unsigned n)
{
    (void)shared;
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->c, NULL);
    s->n = n;
    return 0;
}
static inline int nc_sem_destroy(nc_sem_t *s)
{
    pthread_cond_destroy(&s->c);
    pthread_mutex_destroy(&s->m);
    return 0;
}
static inline int nc_sem_post(nc_sem_t *s)
{
    pthread_mutex_lock(&s->m);
    s->n++;
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
    return 0;
}
static inline int nc_sem_wait(nc_sem_t *s)
{
    pthread_mutex_lock(&s->m);
    while (!s->n) {
        pthread_cond_wait(&s->c, &s->m);
    }
    s->n--;
    pthread_mutex_unlock(&s->m);
    return 0;
}
static inline int nc_sem_trywait(nc_sem_t *s)
{
    pthread_mutex_lock(&s->m);
    const int r = s->n ? 0 : -1;
    if (!r) {
        s->n--;
    }
    pthread_mutex_unlock(&s->m);
    if (r) {
        errno = EAGAIN;
    }
    return r;
}
static inline int nc_sem_timedwait(nc_sem_t *s, const struct timespec *at)
{
    int r = 0;
    pthread_mutex_lock(&s->m);
    while (!s->n && !r) {
        const int64_t ns = nc_apple_until(at, CLOCK_REALTIME);
        if (ns <= 0) {
            r = ETIMEDOUT;
            break;
        }
        const struct timespec rel = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
        r = pthread_cond_timedwait_relative_np(&s->c, &s->m, &rel);
    }
    if (s->n) {
        s->n--;
        r = 0;
    }
    pthread_mutex_unlock(&s->m);
    if (r) {
        errno = r;
        return -1;
    }
    return 0;
}
#define sem_t nc_sem_t
#define sem_init nc_sem_init
#define sem_destroy nc_sem_destroy
#define sem_post nc_sem_post
#define sem_wait nc_sem_wait
#define sem_trywait nc_sem_trywait
#define sem_timedwait nc_sem_timedwait

#ifdef __cplusplus
}
#endif

#endif
#endif
