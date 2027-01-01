// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialGraphics.h"
#include "NWOfficialThermal.h"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <pthread.h>
namespace nwvita::graphics {
float get_effective_resolution() noexcept {return effective_resolution.load();}
void set_thermal_limit(bool value,bool protection) noexcept {thermal_limit=value;thermal_protection=protection;}
void set_thermal_override(int value) noexcept {thermal_override=value;}
int get_thermal_override() noexcept {return thermal_override.load();}
int thermal_state() noexcept {
    const int override=thermal_override.load(std::memory_order_relaxed);
    return override>=0?override:int(NSProcessInfo.processInfo.thermalState);
}
bool can_compile() noexcept {
    const bool preparing=progress.active.load(std::memory_order_relaxed);
    if(preparing && progress.skip.load(std::memory_order_relaxed))return false;
    return !progress.suspended.load(std::memory_order_relaxed)
        && !session_paused.load(std::memory_order_relaxed) && (preparing || nwvita::official::thermal_preparation_allowed(thermal_state(),thermal_protection.load()));
}
unsigned preparation_workers() noexcept {
    const NSUInteger cores=NSProcessInfo.processInfo.activeProcessorCount;
    if(thermal_state()>=int(NSProcessInfoThermalStateSerious) || cores<3)return 1;
    return unsigned(std::min<NSUInteger>(cores-1,4));
}
void utility_thread() noexcept {pthread_set_qos_class_self_np(thermal_limit.load()?QOS_CLASS_BACKGROUND:QOS_CLASS_UTILITY,0);}
}
