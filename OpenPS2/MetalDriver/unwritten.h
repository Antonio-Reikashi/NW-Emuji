// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "nwvk.h"

#include <span>
#include <unordered_map>

namespace nwvk {

struct PartRange {
    VkImageAspectFlags aspects = 0;
    uint32_t level = 0, levels = 1;
    uint32_t layer = 0, layers = 1;
};

struct Unwritten {
    explicit Unwritten(Image& image);

    bool Open() const noexcept { return left.load(std::memory_order_acquire) || shared.load(std::memory_order_relaxed); }

    uint32_t aspectCount = 1, levels = 1, layers = 1;
    uint32_t Parts() const noexcept { return aspectCount * levels * layers; }

    std::mutex mutex;
    Image* image;
    std::vector<bool> marks;
    bool reported = false;

    std::atomic<uint32_t> left{0};
    std::atomic<bool> shared{false};
    std::atomic<const void*> writer{};
};

struct Placement {
    std::mutex mutex;
    std::vector<Image*> images;
    void Add(Image& image);
    void Remove(Image& image);
};

struct DescriptorUse {
    uint32_t slot;
    bool storage;
    PartRange range;
    std::shared_ptr<Unwritten> image;
};

PartRange PartsOf(const ImageView& view, VkImageAspectFlags aspects);

void StartFirstUseReport();
void CountPresent();

class FirstUses {
public:
    enum class Reason : uint8_t { Sampled, Storage, CopySource, Partial };

    void Discard(const std::shared_ptr<Unwritten>& image, const PartRange& range);
    std::vector<uint32_t> Need(const std::shared_ptr<Unwritten>& image, const PartRange& range, Reason reason);
    void Fill(const std::shared_ptr<Unwritten>& image, const PartRange& range);
    bool MayStartEmpty(const std::shared_ptr<Unwritten>& image, const PartRange& range);

    id<MTLCommandBuffer> Settle(Device& device);
    void Reset() {
        entries_.clear();
        places_.clear();
    }

private:
    struct Entry {
        std::shared_ptr<Unwritten> image;
        std::vector<uint8_t> parts;
        Reason reason{};
    };
    Entry& Find(const std::shared_ptr<Unwritten>& image);
    std::vector<Entry> entries_;
    std::unordered_map<const Unwritten*, size_t> places_;
};

void EncodeZero(Device& device, id<MTLCommandBuffer> commands, const Image& image, std::span<const uint32_t> parts);

}
