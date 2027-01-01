// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstddef>
#include <new>

extern "C" void *nw64_malloc(std::size_t size);
extern "C" void nw64_free(void *p);
extern "C" void nw64_stop(void) __attribute__((noreturn));

static void *get(std::size_t size)
{
    void *p = nw64_malloc(size);
    if (!p) {
        nw64_stop();
    }
    return p;
}

void *operator new(std::size_t size) { return get(size); }
void *operator new[](std::size_t size) { return get(size); }
void operator delete(void *p) noexcept { nw64_free(p); }
void operator delete[](void *p) noexcept { nw64_free(p); }
void operator delete(void *p, std::size_t) noexcept { nw64_free(p); }
void operator delete[](void *p, std::size_t) noexcept { nw64_free(p); }
