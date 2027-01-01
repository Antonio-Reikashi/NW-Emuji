// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialCPUProfile.h"
#ifndef NWVITA_CPU_PGO_GENERATE
#define NWVITA_CPU_PGO_GENERATE 0
#endif

#if NWVITA_CPU_PGO_GENERATE
#ifndef __LLVM_INSTR_PROFILE_GENERATE
#error CPU training control must be compiled with real profiling APIs in the Engine image
#endif
#include <profile/instr_prof_interface.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
char retained_filename[4096]{};
bool armed = false;
bool attempted = false;
}
#endif

namespace nwvita::cpu_profile {
__attribute__((no_profile_instrument_function))
void arm_after_start() noexcept {
#if NWVITA_CPU_PGO_GENERATE
    if (armed || attempted) return;
    const char* path = std::getenv("LLVM_PROFILE_FILE");
    const auto length = path ? ::strnlen(path, sizeof(retained_filename)) : 0;
    bool valid = length && length < sizeof(retained_filename) && path[0] == '/'
        && std::strstr(path, "/Documents/NWCPUProfiles/")
        && !std::strstr(path, "/../") && !std::strstr(path, "/./");
    for (size_t i = 0; valid && i < length; ++i)
        valid = static_cast<unsigned char>(path[i]) >= 32 && path[i] != 127;
    if (!valid) {
        std::fprintf(stderr, "OfficialCPU.PGO {\"armed\":false,\"reason\":\"invalid training path\"}\n");
        return;
    }
    std::memcpy(retained_filename, path, length + 1);
    __llvm_profile_set_filename(retained_filename);
    armed = true;
    std::fprintf(stderr, "OfficialCPU.PGO {\"armed\":true,\"mode\":\"generate\"}\n");
#endif
}

__attribute__((no_profile_instrument_function))
void dump_after_stop() noexcept {
#if NWVITA_CPU_PGO_GENERATE
    if (!armed || attempted) return;
    attempted = true;
    armed = false;
    const int result = __llvm_profile_dump();
    std::fprintf(stderr,
        "OfficialCPU.PGO {\"dumped\":%s,\"result\":%d,\"fullStop\":true}\n",
        result == 0 ? "true" : "false", result);
#endif
}
}
