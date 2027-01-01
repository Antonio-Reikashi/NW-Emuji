// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "entries.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace nwvk {
namespace {

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice, const char* name) { return FindFunction(name); }
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance, const char* name) { return FindFunction(name); }

struct Command {
    std::string_view name;
    PFN_vkVoidFunction function;
};

const std::vector<Command>& Commands() {
    static const auto* sorted = [] {
        auto* list = new std::vector<Command>{
            {"vkGetInstanceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(GetInstanceProcAddr)},
            {"vkGetDeviceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(GetDeviceProcAddr)},
#define NW_ENTRY(name) {#name, reinterpret_cast<PFN_vkVoidFunction>(name)},
#define NW_ALIAS(name, target) {#name, reinterpret_cast<PFN_vkVoidFunction>(target)},
#include "entries.inc"
#undef NW_ENTRY
#undef NW_ALIAS
        };
        std::ranges::sort(*list, {}, &Command::name);
        return list;
    }();
    return *sorted;
}

}

PFN_vkVoidFunction FindFunction(const char* name) noexcept {
    const auto& commands = Commands();
    const auto it = std::ranges::lower_bound(commands, std::string_view{name}, {}, &Command::name);
    return it != commands.end() && it->name == name ? it->function : nullptr;
}

}

#define NW_EXPORT extern "C" __attribute__((visibility("default")))

static PFN_vkVoidFunction Lookup(const char* name) noexcept {
    if (@available(macOS 26.0, iOS 26.0, *)) return nwvk::FindFunction(name);
    return nullptr;
}

NW_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL nwvkGetInstanceProcAddr(VkInstance, const char* name) {
    return Lookup(name);
}

#ifdef NWVK_SHARED
NW_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance, const char* name) {
    return Lookup(name);
}

NW_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance, const char* name) {
    return Lookup(name);
}

NW_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t* version) {
    *version = std::min(*version, 5u);
    return VK_SUCCESS;
}
#endif
