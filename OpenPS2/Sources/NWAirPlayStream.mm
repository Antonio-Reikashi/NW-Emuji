// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#import "NWAirPlayStream.h"
#import "NWPSPEngine.h"
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <mach/mach_time.h>
#import <objc/runtime.h>
#import <os/lock.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <mach/mach.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

extern "C" void NWPS2SetAudioTap(void (*tap)(float *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime));

namespace {
constexpr uint32_t kStreamRate = 48000;
constexpr uint32_t kRingFrames = kStreamRate * 2;
float gRing[kRingFrames * 2];
os_unfair_lock gAudioLock = OS_UNFAIR_LOCK_INIT;
uint64_t gWritten = 0, gRead = 0, gPushed = 0;
double gWriteEnd = 0;
double gSourceRate = 0, gPhase = 0;
float gPrevious[2] = {0, 0};
std::atomic<bool> gCapture{false}, gMute{false};

double HostSeconds(uint64_t hostTime) {
    static mach_timebase_info_data_t base = [] { mach_timebase_info_data_t info; mach_timebase_info(&info); return info; }();
    return double(hostTime) * double(base.numer) / double(base.denom) / 1e9;
}

inline void WriteFrame(float left, float right) {
    const uint32_t index = uint32_t(gWritten % kRingFrames) * 2;
    gRing[index] = left; gRing[index + 1] = right;
    gWritten++;
    if (gWritten - gRead > kRingFrames) gRead = gWritten - kRingFrames;
}

template <typename Read>
void Push(uint32_t frames, uint32_t rate, uint64_t hostTime, Read read) {
    if (!frames || !rate) return;
    const double start = hostTime ? HostSeconds(hostTime) : CACurrentMediaTime();
    os_unfair_lock_lock(&gAudioLock);
    if (double(rate) != gSourceRate) { gSourceRate = rate; gPhase = 0; gPrevious[0] = gPrevious[1] = 0; }
    if (rate == kStreamRate) {
        for (uint32_t i = 0; i < frames; i++) { float l, r; read(i, l, r); WriteFrame(l, r); }
    } else {
        const double step = double(rate) / double(kStreamRate);
        double t = gPhase;
        while (t < double(frames)) {
            const uint32_t i = uint32_t(t);
            const float f = float(t - i);
            float al, ar, bl, br;
            if (i == 0) { al = gPrevious[0]; ar = gPrevious[1]; } else { read(i - 1, al, ar); }
            read(i, bl, br);
            WriteFrame(al + (bl - al) * f, ar + (br - ar) * f);
            t += step;
        }
        gPhase = t - double(frames);
        read(frames - 1, gPrevious[0], gPrevious[1]);
    }
    gPushed += frames;
    gWriteEnd = start + double(frames) / double(rate);
    os_unfair_lock_unlock(&gAudioLock);
}
}


namespace songtap {
constexpr uint32_t kRate = 48000;
constexpr uint32_t kRingFrames = kRate * 4;
constexpr uint64_t kGuard = kRate / 2;
constexpr uint32_t kSources = 16;
float gRing[kRingFrames];
os_unfair_lock gLock = OS_UNFAIR_LOCK_INIT;
uint64_t gRead = 0, gHead = 0, gTick = 0;
uint32_t gSeen = 0;
std::atomic<bool> gActive{false};

struct Source { const void *key; uint64_t cursor, tick; double rate, phase; float previous; };
Source gSources[kSources];
uint32_t gSourceCount = 0;

Source &Find(const void *key) {
    for (uint32_t i = 0; i < gSourceCount; i++) if (gSources[i].key == key) return gSources[i];
    uint32_t slot = gSourceCount;
    if (gSourceCount < kSources) gSourceCount++;
    else { slot = 0; for (uint32_t i = 1; i < kSources; i++) if (gSources[i].tick < gSources[slot].tick) slot = i; }
    gSources[slot] = {key, gHead, 0, 0, 0, 0};
    gSeen++;
    return gSources[slot];
}

inline void Mix(Source &source, float value) {
    if (source.cursor < gRead) source.cursor = gHead;
    if (source.cursor >= gRead + kRingFrames) {
        const uint64_t target = source.cursor - kRingFrames + 1;
        while (gRead < target) gRing[gRead++ % kRingFrames] = 0;
    }
    gRing[source.cursor % kRingFrames] += value;
    if (++source.cursor > gHead) gHead = source.cursor;
}

void Reset() {
    os_unfair_lock_lock(&gLock);
    std::memset(gRing, 0, sizeof(gRing));
    gRead = gHead = gTick = 0; gSeen = 0; gSourceCount = 0;
    os_unfair_lock_unlock(&gLock);
}

template <typename Read>
void Push(const void *key, uint32_t frames, uint32_t rate, Read read) {
    if (!frames || !rate || !gActive.load(std::memory_order_relaxed)) return;
    os_unfair_lock_lock(&gLock);
    Source &source = Find(key);
    source.tick = ++gTick;
    if (double(rate) != source.rate) { source.rate = rate; source.phase = 0; source.previous = 0; }
    if (rate == kRate) {
        for (uint32_t i = 0; i < frames; i++) Mix(source, read(i));
    } else {
        const double step = double(rate) / double(kRate);
        double t = source.phase;
        while (t < double(frames)) {
            const uint32_t i = uint32_t(t);
            const float f = float(t - i);
            const float a = i == 0 ? source.previous : read(i - 1);
            Mix(source, a + (read(i) - a) * f);
            t += step;
        }
        source.phase = t - double(frames);
        source.previous = read(frames - 1);
    }
    os_unfair_lock_unlock(&gLock);
}

float Sample(const AudioStreamBasicDescription &format, const void *data, uint64_t index) {
    const bool isFloat = format.mFormatFlags & kAudioFormatFlagIsFloat;
    switch (format.mBitsPerChannel) {
    case 32: return isFloat ? static_cast<const float *>(data)[index] : float(static_cast<const int32_t *>(data)[index]) / 2147483648.0f;
    case 16: return float(static_cast<const int16_t *>(data)[index]) / 32768.0f;
    default: return 0;
    }
}

bool Usable(const AudioStreamBasicDescription &format) {
    return format.mFormatID == kAudioFormatLinearPCM && format.mSampleRate > 0 && format.mChannelsPerFrame > 0 &&
           (format.mBitsPerChannel == 16 || format.mBitsPerChannel == 32);
}

void PushList(const void *key, const AudioStreamBasicDescription &format, uint32_t frames, const AudioBufferList *list) {
    if (!Usable(format) || !list || !list->mNumberBuffers || !frames) return;
    const uint32_t bytes = format.mBitsPerChannel / 8;
    if (format.mFormatFlags & kAudioFormatFlagIsNonInterleaved) {
        const uint32_t count = std::min<uint32_t>(list->mNumberBuffers, 2);
        for (uint32_t c = 0; c < count; c++) if (!list->mBuffers[c].mData || list->mBuffers[c].mDataByteSize < frames * bytes) return;
        Push(key, frames, uint32_t(format.mSampleRate), [&](uint32_t i) {
            float sum = 0;
            for (uint32_t c = 0; c < count; c++) sum += Sample(format, list->mBuffers[c].mData, i);
            return sum / float(count);
        });
    } else {
        const AudioBuffer &buffer = list->mBuffers[0];
        const uint32_t channels = format.mChannelsPerFrame;
        if (!buffer.mData || buffer.mDataByteSize < frames * channels * bytes) return;
        const uint32_t used = std::min<uint32_t>(channels, 2);
        Push(key, frames, uint32_t(format.mSampleRate), [&](uint32_t i) {
            float sum = 0;
            for (uint32_t c = 0; c < used; c++) sum += Sample(format, buffer.mData, uint64_t(i) * channels + c);
            return sum / float(used);
        });
    }
}

struct UnitFormat { AudioUnit unit; AudioStreamBasicDescription input, output; };
UnitFormat gUnits[8];
uint32_t gNextUnit = 0;
os_unfair_lock gUnitLock = OS_UNFAIR_LOCK_INIT;

OSStatus Notify(void *refCon, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *, UInt32 bus, UInt32 frames, AudioBufferList *data) {
    if (!(*flags & kAudioUnitRenderAction_PostRender) || bus != 0 || !data || !data->mNumberBuffers || !gActive.load(std::memory_order_relaxed)) return noErr;
    AudioStreamBasicDescription input{}, output{};
    bool found = false;
    os_unfair_lock_lock(&gUnitLock);
    for (const UnitFormat &entry : gUnits) {
        if (entry.unit == static_cast<AudioUnit>(refCon)) { input = entry.input; output = entry.output; found = true; break; }
    }
    os_unfair_lock_unlock(&gUnitLock);
    if (!found) return noErr;
    auto fits = [&](const AudioStreamBasicDescription &format) {
        if (!Usable(format)) return false;
        const bool planar = format.mFormatFlags & kAudioFormatFlagIsNonInterleaved;
        const uint32_t expected = frames * (format.mBitsPerChannel / 8) * (planar ? 1 : format.mChannelsPerFrame);
        return data->mBuffers[0].mDataByteSize == expected;
    };
    if (fits(input)) PushList(refCon, input, frames, data);
    else if (fits(output)) PushList(refCon, output, frames, data);
    return noErr;
}

OSStatus UnitStart(AudioUnit unit) {
    const OSStatus status = AudioOutputUnitStart(unit);
    if (status != noErr || !unit) return status;
    UnitFormat entry{unit, {}, {}};
    UInt32 size = sizeof(AudioStreamBasicDescription);
    AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &entry.input, &size);
    size = sizeof(AudioStreamBasicDescription);
    AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &entry.output, &size);
    os_unfair_lock_lock(&gUnitLock);
    uint32_t slot = gNextUnit;
    for (uint32_t i = 0; i < 8; i++) if (gUnits[i].unit == unit) { slot = i; break; }
    if (slot == gNextUnit) gNextUnit = (gNextUnit + 1) % 8;
    gUnits[slot] = entry;
    os_unfair_lock_unlock(&gUnitLock);
    AudioUnitRemoveRenderNotify(unit, Notify, unit);
    AudioUnitAddRenderNotify(unit, Notify, unit);
    return status;
}

OSStatus QueueEnqueue(AudioQueueRef queue, AudioQueueBufferRef buffer, UInt32 packets, const AudioStreamPacketDescription *descriptions) {
    if (gActive.load(std::memory_order_relaxed) && queue && buffer && buffer->mAudioData && buffer->mAudioDataByteSize) {
        AudioStreamBasicDescription format{};
        UInt32 size = sizeof(format);
        if (AudioQueueGetProperty(queue, kAudioQueueProperty_StreamDescription, &format, &size) == noErr && Usable(format) &&
            !(format.mFormatFlags & kAudioFormatFlagIsNonInterleaved) && format.mBytesPerFrame) {
            AudioBufferList list{1, {{format.mChannelsPerFrame, buffer->mAudioDataByteSize, buffer->mAudioData}}};
            PushList(queue, format, buffer->mAudioDataByteSize / format.mBytesPerFrame, &list);
        }
    }
    return AudioQueueEnqueueBuffer(queue, buffer, packets, descriptions);
}

char gBundle[1024];

void Rebind(const struct mach_header *header, intptr_t slide) {
    if (header->magic != MH_MAGIC_64 || header == _dyld_get_image_header(0)) return;
    Dl_info info{};
    if (!dladdr(header, &info) || !info.dli_fname || !gBundle[0]) return;
    if (strncmp(info.dli_fname, gBundle, strlen(gBundle)) != 0 || !strstr(info.dli_fname, "/Frameworks/")) return;
    if (strstr(info.dli_fname, "/NWPSPEngine.framework/")) return;
    const auto *mh = reinterpret_cast<const mach_header_64 *>(header);
    const segment_command_64 *linkedit = nullptr;
    const symtab_command *symtab = nullptr;
    const dysymtab_command *dysymtab = nullptr;
    const section_64 *sections[16];
    bool constant[16];
    uint32_t sectionCount = 0;
    const uint8_t *cursor = reinterpret_cast<const uint8_t *>(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const auto *command = reinterpret_cast<const load_command *>(cursor);
        if (command->cmd == LC_SEGMENT_64) {
            const auto *segment = reinterpret_cast<const segment_command_64 *>(command);
            if (!strcmp(segment->segname, SEG_LINKEDIT)) linkedit = segment;
            const bool isConst = !strcmp(segment->segname, "__DATA_CONST");
            if (isConst || !strcmp(segment->segname, SEG_DATA)) {
                const auto *section = reinterpret_cast<const section_64 *>(segment + 1);
                for (uint32_t j = 0; j < segment->nsects && sectionCount < 16; j++) {
                    const uint32_t type = section[j].flags & SECTION_TYPE;
                    if (type == S_NON_LAZY_SYMBOL_POINTERS || type == S_LAZY_SYMBOL_POINTERS) {
                        constant[sectionCount] = isConst;
                        sections[sectionCount++] = &section[j];
                    }
                }
            }
        } else if (command->cmd == LC_SYMTAB) {
            symtab = reinterpret_cast<const symtab_command *>(command);
        } else if (command->cmd == LC_DYSYMTAB) {
            dysymtab = reinterpret_cast<const dysymtab_command *>(command);
        }
        cursor += command->cmdsize;
    }
    if (!linkedit || !symtab || !dysymtab || !dysymtab->nindirectsyms) return;
    const uintptr_t base = uintptr_t(slide) + linkedit->vmaddr - linkedit->fileoff;
    const auto *symbols = reinterpret_cast<const nlist_64 *>(base + symtab->symoff);
    const char *strings = reinterpret_cast<const char *>(base + symtab->stroff);
    const auto *indirect = reinterpret_cast<const uint32_t *>(base + dysymtab->indirectsymoff);
    for (uint32_t s = 0; s < sectionCount; s++) {
        void **slots = reinterpret_cast<void **>(uintptr_t(slide) + sections[s]->addr);
        const uint64_t count = sections[s]->size / sizeof(void *);
        for (uint64_t i = 0; i < count; i++) {
            if (sections[s]->reserved1 + i >= dysymtab->nindirectsyms) break;
            const uint32_t index = indirect[sections[s]->reserved1 + i];
            if (index & (INDIRECT_SYMBOL_ABS | INDIRECT_SYMBOL_LOCAL) || index >= symtab->nsyms) continue;
            const char *name = strings + symbols[index].n_un.n_strx;
            void *replacement = nullptr;
            if (!strcmp(name, "_AudioOutputUnitStart")) replacement = reinterpret_cast<void *>(UnitStart);
            else if (!strcmp(name, "_AudioQueueEnqueueBuffer")) replacement = reinterpret_cast<void *>(QueueEnqueue);
            if (!replacement || slots[i] == replacement) continue;
            const vm_address_t page = vm_address_t(&slots[i]) & ~vm_address_t(vm_page_size - 1);
            if (vm_protect(mach_task_self(), page, vm_page_size, false, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) continue;
            slots[i] = replacement;
            if (constant[s]) vm_protect(mach_task_self(), page, vm_page_size, false, VM_PROT_READ);
        }
    }
}
}

extern "C" void NWStreamAudioTapS16(int16_t *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime);

static void NWFollowListeners() {
    const bool listening = gCapture.load(std::memory_order_relaxed) || songtap::gActive.load(std::memory_order_relaxed);
    NWPSPSetAudioTap(listening ? NWStreamAudioTapS16 : nullptr);
}

extern "C" void NWStreamAudioSetActive(bool capture, bool mutePhone) {
    gCapture.store(capture, std::memory_order_relaxed);
    gMute.store(capture && mutePhone, std::memory_order_relaxed);
    NWFollowListeners();
}

extern "C" void NWStreamAudioTapF32(float *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime) {
    if (!samples || !channels) return;
    if (songtap::gActive.load(std::memory_order_relaxed)) {
        songtap::Push(reinterpret_cast<const void *>(&NWStreamAudioTapF32), frames, rate, [&](uint32_t i) { return channels > 1 ? (samples[i * channels] + samples[i * channels + 1]) * 0.5f : samples[i * channels]; });
    }
    if (!gCapture.load(std::memory_order_relaxed)) return;
    Push(frames, rate, hostTime, [&](uint32_t i, float &l, float &r) {
        l = samples[i * channels]; r = channels > 1 ? samples[i * channels + 1] : l;
    });
    if (gMute.load(std::memory_order_relaxed)) std::memset(samples, 0, size_t(frames) * channels * sizeof(float));
}

extern "C" void NWStreamAudioTapS16(int16_t *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime) {
    if (!samples || !channels) return;
    if (songtap::gActive.load(std::memory_order_relaxed)) {
        songtap::Push(reinterpret_cast<const void *>(&NWStreamAudioTapS16), frames, rate, [&](uint32_t i) {
            return channels > 1 ? (samples[i * channels] + samples[i * channels + 1]) / 65536.0f : samples[i * channels] / 32768.0f;
        });
    }
    if (!gCapture.load(std::memory_order_relaxed)) return;
    Push(frames, rate, hostTime, [&](uint32_t i, float &l, float &r) {
        l = samples[i * channels] / 32768.0f; r = channels > 1 ? samples[i * channels + 1] / 32768.0f : l;
    });
    if (gMute.load(std::memory_order_relaxed)) std::memset(samples, 0, size_t(frames) * channels * sizeof(int16_t));
}

static void NWStreamAudioTapPlanar(const void *key, const float *const *channels, uint32_t count, uint32_t frames, uint32_t rate, uint64_t hostTime) {
    if (!count) return;
    if (songtap::gActive.load(std::memory_order_relaxed)) {
        songtap::Push(key, frames, rate, [&](uint32_t i) { return count > 1 ? (channels[0][i] + channels[1][i]) * 0.5f : channels[0][i]; });
    }
    if (!gCapture.load(std::memory_order_relaxed)) return;
    Push(frames, rate, hostTime, [&](uint32_t i, float &l, float &r) { l = channels[0][i]; r = count > 1 ? channels[1][i] : l; });
}

static void NWStreamAudioTapF32Copy(const void *key, const float *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime) {
    if (!channels) return;
    if (songtap::gActive.load(std::memory_order_relaxed)) {
        songtap::Push(key, frames, rate, [&](uint32_t i) { return channels > 1 ? (samples[i * channels] + samples[i * channels + 1]) * 0.5f : samples[i * channels]; });
    }
    if (!gCapture.load(std::memory_order_relaxed)) return;
    Push(frames, rate, hostTime, [&](uint32_t i, float &l, float &r) {
        l = samples[i * channels]; r = channels > 1 ? samples[i * channels + 1] : l;
    });
}

extern "C" uint32_t NWStreamAudioRead(float *destination, uint32_t maxFrames, double *endTime) {
    os_unfair_lock_lock(&gAudioLock);
    const uint64_t available = gWritten - gRead;
    const uint32_t frames = uint32_t(std::min<uint64_t>(available, maxFrames));
    for (uint32_t i = 0; i < frames; i++) {
        const uint32_t index = uint32_t((gRead + i) % kRingFrames) * 2;
        destination[i * 2] = gRing[index]; destination[i * 2 + 1] = gRing[index + 1];
    }
    gRead += frames;
    if (endTime) *endTime = gWriteEnd - double(gWritten - gRead) / double(kStreamRate);
    os_unfair_lock_unlock(&gAudioLock);
    return frames;
}

extern "C" uint64_t NWStreamAudioPushedFrames(void) {
    os_unfair_lock_lock(&gAudioLock);
    const uint64_t value = gPushed;
    os_unfair_lock_unlock(&gAudioLock);
    return value;
}

extern "C" void NWStreamAudioReset(void) {
    os_unfair_lock_lock(&gAudioLock);
    gWritten = gRead = gPushed = 0; gWriteEnd = 0; gSourceRate = 0; gPhase = 0;
    os_unfair_lock_unlock(&gAudioLock);
}

extern "C" void NWListenAudioSetActive(bool active) {
    songtap::gActive.store(false, std::memory_order_relaxed);
    songtap::Reset();
    songtap::gActive.store(active, std::memory_order_relaxed);
    NWFollowListeners();
}

extern "C" uint32_t NWListenAudioRead(float *destination, uint32_t maxFrames) {
    os_unfair_lock_lock(&songtap::gLock);
    const uint64_t limit = songtap::gHead > songtap::kGuard ? songtap::gHead - songtap::kGuard : 0;
    const uint32_t frames = limit > songtap::gRead ? uint32_t(std::min<uint64_t>(limit - songtap::gRead, maxFrames)) : 0;
    for (uint32_t i = 0; i < frames; i++) {
        float &slot = songtap::gRing[(songtap::gRead + i) % songtap::kRingFrames];
        destination[i] = slot;
        slot = 0;
    }
    songtap::gRead += frames;
    os_unfair_lock_unlock(&songtap::gLock);
    return frames;
}

extern "C" uint64_t NWListenAudioPushedFrames(void) {
    os_unfair_lock_lock(&songtap::gLock);
    const uint64_t value = songtap::gHead;
    os_unfair_lock_unlock(&songtap::gLock);
    return value;
}

extern "C" uint32_t NWListenAudioSources(void) {
    os_unfair_lock_lock(&songtap::gLock);
    const uint32_t value = songtap::gSeen;
    os_unfair_lock_unlock(&songtap::gLock);
    return value;
}

static NSString *const NWCaptureShaders = @R"(
#include <metal_stdlib>
using namespace metal;
struct V { float4 position [[position]]; float2 uv; };
vertex V nw_vertex(uint vid [[vertex_id]]) {
    const float2 p[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };
    V out; out.position = float4(p[vid], 0, 1); out.uv = float2((p[vid].x + 1) * 0.5, 1 - (p[vid].y + 1) * 0.5);
    return out;
}
static float3 nw_fetch(texture2d<float> source, sampler s, float2 uv, uint srgb, float4 crop) {
    float3 c = saturate(source.sample(s, crop.xy + uv * crop.zw).rgb);
    if (srgb != 0) c = select(1.055 * pow(c, float3(1.0 / 2.4)) - 0.055, 12.92 * c, c <= 0.0031308);
    return c;
}
static float nw_y(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
fragment float4 nw_luma(V in [[stage_in]], texture2d<float> source [[texture(0)]], sampler s [[sampler(0)]], constant uint &srgb [[buffer(0)]], constant float4 &crop [[buffer(1)]]) {
    return float4((16.0 + 219.0 * nw_y(nw_fetch(source, s, in.uv, srgb, crop))) / 255.0, 0, 0, 1);
}
fragment float4 nw_chroma(V in [[stage_in]], texture2d<float> source [[texture(0)]], sampler s [[sampler(0)]], constant uint &srgb [[buffer(0)]], constant float4 &crop [[buffer(1)]]) {
    const float3 c = nw_fetch(source, s, in.uv, srgb, crop);
    const float y = nw_y(c);
    return float4((128.0 + 224.0 * (c.b - y) / 1.8556) / 255.0, (128.0 + 224.0 * (c.r - y) / 1.5748) / 255.0, 0, 1);
}
fragment float4 nw_stamp_luma(V in [[stage_in]], constant uint &counter [[buffer(0)]]) {
    const uint cell = min(uint(in.uv.x * 34.0), 33u);
    const float value = cell == 0 ? 1.0 : cell == 33 ? 0.0 : float((counter >> (32u - cell)) & 1u);
    return float4((16.0 + 219.0 * value) / 255.0, 0, 0, 1);
}
fragment float4 nw_stamp_chroma(V in [[stage_in]]) { return float4(128.0 / 255.0, 128.0 / 255.0, 0, 1); }
)";

static IMP NWOriginalNextDrawable;
static IMP NWOriginalEngineStart;
static os_unfair_lock NWCaptureLock = OS_UNFAIR_LOCK_INIT;
static constexpr int NWCaptureSlots = 2;
static NWAirPlayCapture *NWActiveCaptures[NWCaptureSlots];
static std::atomic<void *> NWActiveLayers[NWCaptureSlots] = {nullptr, nullptr};

static bool NWLayerCaptured(void *layer) {
    if (!layer) return false;
    for (auto &slot : NWActiveLayers) if (slot.load(std::memory_order_relaxed) == layer) return true;
    return false;
}
static NSArray<NWAirPlayCapture *> *NWCapturesOf(void *layer) {
    NSMutableArray<NWAirPlayCapture *> *list = nil;
    os_unfair_lock_lock(&NWCaptureLock);
    for (int i = 0; i < NWCaptureSlots; i++) {
        if (NWActiveCaptures[i] && NWActiveLayers[i].load(std::memory_order_relaxed) == layer) {
            if (!list) list = [NSMutableArray arrayWithCapacity:NWCaptureSlots];
            [list addObject:NWActiveCaptures[i]];
        }
    }
    os_unfair_lock_unlock(&NWCaptureLock);
    return list;
}

@interface NWAirPlayCapture ()
- (void)drawableRendered:(id<CAMetalDrawable>)drawable;
@end

static id NWNextDrawable(CAMetalLayer *layer, SEL selector) {
    if (!NWLayerCaptured((__bridge void *)layer)) {
        return ((id (*)(id, SEL))NWOriginalNextDrawable)(layer, selector);
    }
    if (NWCapturesOf((__bridge void *)layer).count && layer.framebufferOnly) layer.framebufferOnly = NO;
    return ((id (*)(id, SEL))NWOriginalNextDrawable)(layer, selector);
}

static char NWObservedKey;

static void NWObservePresent(id<MTLCommandBuffer> commands, id<MTLDrawable> drawable) {
    if (!NWActiveLayers[0].load(std::memory_order_relaxed) && !NWActiveLayers[1].load(std::memory_order_relaxed)) return;
    if (![drawable respondsToSelector:@selector(layer)]) return;
    id<CAMetalDrawable> metal = (id<CAMetalDrawable>)drawable;
    if (!NWLayerCaptured((__bridge void *)metal.layer)) return;
    NSArray<NWAirPlayCapture *> *captures = NWCapturesOf((__bridge void *)metal.layer);
    if (!captures.count) return;
    objc_setAssociatedObject(drawable, &NWObservedKey, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.status != MTLCommandBufferStatusCompleted) return;
        for (NWAirPlayCapture *capture in captures) [capture drawableRendered:metal];
    }];
}

static void NWHookCommandBufferClass(Class cls) {
    static NSMutableSet<NSValue *> *hooked = [NSMutableSet set];
    struct Variant { SEL selector; int kind; };
    const Variant variants[] = {{@selector(presentDrawable:), 0}, {@selector(presentDrawable:atTime:), 1}, {@selector(presentDrawable:afterMinimumDuration:), 2}};
    for (const Variant &variant : variants) {
        Method method = class_getInstanceMethod(cls, variant.selector);
        if (!method || [hooked containsObject:[NSValue valueWithPointer:method]]) continue;
        [hooked addObject:[NSValue valueWithPointer:method]];
        const SEL selector = variant.selector;
        IMP original = method_getImplementation(method);
        IMP replacement = nil;
        if (variant.kind == 0) {
            replacement = imp_implementationWithBlock(^(id commands, id<MTLDrawable> drawable) {
                NWObservePresent(commands, drawable);
                ((void (*)(id, SEL, id))original)(commands, selector, drawable);
            });
        } else {
            replacement = imp_implementationWithBlock(^(id commands, id<MTLDrawable> drawable, CFTimeInterval value) {
                NWObservePresent(commands, drawable);
                ((void (*)(id, SEL, id, CFTimeInterval))original)(commands, selector, drawable, value);
            });
        }
        method_setImplementation(method, replacement);
    }
}

static void NWObserveDirectPresent(id<CAMetalDrawable> drawable) {
    if (!NWActiveLayers[0].load(std::memory_order_relaxed) && !NWActiveLayers[1].load(std::memory_order_relaxed)) return;
    if (objc_getAssociatedObject(drawable, &NWObservedKey)) return;
    if (!NWLayerCaptured((__bridge void *)drawable.layer)) return;
    for (NWAirPlayCapture *capture in NWCapturesOf((__bridge void *)drawable.layer)) [capture drawableRendered:drawable];
}

static void NWHookDrawableClass(Class cls) {
    struct Variant { SEL selector; int kind; };
    const Variant variants[] = {{@selector(present), 0}, {@selector(presentAtTime:), 1}, {@selector(presentAfterMinimumDuration:), 1}};
    for (const Variant &variant : variants) {
        Method method = class_getInstanceMethod(cls, variant.selector);
        if (!method) continue;
        const SEL selector = variant.selector;
        IMP original = method_getImplementation(method);
        IMP replacement = variant.kind == 0
            ? imp_implementationWithBlock(^(id drawable) {
                NWObserveDirectPresent(drawable);
                ((void (*)(id, SEL))original)(drawable, selector);
            })
            : imp_implementationWithBlock(^(id drawable, CFTimeInterval value) {
                NWObserveDirectPresent(drawable);
                ((void (*)(id, SEL, CFTimeInterval))original)(drawable, selector, value);
            });
        method_setImplementation(method, replacement);
    }
}

static os_unfair_lock NWEngineLock = OS_UNFAIR_LOCK_INIT;
static NSHashTable<AVAudioEngine *> *NWEngines;
static NSMapTable<AVAudioEngine *, NSDictionary *> *NWEngineTaps;

static BOOL NWEngineStart(AVAudioEngine *engine, SEL selector, NSError **error);

extern "C" void NWListenAudioInstallHooks(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NWEngines = [NSHashTable weakObjectsHashTable];
        NWEngineTaps = [NSMapTable weakToStrongObjectsMapTable];
        Method start = class_getInstanceMethod(AVAudioEngine.class, @selector(startAndReturnError:));
        NWOriginalEngineStart = method_setImplementation(start, (IMP)NWEngineStart);
        NWPS2SetAudioTap(NWStreamAudioTapF32);
        const char *executable = _dyld_get_image_name(0);
        if (const char *slash = executable ? strrchr(executable, '/') : nullptr) {
            const size_t length = std::min<size_t>(size_t(slash - executable) + 1, sizeof(songtap::gBundle) - 1);
            memcpy(songtap::gBundle, executable, length);
            songtap::gBundle[length] = 0;
        }
        _dyld_register_func_for_add_image(songtap::Rebind);
    });
}

static BOOL NWEngineStart(AVAudioEngine *engine, SEL selector, NSError **error) {
    BOOL started = ((BOOL (*)(id, SEL, NSError **))NWOriginalEngineStart)(engine, selector, error);
    os_unfair_lock_lock(&NWEngineLock);
    [NWEngines addObject:engine];
    os_unfair_lock_unlock(&NWEngineLock);
    if (started && (gCapture.load(std::memory_order_relaxed) || songtap::gActive.load(std::memory_order_relaxed))) {
        dispatch_async(dispatch_get_main_queue(), ^{ [NWAirPlayCapture refreshEngineTaps]; });
    }
    return started;
}

@implementation NWAirPlayCapture {
    id<MTLDevice> _device;
    id<MTLCommandQueue> _queue;
    id<MTLLibrary> _library;
    NSMutableDictionary<NSString *, id<MTLRenderPipelineState>> *_scalePipelines, *_stampPipelines;
    id<MTLSamplerState> _sampler;
    CVPixelBufferPoolRef _pool;
    CVMetalTextureCacheRef _textureCache;
    MTKTextureLoader *_loader;
    int _fps;
    std::atomic<double> _lastTime;
    std::atomic<int> _inFlight;
    std::atomic<uint32_t> _counter;
    std::atomic<uint64_t> _captured, _dropped;
    BOOL _restoreFramebufferOnly;
    BOOL _stopped;
}

+ (void)installHooks {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        Method next = class_getInstanceMethod(CAMetalLayer.class, @selector(nextDrawable));
        NWOriginalNextDrawable = method_setImplementation(next, (IMP)NWNextDrawable);
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> probe = [device newCommandQueue];
        NWHookCommandBufferClass([[probe commandBuffer] class]);
        NWHookCommandBufferClass([[probe commandBufferWithUnretainedReferences] class]);
        NWHookCommandBufferClass([[probe commandBufferWithDescriptor:[MTLCommandBufferDescriptor new]] class]);
        CAMetalLayer *probeLayer = [CAMetalLayer layer];
        probeLayer.device = device;
        probeLayer.drawableSize = CGSizeMake(16, 16);
        if (id<CAMetalDrawable> drawable = [probeLayer nextDrawable]) NWHookDrawableClass([drawable class]);
    });
    NWListenAudioInstallHooks();
}

+ (void)refreshEngineTaps {
    if (!NWEngines) return;
    os_unfair_lock_lock(&NWEngineLock);
    NSArray<AVAudioEngine *> *engines = NWEngines.allObjects;
    os_unfair_lock_unlock(&NWEngineLock);
    const bool capture = gCapture.load(std::memory_order_relaxed) || songtap::gActive.load(std::memory_order_relaxed), mute = gMute.load(std::memory_order_relaxed);
    for (AVAudioEngine *engine in engines) {
        NSDictionary *tap = [NWEngineTaps objectForKey:engine];
        if (!capture || !engine.isRunning) {
            if (tap) {
                [(AVAudioNode *)tap[@"node"] removeTapOnBus:0];
                if (AVAudioMixerNode *mixer = tap[@"mixer"]) mixer.outputVolume = [tap[@"volume"] floatValue];
                [NWEngineTaps removeObjectForKey:engine];
            }
            continue;
        }
        if (!tap) {
            AVAudioNode *top = [engine inputConnectionPointForNode:engine.outputNode inputBus:0].node;
            if (!top) continue;
            AVAudioNode *node = top;
            AVAudioMixerNode *mixer = nil;
            if ([top isKindOfClass:AVAudioMixerNode.class]) {
                NSMutableArray<AVAudioNode *> *sources = [NSMutableArray array];
                for (AVAudioNode *candidate in engine.attachedNodes) {
                    if (candidate == top || candidate == engine.outputNode) continue;
                    for (AVAudioConnectionPoint *point in [engine outputConnectionPointsForNode:candidate outputBus:0]) {
                        if (point.node == top) { [sources addObject:candidate]; break; }
                    }
                }
                if (sources.count == 1) { node = sources.firstObject; mixer = (AVAudioMixerNode *)top; }
            }
            AVAudioFormat *format = [node outputFormatForBus:0];
            const uint32_t rate = uint32_t(format.sampleRate);
            if (!rate || !format.channelCount) continue;
            const void *key = (__bridge const void *)node;
            @try {
            [node installTapOnBus:0 bufferSize:1024 format:nil block:^(AVAudioPCMBuffer *buffer, AVAudioTime *when) {
                const uint64_t host = when.isHostTimeValid ? when.hostTime : 0;
                const uint32_t frames = buffer.frameLength, count = buffer.format.channelCount;
                if (!buffer.floatChannelData || !frames) return;
                if (buffer.format.isInterleaved) NWStreamAudioTapF32Copy(key, buffer.floatChannelData[0], frames, count, rate, host);
                else NWStreamAudioTapPlanar(key, buffer.floatChannelData, count, frames, rate, host);
            }];
            } @catch (NSException *) {
                continue;
            }
            tap = mixer ? @{@"node": node, @"mixer": mixer, @"volume": @(mixer.outputVolume)} : @{@"node": node};
            [NWEngineTaps setObject:tap forKey:engine];
        }
        if (AVAudioMixerNode *mixer = tap[@"mixer"]) mixer.outputVolume = mute ? 0 : [tap[@"volume"] floatValue];
    }
}

- (instancetype)initWithWidth:(int)width height:(int)height fps:(int)fps {
    if (!(self = [super init])) return nil;
    _width = width; _height = height; _fps = std::max(1, fps);
    self.sourceRect = CGRectMake(0, 0, 1, 1);
    _device = MTLCreateSystemDefaultDevice();
    _queue = [_device newCommandQueue];
    _queue.label = @"Wayfinder AirPlay capture";
    NSError *error = nil;
    _library = [_device newLibraryWithSource:NWCaptureShaders options:nil error:&error];
    if (!_library) NSLog(@"[AirPlayStream] shader library: %@", error);
    _scalePipelines = [NSMutableDictionary dictionary];
    _stampPipelines = [NSMutableDictionary dictionary];
    MTLSamplerDescriptor *sampler = [MTLSamplerDescriptor new];
    sampler.minFilter = MTLSamplerMinMagFilterLinear; sampler.magFilter = MTLSamplerMinMagFilterLinear;
    sampler.sAddressMode = MTLSamplerAddressModeClampToEdge; sampler.tAddressMode = MTLSamplerAddressModeClampToEdge;
    _sampler = [_device newSamplerStateWithDescriptor:sampler];
    NSDictionary *pixel = @{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
                            (id)kCVPixelBufferWidthKey: @(width), (id)kCVPixelBufferHeightKey: @(height),
                            (id)kCVPixelBufferIOSurfacePropertiesKey: @{}, (id)kCVPixelBufferMetalCompatibilityKey: @YES};
    CVPixelBufferPoolCreate(kCFAllocatorDefault, (__bridge CFDictionaryRef)@{(id)kCVPixelBufferPoolMinimumBufferCountKey: @4},
                            (__bridge CFDictionaryRef)pixel, &_pool);
    CVMetalTextureCacheCreate(kCFAllocatorDefault, nil, _device, nil, &_textureCache);
    _loader = [[MTKTextureLoader alloc] initWithDevice:_device];
    return self;
}

- (void)dealloc {
    if (_pool) CVPixelBufferPoolRelease(_pool);
    if (_textureCache) CFRelease(_textureCache);
}

- (uint64_t)capturedFrames { return _captured.load(); }
- (uint64_t)droppedFrames { return _dropped.load(); }

- (void)setMetalSource:(CAMetalLayer *)layer {
    if (_metalSource == layer && (layer == nil || [self holdsSlotFor:layer])) return;
    CAMetalLayer *previous = _metalSource;
    [self leaveSlot];
    if (previous && _restoreFramebufferOnly && !NWLayerCaptured((__bridge void *)previous)) previous.framebufferOnly = YES;
    _metalSource = layer;
    _restoreFramebufferOnly = layer.framebufferOnly && !NWLayerCaptured((__bridge void *)layer);
    if (_stopped || !layer) return;
    os_unfair_lock_lock(&NWCaptureLock);
    for (int i = 0; i < NWCaptureSlots; i++) {
        if (NWActiveCaptures[i]) continue;
        NWActiveCaptures[i] = self;
        NWActiveLayers[i].store((__bridge void *)layer);
        break;
    }
    os_unfair_lock_unlock(&NWCaptureLock);
    if (layer.framebufferOnly) layer.framebufferOnly = NO;
}

- (void)stop {
    _stopped = YES;
    [self leaveSlot];
    if (_metalSource && _restoreFramebufferOnly && !NWLayerCaptured((__bridge void *)_metalSource)) _metalSource.framebufferOnly = YES;
    _metalSource = nil;
    self.onFrame = nil;
}

- (BOOL)holdsSlotFor:(CAMetalLayer *)layer {
    BOOL held = NO;
    os_unfair_lock_lock(&NWCaptureLock);
    for (int i = 0; i < NWCaptureSlots; i++)
        if (NWActiveCaptures[i] == self && NWActiveLayers[i].load() == (__bridge void *)layer) held = YES;
    os_unfair_lock_unlock(&NWCaptureLock);
    return held;
}

- (void)leaveSlot {
    os_unfair_lock_lock(&NWCaptureLock);
    for (int i = 0; i < NWCaptureSlots; i++) {
        if (NWActiveCaptures[i] != self) continue;
        NWActiveCaptures[i] = nil;
        NWActiveLayers[i].store(nullptr);
    }
    os_unfair_lock_unlock(&NWCaptureLock);
}

- (id<MTLRenderPipelineState>)pipeline:(NSString *)fragment format:(MTLPixelFormat)format cache:(NSMutableDictionary *)cache {
    @synchronized (cache) {
        NSString *key = [NSString stringWithFormat:@"%@/%lu", fragment, (unsigned long)format];
        if (id<MTLRenderPipelineState> state = cache[key]) return state;
        MTLRenderPipelineDescriptor *descriptor = [MTLRenderPipelineDescriptor new];
        descriptor.vertexFunction = [_library newFunctionWithName:@"nw_vertex"];
        descriptor.fragmentFunction = [_library newFunctionWithName:fragment];
        descriptor.colorAttachments[0].pixelFormat = format;
        NSError *error = nil;
        id<MTLRenderPipelineState> state = [_device newRenderPipelineStateWithDescriptor:descriptor error:&error];
        if (!state) NSLog(@"[AirPlayStream] pipeline %@: %@", fragment, error);
        else cache[key] = state;
        return state;
    }
}

static uint32_t NWIsSRGB(MTLPixelFormat format) {
    return format == MTLPixelFormatBGRA8Unorm_sRGB || format == MTLPixelFormatRGBA8Unorm_sRGB ? 1 : 0;
}

- (BOOL)admit:(double)time {
    if (_stopped || !self.onFrame) return NO;
    const double last = _lastTime.load();
    if (time > 0 && last > 0 && time - last < 0.85 / _fps) return NO;
    if (_inFlight.load() >= 2) { _dropped++; return NO; }
    _lastTime.store(time);
    return YES;
}

- (void)drawableRendered:(id<CAMetalDrawable>)drawable {
    const double time = CACurrentMediaTime();
    if (![self admit:time]) return;
    [self render:drawable.texture keep:drawable time:time];
}

- (void)submitImage:(CGImageRef)image time:(double)time {
    if (!image || ![self admit:time]) return;
    NSError *error = nil;
    id<MTLTexture> texture = [_loader newTextureWithCGImage:image options:@{MTKTextureLoaderOptionSRGB: @NO,
                                                                         MTKTextureLoaderOptionTextureUsage: @(MTLTextureUsageShaderRead)} error:&error];
    if (texture) [self render:texture keep:nil time:time];
}

- (void)render:(id<MTLTexture>)source keep:(id)owner time:(double)time {
    if (!source || source.framebufferOnly || !_pool || !_library) return;
    CVPixelBufferRef buffer = NULL;
    if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, _pool, &buffer) != kCVReturnSuccess || !buffer) { _dropped++; return; }
    CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(buffer, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(buffer, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CVMetalTextureRef planes[2] = {NULL, NULL};
    CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, _textureCache, buffer, nil, MTLPixelFormatR8Unorm, _width, _height, 0, &planes[0]);
    CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, _textureCache, buffer, nil, MTLPixelFormatRG8Unorm, _width / 2, _height / 2, 1, &planes[1]);
    id<MTLTexture> luma = planes[0] ? CVMetalTextureGetTexture(planes[0]) : nil;
    id<MTLTexture> chroma = planes[1] ? CVMetalTextureGetTexture(planes[1]) : nil;
    id<MTLRenderPipelineState> lumaState = [self pipeline:@"nw_luma" format:MTLPixelFormatR8Unorm cache:_scalePipelines];
    id<MTLRenderPipelineState> chromaState = [self pipeline:@"nw_chroma" format:MTLPixelFormatRG8Unorm cache:_scalePipelines];
    if (!luma || !chroma || !lumaState || !chromaState) {
        for (CVMetalTextureRef plane : planes) if (plane) CFRelease(plane);
        CVPixelBufferRelease(buffer);
        return;
    }
    _inFlight++;
    const uint32_t srgb = NWIsSRGB(source.pixelFormat);
    const uint32_t counter = ++_counter;
    const BOOL stamp = self.stamp;
    CGRect crop = CGRectIntersection(self.sourceRect, CGRectMake(0, 0, 1, 1));
    if (CGRectIsNull(crop) || crop.size.width < 0.01 || crop.size.height < 0.01) crop = CGRectMake(0, 0, 1, 1);
    const simd_float4 cropUniform = simd_make_float4(crop.origin.x, crop.origin.y, crop.size.width, crop.size.height);
    const double aspect = double(source.width) * crop.size.width / std::max(1.0, double(source.height) * crop.size.height);
    double w = _width, h = w / aspect;
    if (h > _height) { h = _height; w = h * aspect; }
    const double x = std::round((_width - w) / 4) * 2, y = std::round((_height - h) / 4) * 2;
    id<MTLCommandBuffer> commands = [_queue commandBuffer];
    for (int plane = 0; plane < 2; plane++) {
        const double scale = plane == 0 ? 1.0 : 0.5;
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = plane == 0 ? luma : chroma;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = plane == 0 ? MTLClearColorMake(16.0 / 255.0, 0, 0, 1) : MTLClearColorMake(128.0 / 255.0, 128.0 / 255.0, 0, 1);
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
        [encoder setViewport:(MTLViewport){x * scale, y * scale, std::round(w * scale), std::round(h * scale), 0, 1}];
        [encoder setRenderPipelineState:plane == 0 ? lumaState : chromaState];
        [encoder setFragmentTexture:source atIndex:0];
        [encoder setFragmentSamplerState:_sampler atIndex:0];
        [encoder setFragmentBytes:&srgb length:sizeof(srgb) atIndex:0];
        [encoder setFragmentBytes:&cropUniform length:sizeof(cropUniform) atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        if (stamp) {
            id<MTLRenderPipelineState> state = [self pipeline:plane == 0 ? @"nw_stamp_luma" : @"nw_stamp_chroma"
                                                       format:plane == 0 ? MTLPixelFormatR8Unorm : MTLPixelFormatRG8Unorm cache:_stampPipelines];
            if (state) {
                const double cell = std::max(8, _height / 40) * scale;
                [encoder setViewport:(MTLViewport){0, _height * scale - cell, cell * 34, cell, 0, 1}];
                [encoder setRenderPipelineState:state];
                [encoder setFragmentBytes:&counter length:sizeof(counter) atIndex:0];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            }
        }
        [encoder endEncoding];
    }
    __weak NWAirPlayCapture *weakSelf = self;
    CVMetalTextureRef lumaPlane = planes[0], chromaPlane = planes[1];
    [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
        (void)owner;
        NWAirPlayCapture *capture = weakSelf;
        if (capture) {
            capture->_inFlight--;
            void (^deliver)(CVPixelBufferRef, double, uint32_t, double) = capture.onFrame;
            if (done.status == MTLCommandBufferStatusCompleted && deliver) {
                capture->_captured++;
                deliver(buffer, time, counter, (done.GPUEndTime - done.GPUStartTime) * 1000.0);
            }
        }
        CFRelease(lumaPlane); CFRelease(chromaPlane);
        CVPixelBufferRelease(buffer);
    }];
    [commands commit];
}

@end
