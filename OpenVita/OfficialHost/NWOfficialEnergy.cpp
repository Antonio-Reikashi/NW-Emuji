// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialEnergy.h"
#if defined(__APPLE__)
#include <pthread.h>
#endif
namespace nwvita::official {
void ThreadCPUClock::clear() {
    const std::lock_guard lock(mutex);
#if defined(__APPLE__)
    if (port!=MACH_PORT_NULL) mach_port_deallocate(mach_task_self(),port);
    port=MACH_PORT_NULL;
#endif
}
void ThreadCPUClock::bind_current() {
    const std::lock_guard lock(mutex);
#if defined(__APPLE__)
    if (port==pthread_mach_thread_np(pthread_self())) return;
    if (port!=MACH_PORT_NULL) mach_port_deallocate(mach_task_self(),port);
    port=mach_thread_self();
#endif
}
bool ThreadCPUClock::read(uint64_t &ns) {
    const std::lock_guard lock(mutex);
#if defined(__APPLE__)
    if (port==MACH_PORT_NULL) return false;
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count=THREAD_BASIC_INFO_COUNT;
    if (thread_info(port,THREAD_BASIC_INFO,reinterpret_cast<thread_info_t>(&info),&count)!=KERN_SUCCESS) return false;
    ns=(uint64_t(info.user_time.seconds)+uint64_t(info.system_time.seconds))*1000000000ull
        +(uint64_t(info.user_time.microseconds)+uint64_t(info.system_time.microseconds))*1000ull;
    return true;
#else
    (void)ns; return false;
#endif
}
}
