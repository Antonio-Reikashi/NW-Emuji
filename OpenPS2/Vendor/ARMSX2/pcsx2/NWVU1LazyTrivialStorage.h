// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <optional>
#include <type_traits>

#ifndef NW_NOJIT_VU1_BORROW_RAW_STORAGE
#define NW_NOJIT_VU1_BORROW_RAW_STORAGE 0
#endif

namespace NWVU1LazyTrivialStorage {
template<class T>
union RawStorage final {
    static_assert(std::is_trivially_copyable_v<T>, "raw metadata storage requires trivially copyable T");
    static_assert(std::is_trivially_destructible_v<T>, "raw metadata storage requires trivially destructible T");
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>, "raw metadata storage requires unqualified T");
    T value;
    RawStorage() noexcept {}
    ~RawStorage() = default;
    RawStorage(const RawStorage&) = delete;
    RawStorage& operator=(const RawStorage&) = delete;

    T& emplace() {
        return *std::construct_at(std::addressof(value));
    }
    T& operator*() noexcept { return value; }
    const T& operator*() const noexcept { return value; }
};

#if NW_NOJIT_VU1_BORROW_RAW_STORAGE
template<class T> using Storage = RawStorage<T>;
#else
template<class T> using Storage = std::optional<T>;
#endif
}
