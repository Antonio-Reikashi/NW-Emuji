// SPDX-License-Identifier: MPL-2.0
#pragma once
#if defined(__APPLE__) && defined(__cplusplus)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include <boost/predef/os.h>
#undef BOOST_OS_MACOS
#define BOOST_OS_MACOS BOOST_VERSION_NUMBER(10, 0, 0)
#undef BOOST_OS_IOS
#define BOOST_OS_IOS BOOST_VERSION_NUMBER_NOT_AVAILABLE
#endif
#endif
