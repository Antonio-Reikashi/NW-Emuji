// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>

namespace NWVU1OwnedContext
{
namespace detail
{
inline std::atomic<std::uintptr_t> owner{0};
static_assert(std::atomic<std::uintptr_t>::is_always_lock_free);
inline thread_local unsigned depth = 0;
inline thread_local unsigned char identity;
}

inline bool HeldByCurrentThread() noexcept { return detail::depth != 0; }

class Lease final
{
public:
    Lease() noexcept
    {
        const auto token = reinterpret_cast<std::uintptr_t>(&detail::identity);
        std::uintptr_t expected = 0;
        if (detail::owner.compare_exchange_strong(expected, token,
                std::memory_order_acquire, std::memory_order_relaxed))
        {
            detail::depth = 1;
            admitted = true;
        }
        else if (expected == token && detail::depth != 0)
        {
            ++detail::depth;
            admitted = true;
        }
    }
    ~Lease()
    {
        if (admitted && --detail::depth == 0)
            detail::owner.store(0, std::memory_order_release);
    }
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    bool IsAdmitted() const noexcept { return admitted; }
private:
    bool admitted = false;
};
}
