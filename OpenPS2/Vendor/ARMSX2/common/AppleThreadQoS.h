// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifndef NW_APPLE_THREAD_QOS
#define NW_APPLE_THREAD_QOS 0
#endif

#if defined(__APPLE__) && NW_APPLE_THREAD_QOS
#include <cstdio>
#include <pthread.h>
#include <pthread/qos.h>
#endif

namespace NWAppleThreadQoS
{
enum class Role { EE, VU1, GS, IOP };

#if defined(__APPLE__) && NW_APPLE_THREAD_QOS
struct Observation
{
	qos_class_t requested;
	qos_class_t reported;
	int relative;
	int set_result;
	int get_result;
};

inline qos_class_t RequestedClass(Role role)
{
#if defined(NW_APPLE_CORE_QOS_USER_INITIATED) && NW_APPLE_CORE_QOS_USER_INITIATED
	if (role != Role::GS)
		return QOS_CLASS_USER_INITIATED;
#endif
#if defined(NW_APPLE_GS_QOS_USER_INITIATED) && NW_APPLE_GS_QOS_USER_INITIATED
	return role == Role::GS ? QOS_CLASS_USER_INITIATED : QOS_CLASS_USER_INTERACTIVE;
#else
	return role == Role::GS ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INTERACTIVE;
#endif
}

inline Observation ApplyCurrent(Role role)
{
	Observation result{RequestedClass(role), QOS_CLASS_UNSPECIFIED, 0, 0, 0};
	result.set_result = pthread_set_qos_class_self_np(result.requested, 0);
	result.get_result = pthread_get_qos_class_np(pthread_self(), &result.reported, &result.relative);
	const char* name = role == Role::EE ? "EE" : role == Role::VU1 ? "VU1" : role == Role::IOP ? "IOP" : "GS";
	std::fprintf(stderr,
		"@@NW_THREAD_QOS@@ role=%s requested=%u set_rc=%d reported=%u relative=%d get_rc=%d\n",
		name, static_cast<unsigned>(result.requested), result.set_result,
		static_cast<unsigned>(result.reported), result.relative, result.get_result);
	return result;
}
#else
inline void ApplyCurrent(Role) {}
#endif
}
