/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2013 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/kernel/kernel_flags.h"

DEFINE_bool(log_high_frequency_kernel_calls, false,
            "Log kernel calls with the kHighFrequency tag.", "Logging");
DEFINE_uint32(
    guest_scheduler_quantum_us, 1000,
    "Cooperative-scheduler timeslice in microseconds. A guest fiber running "
    "this long yields at its next JIT safepoint so co-resident fibers on the "
    "same dispatch thread make progress. Lower is fairer but switches more.",
    "Kernel");
DEFINE_bool(pause_rest, true,
            "While the guest is paused, the scheduler watchdog, the GPU command "
            "thread, the vblank thread and the audio pump wait for the end of "
            "the pause instead of polling.",
            "Kernel");
DEFINE_bool(guest_scheduler_shared_timer, true,
            "With a timeslice of 1 ms the scheduler's watchdog runs on the timer "
            "that updates the kernel's time stamps every millisecond, not on a "
            "thread of its own.",
            "Kernel");
