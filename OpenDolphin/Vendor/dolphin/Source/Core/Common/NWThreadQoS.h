// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <cstdlib>

#if defined(__APPLE__)
#include <pthread/qos.h>
#endif

namespace NWThreadQoS
{
enum class Role
{
  Emulation,
  Support,
};

inline std::atomic<bool> g_enabled{[] {
  const char* e = std::getenv("NW_THREAD_QOS");
  return !(e && e[0] == '0');
}()};

inline void Apply(Role role)
{
#if defined(__APPLE__)
  if (!g_enabled.load(std::memory_order_relaxed))
    return;
  pthread_set_qos_class_self_np(
      role == Role::Emulation ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_USER_INITIATED, 0);
#endif
}
}
