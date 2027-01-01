// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialPackageCancellation.h"
namespace nwvita::official {
namespace {
thread_local PackageCancelQuery cancellation_query = nullptr;
thread_local void *cancellation_context = nullptr;
}
bool package_cancel_requested() noexcept {
    if (!cancellation_query) return false;
    try { return cancellation_query(cancellation_context); }
    catch (...) { return true; }
}
PackageCancellationScope::PackageCancellationScope(PackageCancelQuery query, void *context) noexcept
    : previous_query(cancellation_query), previous_context(cancellation_context) {
    cancellation_query = query; cancellation_context = context;
}
PackageCancellationScope::~PackageCancellationScope() {
    cancellation_query = previous_query; cancellation_context = previous_context;
}
}
