// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cache.h"

#include <TargetConditionals.h>
#include <CommonCrypto/CommonDigest.h>
#include <compression.h>

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <system_error>
#include <thread>

#ifndef NWVK_TRANSLATOR
#define NWVK_TRANSLATOR ""
#endif

namespace nwvk {
namespace {

struct Head {
    uint8_t magic[4];
    uint32_t format;
    Digest translator;
    uint64_t bytes;
    uint64_t count;
};
struct Entry {
    Digest key;
    uint8_t check[8];
    uint32_t packed, raw, entry, traits;
    uint32_t local[3];
    uint32_t place;
};
static_assert(sizeof(Head) == 56 && sizeof(Entry) == 72 && std::is_trivially_copyable_v<Entry>);

constexpr uint8_t Magic[4] = {'N', 'W', 'P', 'C'};
constexpr uint32_t FormatVersion = 1;
constexpr size_t Skip = sizeof(Digest) + sizeof(Entry::check);
constexpr size_t MaxText = 16u << 20;
constexpr size_t MaxBytes = 128u << 20;
constexpr size_t HeaderBytes = sizeof(VkPipelineCacheHeaderVersionOne);

enum Trait : uint32_t { Push = 1u << 8, DrawIndex = 1u << 9, PointSize = 1u << 10, Layer = 1u << 11 };
static_assert(MaxSets <= 8);

size_t Padded(size_t bytes) {
    return (bytes + 7) & ~size_t{7};
}

Entry Read(const uint8_t* at) {
    Entry entry;
    std::memcpy(&entry, at, sizeof(entry));
    return entry;
}

const Digest& Translator() {
    static const Digest digest = Digest::Of(NWVK_TRANSLATOR, sizeof(NWVK_TRANSLATOR) - 1);
    return digest;
}
constexpr bool Enabled = sizeof(NWVK_TRANSLATOR) > 1;

bool SameText(const Digest& digest) {
    if (digest == Translator()) return true;
#ifdef NWVK_SAME_TEXT
    static const Digest before = Digest::Of(NWVK_SAME_TEXT, sizeof(NWVK_SAME_TEXT) - 1);
    return digest == before;
#else
    return false;
#endif
}

}

Digest Digest::Of(const void* data, size_t bytes) {
    Digest out;
    CC_SHA256(data, CC_LONG(bytes), out.bytes.data());
    return out;
}

std::shared_ptr<const Program> Program::Pack(const Digest& key, const Function& fn, const Text& from, Place place) {
    const size_t raw = from.name.size() + from.source.size();
    if (!Enabled || from.name.empty() || from.source.empty() || raw > MaxText) return {};
    std::string text;
    text.reserve(raw);
    text.append(from.name).append(from.source);
    auto out = std::make_shared<Program>();
    const size_t room = raw + 256;
    auto bytes = std::make_shared<std::vector<uint8_t>>(sizeof(Entry) + room);
    const size_t packed = compression_encode_buffer(bytes->data() + sizeof(Entry), room, reinterpret_cast<const uint8_t*>(text.data()),
                                                    raw, nullptr, COMPRESSION_LZFSE);
    if (!packed) return {};
    bytes->resize(Padded(sizeof(Entry) + packed));
    Entry e{};
    e.key = key;
    e.packed = uint32_t(packed);
    e.raw = uint32_t(raw);
    e.entry = uint32_t(from.name.size());
    e.place = place.value;
    e.traits = fn.setMask | (fn.usesPush ? Push : 0) | (fn.usesDrawInfo ? DrawIndex : 0) | (fn.writesPointSize ? PointSize : 0) |
               (fn.writesLayer ? Layer : 0);
    e.local[0] = uint32_t(fn.localSize.width);
    e.local[1] = uint32_t(fn.localSize.height);
    e.local[2] = uint32_t(fn.localSize.depth);
    std::memcpy(bytes->data(), &e, sizeof(e));
    const auto check = Digest::Of(bytes->data() + Skip, sizeof(Entry) - Skip + packed);
    std::memcpy(bytes->data() + offsetof(Entry, check), check.bytes.data(), sizeof(e.check));
    bytes->shrink_to_fit();
    out->key = key;
    out->bytes = {bytes->data(), bytes->size()};
    out->storage = std::move(bytes);
    return out;
}

Place Program::At() const {
    return {Read(bytes.data()).place};
}

bool Program::Unpack(Function& fn, Text& to) const {
    const Entry e = Read(bytes.data());
    const auto check = Digest::Of(bytes.data() + Skip, sizeof(Entry) - Skip + e.packed);
    if (std::memcmp(check.bytes.data(), e.check, sizeof(e.check))) return false;
    std::string text(e.raw, '\0');
    if (compression_decode_buffer(reinterpret_cast<uint8_t*>(text.data()), text.size(), bytes.data() + sizeof(Entry), e.packed, nullptr,
                                  COMPRESSION_LZFSE) != text.size())
        return false;
    to.name.assign(text, 0, e.entry);
    to.source.assign(text, e.entry);
    fn.setMask = e.traits & 0xff;
    fn.usesPush = e.traits & Push;
    fn.usesDrawInfo = e.traits & DrawIndex;
    fn.writesPointSize = e.traits & PointSize;
    fn.writesLayer = e.traits & Layer;
    fn.localSize = MTLSizeMake(e.local[0], e.local[1], e.local[2]);
    return true;
}

void ProgramStore::Load(const void* data, size_t size) {
    if (!Enabled || !data || size < HeaderBytes + sizeof(Head)) return;
    VkPipelineCacheHeaderVersionOne header;
    std::memcpy(&header, data, sizeof(header));
    const auto* from = static_cast<const uint8_t*>(data);
    Head head;
    std::memcpy(&head, from + HeaderBytes, sizeof(head));
    if (header.headerSize != HeaderBytes || header.headerVersion != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
        std::memcmp(head.magic, Magic, sizeof(Magic)) || head.format != FormatVersion || !SameText(head.translator) ||
        head.bytes != size - HeaderBytes - sizeof(Head) || head.bytes > MaxBytes)
        return;
    auto storage = std::make_shared<std::vector<uint8_t>>(from + HeaderBytes + sizeof(Head), from + size);
    std::scoped_lock lock{mutex_};
    size_t at = 0;
    for (uint64_t i = 0; i < head.count; ++i) {
        if (storage->size() - at < sizeof(Entry)) return;
        const Entry e = Read(storage->data() + at);
        const size_t left = storage->size() - at - sizeof(Entry);
        if (!e.packed || e.packed > left || !e.entry || e.entry >= e.raw || e.raw > MaxText) return;
        const size_t length = Padded(sizeof(Entry) + e.packed);
        if (length > storage->size() - at) return;
        auto program = std::make_shared<Program>();
        program->key = e.key;
        program->bytes = {storage->data() + at, length};
        program->storage = storage;
        Insert(std::move(program));
        at += length;
    }
}

std::shared_ptr<const Program> ProgramStore::Find(const Digest& key) const {
    std::scoped_lock lock{mutex_};
    const auto it = index_.find(key);
    return it == index_.end() ? nullptr : programs_[it->second];
}

std::vector<std::shared_ptr<const Program>> ProgramStore::Group(uint32_t group) const {
    std::vector<std::shared_ptr<const Program>> out;
    {
        std::scoped_lock lock{mutex_};
        for (const auto& program : programs_)
            if (program->At().group() == group) out.push_back(program);
    }
    std::ranges::sort(out, {}, [](const auto& program) { return program->At().index(); });
    return out;
}

void ProgramStore::Insert(std::shared_ptr<const Program> program) {
    const auto [it, fresh] = index_.try_emplace(program->key, programs_.size());
    if (!fresh) {
        auto& old = programs_[it->second];
        if (old == program) return;
        if (program->bytes.size() > MaxBytes - (bytes_ - old->bytes.size())) return;
        bytes_ = bytes_ - old->bytes.size() + program->bytes.size();
        old = std::move(program);
        return;
    }
    if (bytes_ + program->bytes.size() > MaxBytes) {
        index_.erase(it);
        return;
    }
    bytes_ += program->bytes.size();
    programs_.push_back(std::move(program));
}

void ProgramStore::Keep(const std::shared_ptr<const Program>& program) {
    if (!program) return;
    std::scoped_lock lock{mutex_};
    Insert(program);
}

void ProgramStore::Merge(const ProgramStore& other) {
    if (&other == this) return;
    std::vector<std::shared_ptr<const Program>> all;
    {
        std::scoped_lock lock{other.mutex_};
        all = other.programs_;
    }
    std::scoped_lock lock{mutex_};
    for (auto& program : all)
        if (!index_.contains(program->key)) Insert(std::move(program));
}

VkResult ProgramStore::Save(const VkPipelineCacheHeaderVersionOne& header, size_t* size, void* data) const {
    std::vector<std::shared_ptr<const Program>> all;
    Head head{};
    {
        std::scoped_lock lock{mutex_};
        const size_t needed = HeaderBytes + (Enabled ? sizeof(Head) + bytes_ : 0);
        if (!data) {
            *size = needed;
            return VK_SUCCESS;
        }
        if (*size < needed) {
            *size = 0;
            return VK_INCOMPLETE;
        }
        *size = needed;
        all = programs_;
        head.bytes = bytes_;
        head.count = programs_.size();
    }
    auto* out = static_cast<uint8_t*>(data);
    std::memcpy(out, &header, HeaderBytes);
    if (!Enabled) return VK_SUCCESS;
    out += HeaderBytes;
    std::copy_n(Magic, sizeof(Magic), head.magic);
    head.format = FormatVersion;
    head.translator = Translator();
    std::memcpy(out, &head, sizeof(head));
    out += sizeof(head);
    for (const auto& program : all) {
        std::memcpy(out, program->bytes.data(), program->bytes.size());
        out += program->bytes.size();
    }
    return VK_SUCCESS;
}


namespace {

constexpr uint32_t ArchiveMagic = 0x4142574E;
constexpr uint32_t ArchiveVersion = 1;
constexpr size_t MaxArchives = 32;
struct ArchiveHeader {
    uint32_t magic = ArchiveMagic, version = ArchiveVersion;
    Digest environment;
    uint64_t count = 0;
};
struct ArchiveEntry {
    Digest digest;
    uint64_t length;
};
static_assert(sizeof(ArchiveHeader) == 48 && sizeof(ArchiveEntry) == 40);

Digest Environment(id<MTLDevice> gpu) {
    auto* name = [NSString stringWithFormat:@"%s/%@/%@/%llu", NWVK_TRANSLATOR,
                            NSProcessInfo.processInfo.operatingSystemVersionString, gpu.name,
                            static_cast<unsigned long long>(gpu.registryID)];
    return Digest::Of(name.UTF8String, [name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]);
}

NSURL* TemporaryURL() {
    return [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES]
        URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
}

struct Part {
    Digest digest;
    NSData* bytes;
    id<MTLBinaryArchive> archive;
};

using Parts = std::vector<Part>;

}

struct BinaryStore {
    struct Job {
        MTLRenderPipelineDescriptor* render = nil;
        MTLComputePipelineDescriptor* compute = nil;
        std::atomic_bool ready{};
    };

    id<MTLDevice> gpu;
    Digest environment;
    std::mutex mutex;
    NSArray<id<MTLBinaryArchive>>* readers[MaxArchives + 1]{};
    std::atomic_size_t readerCount{};
    Parts parts;
    size_t bytes = 0;
    std::array<Job, 1024> jobs;
    std::atomic_uint64_t issued{}, taken{};
    std::atomic_uint active{};
    std::atomic_bool full{};
    std::condition_variable ready, saved;
    std::thread worker;
    uint64_t requested = 0, completed = 0;
    uint64_t target = 0, sealed = 0;
    bool stopping = false;

    explicit BinaryStore(id<MTLDevice> device) : gpu(device), environment(Environment(device)) {}

    ~BinaryStore() {
        if (!worker.joinable()) return;
        {
            std::scoped_lock lock{mutex};
            stopping = true;
        }
        ready.notify_one();
        worker.join();
    }

    bool AcceptLocked(const Part& part) const {
        if (parts.size() >= MaxArchives || sizeof(ArchiveEntry) + part.bytes.length > MaxBytes - bytes) return false;
        for (const auto& seen : parts) if (seen.digest == part.digest) return false;
        return true;
    }

    void Publish(const Part& part) {
        std::scoped_lock lock{mutex};
        if (!AcceptLocked(part)) return;
        parts.push_back(part);
        bytes += sizeof(ArchiveEntry) + part.bytes.length;
        if (parts.size() == MaxArchives) full.store(true);
        if (part.archive) {
            const size_t n = readerCount.load(std::memory_order_relaxed);
            readers[n + 1] = n ? [readers[n] arrayByAddingObject:part.archive] : @[part.archive];
            readerCount.store(n + 1, std::memory_order_release);
        }
    }

    void Import(const Part& part) {
        if (part.archive) return Publish(part);
        {
            std::scoped_lock lock{mutex};
            if (!AcceptLocked(part)) return;
        }
        NSError* error = nil;
        NSURL* file = TemporaryURL();
        if (![part.bytes writeToURL:file options:NSDataWritingAtomic error:&error]) return;
        auto desc = [MTLBinaryArchiveDescriptor new];
        desc.url = file;
        auto archive = [gpu newBinaryArchiveWithDescriptor:desc error:&error];
        [NSFileManager.defaultManager removeItemAtURL:file error:nil];
        if (archive) Publish({part.digest, part.bytes, archive});
    }

    void Seal(id<MTLBinaryArchive> archive) {
        NSURL* file = TemporaryURL();
        NSError* error = nil;
        if ([archive serializeToURL:file error:&error]) {
            NSNumber* length = nil;
            if ([file getResourceValue:&length forKey:NSURLFileSizeKey error:&error] &&
                length.unsignedLongLongValue <= MaxBytes - sizeof(ArchiveEntry)) {
                NSData* data = [NSData dataWithContentsOfURL:file options:0 error:&error];
                if (data.length) Publish({Digest::Of(data.bytes, data.length), data, nil});
            }
        }
        [NSFileManager.defaultManager removeItemAtURL:file error:nil];
    }

    void Add(MTLRenderPipelineDescriptor* render, MTLComputePipelineDescriptor* compute) {
        if (full.load(std::memory_order_relaxed)) return;
        auto at = issued.load(std::memory_order_relaxed);
        for (;;) {
            const auto first = taken.load(std::memory_order_acquire);
            if (at < first) {
                at = issued.load(std::memory_order_relaxed);
                continue;
            }
            if (at - first >= jobs.size()) return;
            if (issued.compare_exchange_weak(at, at + 1, std::memory_order_relaxed)) break;
        }
        Job& job = jobs[at % jobs.size()];
        job.render = render;
        job.compute = compute;
        job.ready.store(true, std::memory_order_release);
    }

    void Run() {
        id<MTLBinaryArchive> writer = nil;
        uint64_t cursor = 0;
        bool dirty = false;
        for (;;) {
            std::unique_lock lock{mutex};
            ready.wait(lock, [&] { return stopping || requested != completed; });
            if (stopping) return;
            const auto ticket = requested;
            const auto end = target;
            lock.unlock();

            while (cursor < end && !active.load() && !full.load()) {
                auto& job = jobs[cursor % jobs.size()];
                if (!job.ready.load(std::memory_order_acquire)) break;
                @autoreleasepool {
                    NSError* error = nil;
                    if (!writer)
                        writer = [gpu newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&error];
                    if (writer && active.load()) break;
                    if (writer) {
                        const bool added = job.render
                            ? [writer addRenderPipelineFunctionsWithDescriptor:job.render error:&error]
                            : [writer addComputePipelineFunctionsWithDescriptor:job.compute error:&error];
                        dirty |= added;
                    }
                    job.render = nil;
                    job.compute = nil;
                    job.ready.store(false, std::memory_order_relaxed);
                    taken.store(++cursor, std::memory_order_release);
                }
            }
            const bool finish = cursor == end && !active.load();
            if (finish || full.load()) {
                @autoreleasepool {
                    if (dirty && !full.load()) Seal(writer);
                    writer = nil;
                    dirty = false;
                }
            }
            lock.lock();
            if (finish) sealed = end;
            completed = ticket;
            lock.unlock();
            saved.notify_all();
        }
    }

    Parts Snapshot() {
        std::unique_lock lock{mutex};
        const auto end = issued.load();
        if (active.load() || end == sealed || full.load()) return parts;
        if (!worker.joinable()) {
            parts.reserve(MaxArchives);
            try {
                worker = std::thread([this] { @autoreleasepool { Run(); } });
            } catch (const std::system_error&) {
                return parts;
            }
        }
        if (completed == requested || end > target) {
            target = end;
            ++requested;
            ready.notify_one();
        }
        const auto ticket = requested;
        saved.wait(lock, [&] { return completed >= ticket; });
        return parts;
    }
};

PipelineUse::PipelineUse(PipelineCache* cache, uint32_t count)
    : store(cache ? cache->binary.get() : nullptr), previous(SinglePipeline) {
    SinglePipeline = count == 1;
    if (store) ++store->active;
}

PipelineUse::~PipelineUse() {
    if (store) --store->active;
    SinglePipeline = previous;
}

void PipelineCache::Load(id<MTLDevice> gpu, const VkPipelineCacheHeaderVersionOne& expected,
                         const void* data, size_t size) {
#if !TARGET_OS_SIMULATOR
    if (Enabled && gpu) binary = std::make_shared<BinaryStore>(gpu);
#endif
    if (!data || size < HeaderBytes + sizeof(Head)) return;
    auto* bytes = static_cast<const uint8_t*>(data);
    Head head;
    std::memcpy(&head, bytes + HeaderBytes, sizeof(head));
    size_t at = HeaderBytes + sizeof(head);
    if (head.bytes > MaxBytes || head.bytes > size - at) return;
    at += size_t(head.bytes);
    programs.Load(data, at);
    if (!binary || size - at < sizeof(ArchiveHeader) || std::memcmp(data, &expected, HeaderBytes) ||
        std::memcmp(head.magic, Magic, sizeof(Magic)) || head.format != FormatVersion || head.translator != Translator()) return;
    ArchiveHeader header;
    std::memcpy(&header, bytes + at, sizeof(header));
    at += sizeof(header);
    if (size - HeaderBytes - sizeof(Head) > MaxBytes) return;
    if (header.magic != ArchiveMagic || header.version != ArchiveVersion ||
        header.environment != binary->environment || header.count > MaxArchives || size - at > MaxBytes) return;
    for (uint64_t i = 0; i < header.count; ++i) {
        if (size - at < sizeof(ArchiveEntry)) return;
        ArchiveEntry entry;
        std::memcpy(&entry, bytes + at, sizeof(entry));
        at += sizeof(entry);
        if (!entry.length || entry.length > size - at) return;
        if (entry.digest == Digest::Of(bytes + at, entry.length)) {
            NSData* payload = [NSData dataWithBytes:bytes + at length:entry.length];
            binary->Import({entry.digest, payload, nil});
        }
        at += size_t(entry.length);
    }
}

void PipelineCache::Merge(const PipelineCache& other) {
    if (&other == this) return;
    programs.Merge(other.programs);
    if (!binary || !other.binary || binary->environment != other.binary->environment) return;
    for (const auto& part : other.binary->Snapshot()) binary->Import(part);
}

VkResult PipelineCache::Save(const VkPipelineCacheHeaderVersionOne& header, size_t* size, void* data) const {
    const auto parts = binary ? binary->Snapshot() : Parts{};
    const size_t capacity = data ? *size : 0;
    auto result = programs.Save(header, size, data);
    if (result != VK_SUCCESS) {
        if (data && capacity >= HeaderBytes) {
            std::memcpy(data, &header, HeaderBytes);
            *size = HeaderBytes;
        }
        return result;
    }
    if (parts.empty()) return VK_SUCCESS;
    ArchiveHeader tail;
    tail.environment = binary->environment;
    const size_t available = HeaderBytes + sizeof(Head) + MaxBytes - *size;
    size_t extra = sizeof(tail);
    for (const auto& part : parts) {
        const size_t bytes = sizeof(ArchiveEntry) + part.bytes.length;
        if (extra + bytes > available) break;
        extra += bytes;
        ++tail.count;
    }
    if (!tail.count) return VK_SUCCESS;
    if (data) {
        if (extra > capacity - *size) return VK_INCOMPLETE;
        auto* dest = static_cast<uint8_t*>(data) + *size;
        std::memcpy(dest, &tail, sizeof(tail));
        dest += sizeof(tail);
        for (size_t i = 0; i < tail.count; ++i) {
            const auto& part = parts[i];
            const ArchiveEntry entry{part.digest, part.bytes.length};
            std::memcpy(dest, &entry, sizeof(entry));
            dest += sizeof(entry);
            std::memcpy(dest, part.bytes.bytes, part.bytes.length);
            dest += part.bytes.length;
        }
    }
    *size += extra;
    return VK_SUCCESS;
}

NSArray<id<MTLBinaryArchive>>* PipelineCache::Readers() const {
    if (!binary) return nil;
    return binary->readers[binary->readerCount.load(std::memory_order_acquire)];
}

void PipelineCache::Record(MTLRenderPipelineDescriptor* desc) {
    if (binary) binary->Add(desc, nil);
}

void PipelineCache::Record(MTLComputePipelineDescriptor* desc) {
    if (binary) binary->Add(nil, desc);
}

}
