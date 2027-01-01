// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NWExitGuard.h"
#include "NWStopRecord.h"

#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>

namespace {

std::atomic<pthread_t> g_exiting_thread{nullptr};
std::atomic<void (*)(void)> g_engine_stop{nullptr};

bool Enabled() {
#if NW_EXIT_GUARD_TOGGLE
  return getenv("NW_EXIT_GUARD_OFF") == nullptr;
#else
  return true;
#endif
}

void Put(int fd, const char* text) {
  if (fd >= 0 && text) {
    (void)write(fd, text, strlen(text));
  }
}

void RecordCaller() {
  const char* home = getenv("HOME");
  if (!home) {
    return;
  }
  char path[1024];
  snprintf(path, sizeof(path), "%s/Library/Application Support", home);
  mkdir(path, 0755);
  snprintf(path, sizeof(path), "%s/Library/Application Support/Diagnostics", home);
  mkdir(path, 0755);
  snprintf(path, sizeof(path), "%s/Library/Application Support/Diagnostics/exit-caller.txt", home);
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  char line[512];
  char name[64] = {};
  pthread_getname_np(pthread_self(), name, sizeof(name));
  snprintf(line, sizeof(line), "%ld\t%s\n", static_cast<long>(time(nullptr)), name[0] ? name : "-");
  Put(fd, line);
#if NW_EXIT_GUARD_TOGGLE
  Put(STDERR_FILENO, "exit() called from thread ");
  Put(STDERR_FILENO, line + strcspn(line, "\t") + 1);
#endif
  void* frames[40];
  int count = backtrace(frames, 40);
  for (int i = 1; i < count; ++i) {
    Dl_info info{};
    const char* image = "?";
    unsigned long offset = 0;
    if (dladdr(frames[i], &info)) {
      if (info.dli_fname) {
        const char* slash = strrchr(info.dli_fname, '/');
        image = slash ? slash + 1 : info.dli_fname;
      }
      if (info.dli_fbase) {
        offset = static_cast<unsigned long>(static_cast<const char*>(frames[i]) - static_cast<const char*>(info.dli_fbase));
      }
    }
    snprintf(line, sizeof(line), "%s\t+%lx\n", image, offset);
    Put(fd, line);
#if NW_EXIT_GUARD_TOGGLE
    Put(STDERR_FILENO, "  ");
    Put(STDERR_FILENO, line);
#endif
  }
  if (fd >= 0) {
    close(fd);
  }
}

void EndProcess() {
  pthread_t self = pthread_self();
  pthread_t expected = nullptr;
  if (!g_exiting_thread.compare_exchange_strong(expected, self) && !pthread_equal(expected, self)) {
    for (;;) {
      pause();
    }
  }
  NWStopNoteExit();
  RecordCaller();
  if (void (*stop)(void) = g_engine_stop.exchange(nullptr)) {
    stop();
  }
  fflush(nullptr);
  _exit(0);
}

__attribute__((constructor)) void Install() {
  if (Enabled()) {
    atexit(EndProcess);
  }
}

}

void NWExitGuardRearm(void) {
  if (Enabled()) {
    atexit(EndProcess);
  }
}

void NWExitGuardSetEngineStop(void (*stop)(void)) {
  g_engine_stop.store(stop);
}
