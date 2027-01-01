// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWStopRecord.h"
#include "NWDiagnostics.h"

#import <Foundation/Foundation.h>

#include <execinfo.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace {

constexpr uint32_t kMagic = 0x4E575354;
std::atomic<NWStopRecord *> g_record{nullptr};
std::atomic<uint32_t> g_taken{0};
NWStopRecord g_previous;
bool g_hasPrevious = false;

constexpr uint64_t Plain(uint64_t address) { return address & 0x00007FFFFFFFFFFFull; }

bool Take(NWStopRecord *record) { return record && record->kind == NWStopNone && g_taken.exchange(1) == 0; }

void Finish(NWStopRecord *record, NWStopKind kind) {
    record->mainThread = pthread_main_np() ? 1 : 0;
    record->stopSeconds = uint64_t(time(nullptr));
    std::atomic_signal_fence(std::memory_order_seq_cst);
    record->kind = kind;
}

void Add(NWStopRecord *record, uint64_t address) {
    if (record->frameCount < NWStopFrames && Plain(address))
        record->frames[record->frameCount++] = Plain(address);
}

void Walk(NWStopRecord *record, uint64_t frame) {
    while (record->frameCount < NWStopFrames && frame && (frame & 7) == 0) {
        uint64_t link[2] = {};
        vm_size_t got = 0;
        if (vm_read_overwrite(mach_task_self(), vm_address_t(Plain(frame)), sizeof(link), vm_address_t(link), &got) != KERN_SUCCESS || got != sizeof(link))
            return;
        Add(record, link[1]);
        if (Plain(link[0]) <= Plain(frame))
            return;
        frame = link[0];
    }
}

}

extern "C" uint64_t NWStopBootSeconds(void) {
    struct timeval boot {};
    size_t size = sizeof(boot);
    int name[2] = {CTL_KERN, KERN_BOOTTIME};
    return sysctl(name, 2, &boot, &size, nullptr, 0) == 0 ? uint64_t(boot.tv_sec) : 0;
}

extern "C" bool NWStopOpen(const char *path, uint32_t build, NWStopRecord *previous) {
    if (g_record.load())
        return false;
    const int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    NWStopRecord old{};
    const bool known = read(fd, &old, sizeof(old)) == ssize_t(sizeof(old)) && old.magic == kMagic && old.size == sizeof(old);
    if (known && previous)
        *previous = old;
    void *place = ftruncate(fd, sizeof(NWStopRecord)) == 0 ? mmap(nullptr, sizeof(NWStopRecord), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    close(fd);
    if (place == MAP_FAILED)
        return known;
    auto *record = static_cast<NWStopRecord *>(place);
    memset(record, 0, sizeof(*record));
    record->magic = kMagic;
    record->size = sizeof(*record);
    record->build = build;
    record->bootSeconds = NWStopBootSeconds();
    record->startSeconds = uint64_t(time(nullptr));
    g_taken = 0;
    g_record.store(record);
    NWStopReadImages();
    return known;
}

extern "C" void NWStopSetState(NWStopState state) {
    if (NWStopRecord *record = g_record.load())
        record->state = state;
}

extern "C" void NWStopReadImages(void) {
    NWStopRecord *record = g_record.load();
    const char *main = _dyld_get_image_name(0);
    if (!record || !main)
        return;
    const char *slash = strrchr(main, '/');
    const size_t folder = slash ? size_t(slash - main) : 0;
    uint32_t count = 0;
    for (uint32_t index = 0; index < _dyld_image_count() && count < NWStopImages; index++) {
        const char *path = _dyld_get_image_name(index);
        const auto *header = reinterpret_cast<const mach_header_64 *>(_dyld_get_image_header(index));
        if (!path || !header || !folder || strncmp(path, main, folder) != 0)
            continue;
        NWStopImage image{};
        image.base = image.end = uint64_t(header);
        const auto *command = reinterpret_cast<const load_command *>(header + 1);
        const intptr_t slide = _dyld_get_image_vmaddr_slide(index);
        for (uint32_t at = 0; at < header->ncmds; at++) {
            if (command->cmd == LC_UUID)
                memcpy(image.uuid, reinterpret_cast<const uuid_command *>(command)->uuid, sizeof(image.uuid));
            else if (command->cmd == LC_SEGMENT_64) {
                const auto *segment = reinterpret_cast<const segment_command_64 *>(command);
                if (strcmp(segment->segname, "__TEXT") == 0)
                    image.end = segment->vmaddr + uint64_t(slide) + segment->vmsize;
            }
            command = reinterpret_cast<const load_command *>(reinterpret_cast<const char *>(command) + command->cmdsize);
        }
        const char *name = strrchr(path, '/');
        strlcpy(image.name, name ? name + 1 : path, sizeof(image.name));
        record->images[count++] = image;
    }
    record->imageCount = count;
}

extern "C" void NWStopNoteSignal(int signal, const void *context) {
    NWStopRecord *record = g_record.load();
    if (!Take(record))
        return;
    record->signal = signal;
#if defined(__arm64__)
    if (context) {
        if (const auto *machine = static_cast<const ucontext_t *>(context)->uc_mcontext) {
            Add(record, uint64_t(__darwin_arm_thread_state64_get_pc(machine->__ss)));
            Add(record, uint64_t(__darwin_arm_thread_state64_get_lr(machine->__ss)));
            Walk(record, uint64_t(__darwin_arm_thread_state64_get_fp(machine->__ss)));
        }
    }
#endif
    Finish(record, NWStopSignal);
}

extern "C" void NWStopNoteException(const char *name, const uintptr_t *addresses, int count) {
    NWStopRecord *record = g_record.load();
    if (!Take(record))
        return;
    strlcpy(record->exception, name ? name : "", sizeof(record->exception));
    for (int index = 0; index < count; index++)
        Add(record, addresses[index]);
    Finish(record, NWStopException);
}

extern "C" void NWStopNoteExit(void) {
    NWStopRecord *record = g_record.load();
    if (!Take(record))
        return;
    void *addresses[NWStopFrames];
    const int count = backtrace(addresses, NWStopFrames);
    for (int index = 1; index < count; index++)
        Add(record, uint64_t(addresses[index]));
    Finish(record, NWStopExit);
}

extern "C" void NWStopClose(void) {
    if (NWStopRecord *record = g_record.exchange(nullptr))
        memset(record, 0, sizeof(*record));
}

extern "C" bool NWStopReadPrevious(NWStopRecord *out) {
    if (g_hasPrevious && out)
        *out = g_previous;
    const bool known = g_hasPrevious;
    g_hasPrevious = false;
    return known;
}

#if !NW_STOP_RECORD_HOST
__attribute__((constructor)) static void Begin() {
    @autoreleasepool {
        NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
        if (!support)
            return;
        NSString *folder = [support stringByAppendingPathComponent:@"Diagnostics"];
        [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
        const int build = [[NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleVersion"] intValue];
        g_hasPrevious = NWStopOpen([folder stringByAppendingPathComponent:@"last-run.nwst"].fileSystemRepresentation, uint32_t(std::max(build, 0)), &g_previous);
        NWDiagInstallCrashHandlers();
    }
}
#endif
