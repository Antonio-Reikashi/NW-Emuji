// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace nwvita::official {
using PackageCancelQuery = bool (*)(void *context);
bool package_cancel_requested() noexcept;
class PackageCancellationScope {
    PackageCancelQuery previous_query;
    void *previous_context;
public:
    PackageCancellationScope(PackageCancelQuery, void *context) noexcept;
    ~PackageCancellationScope();
    PackageCancellationScope(const PackageCancellationScope &) = delete;
    PackageCancellationScope &operator=(const PackageCancellationScope &) = delete;
};
}
