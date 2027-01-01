// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWSigningCaps.h"

#include <CoreFoundation/CoreFoundation.h>
#include <TargetConditionals.h>
#include <cstring>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#if TARGET_OS_IPHONE
#include <os/proc.h>
#endif

namespace {

constexpr uint32_t kSuperBlob = 0xfade0cc0u;
constexpr uint32_t kEntitlementsXML = 0xfade7171u;
constexpr uint32_t kSlotEntitlements = 5;
constexpr uint32_t kMaxCommands = 1u << 20;
constexpr uint32_t kMaxBlob = 1u << 20;

uint32_t BE32(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

class File {
public:
    explicit File(const char *path) : fd_(open(path, O_RDONLY | O_CLOEXEC)) {}
    ~File() {
        if (fd_ >= 0) close(fd_);
    }
    bool Read(uint64_t at, size_t size, std::vector<uint8_t> &out) const {
        out.resize(size);
        size_t done = 0;
        while (fd_ >= 0 && done < size) {
            const ssize_t n = pread(fd_, out.data() + done, size - done, off_t(at + done));
            if (n <= 0) return false;
            done += size_t(n);
        }
        return fd_ >= 0;
    }

private:
    int fd_;
};

bool SliceOffset(const File &f, uint64_t &slice) {
    slice = 0;
    std::vector<uint8_t> head;
    if (!f.Read(0, 8, head)) return false;
    if (BE32(head.data()) != FAT_MAGIC) return true;
    const uint32_t count = BE32(head.data() + 4);
    std::vector<uint8_t> arch;
    for (uint32_t i = 0; i < count && i < 16; ++i) {
        if (!f.Read(8 + uint64_t(i) * sizeof(fat_arch), sizeof(fat_arch), arch)) return false;
        if (BE32(arch.data()) == uint32_t(CPU_TYPE_ARM64)) {
            slice = BE32(arch.data() + 8);
            return true;
        }
    }
    return false;
}

CFDataRef EntitlementsXML(const char *path) {
    File f(path);
    uint64_t slice = 0;
    std::vector<uint8_t> buffer;
    if (!SliceOffset(f, slice) || !f.Read(slice, sizeof(mach_header_64), buffer)) return nullptr;
    mach_header_64 header;
    memcpy(&header, buffer.data(), sizeof(header));
    if (header.magic != MH_MAGIC_64 || header.sizeofcmds > kMaxCommands) return nullptr;
    std::vector<uint8_t> commands;
    if (!f.Read(slice + sizeof(header), header.sizeofcmds, commands)) return nullptr;
    size_t at = 0;
    for (uint32_t i = 0; i < header.ncmds && at + sizeof(load_command) <= commands.size(); ++i) {
        load_command lc;
        memcpy(&lc, commands.data() + at, sizeof(lc));
        if (lc.cmd == LC_CODE_SIGNATURE && at + sizeof(linkedit_data_command) <= commands.size()) {
            linkedit_data_command sig;
            memcpy(&sig, commands.data() + at, sizeof(sig));
            const uint64_t blob = slice + sig.dataoff;
            if (!f.Read(blob, 12, buffer) || BE32(buffer.data()) != kSuperBlob) return nullptr;
            const uint32_t count = BE32(buffer.data() + 8);
            if (count > 64 || !f.Read(blob + 12, size_t(count) * 8, buffer)) return nullptr;
            for (uint32_t k = 0; k < count; ++k) {
                if (BE32(buffer.data() + k * 8) != kSlotEntitlements) continue;
                const uint64_t entry = blob + BE32(buffer.data() + k * 8 + 4);
                std::vector<uint8_t> entryHead;
                if (!f.Read(entry, 8, entryHead) || BE32(entryHead.data()) != kEntitlementsXML) return nullptr;
                const uint32_t length = BE32(entryHead.data() + 4);
                if (length < 8 || length > kMaxBlob || !f.Read(entry + 8, length - 8, buffer)) return nullptr;
                return CFDataCreate(nullptr, buffer.data(), CFIndex(buffer.size()));
            }
            return nullptr;
        }
        if (lc.cmdsize == 0) return nullptr;
        at += lc.cmdsize;
    }
    return nullptr;
}

CFDictionaryRef Entitlements(const char *path) {
    char own[4096];
    if (!path) {
        uint32_t size = sizeof(own);
        if (_NSGetExecutablePath(own, &size) != 0) return nullptr;
        path = own;
    }
    CFDataRef xml = EntitlementsXML(path);
    if (!xml) return nullptr;
    CFPropertyListRef plist = CFPropertyListCreateWithData(nullptr, xml, kCFPropertyListImmutable, nullptr, nullptr);
    CFRelease(xml);
    if (plist && CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
        CFRelease(plist);
        return nullptr;
    }
    return CFDictionaryRef(plist);
}

bool Flag(CFDictionaryRef dict, CFStringRef key) {
    const void *value = CFDictionaryGetValue(dict, key);
    return value && CFGetTypeID(value) == CFBooleanGetTypeID() && CFBooleanGetValue(CFBooleanRef(value));
}

[[maybe_unused]] uint64_t Footprint() {
    task_vm_info_data_t info = {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&info), &count) != KERN_SUCCESS) return 0;
    return info.phys_footprint;
}

uint64_t LargestReservation() {
    for (uint64_t gib = 64; gib >= 1; gib /= 2) {
        const size_t size = size_t(gib) << 30;
        void *p = mmap(nullptr, size, PROT_NONE, MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
        if (p != MAP_FAILED) {
            munmap(p, size);
            return uint64_t(size);
        }
    }
    return 0;
}

}

extern "C" char *NWSigningAppGroup(void) {
    CFDictionaryRef dict = Entitlements(nullptr);
    if (!dict) return nullptr;
    char *result = nullptr;
    const void *groups = CFDictionaryGetValue(dict, CFSTR("com.apple.security.application-groups"));
    if (groups && CFGetTypeID(groups) == CFArrayGetTypeID() && CFArrayGetCount(CFArrayRef(groups)) > 0) {
        const void *first = CFArrayGetValueAtIndex(CFArrayRef(groups), 0);
        char name[512];
        if (CFGetTypeID(first) == CFStringGetTypeID() &&
            CFStringGetCString(CFStringRef(first), name, sizeof(name), kCFStringEncodingUTF8))
            result = strdup(name);
    }
    CFRelease(dict);
    return result;
}

extern "C" NWSigningCaps NWReadSigningCaps(const char *executablePath) {
    NWSigningCaps caps = {};
    if (CFDictionaryRef dict = Entitlements(executablePath)) {
        caps.signatureRead = true;
        caps.getTaskAllow = Flag(dict, CFSTR("get-task-allow"));
        caps.increasedMemoryLimit = Flag(dict, CFSTR("com.apple.developer.kernel.increased-memory-limit"));
        caps.extendedVirtualAddressing = Flag(dict, CFSTR("com.apple.developer.kernel.extended-virtual-addressing"));
        CFRelease(dict);
    }
#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
    const uint64_t left = os_proc_available_memory();
    caps.memoryLimitBytes = left ? left + Footprint() : 0;
#endif
    caps.largestReservation = LargestReservation();
    return caps;
}
