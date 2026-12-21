// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "entries.h"
#include "unwritten.h"

#include <algorithm>

namespace nwvk {
namespace {

constexpr NSUInteger SetAlign = 64;

NSUInteger SetBytes(const DescriptorSetLayout& layout) {
    return (std::max<NSUInteger>(layout.bytes(), DescriptorSize) + SetAlign - 1) & ~(SetAlign - 1);
}

bool Immutable(VkDescriptorType type) {
    return type == VK_DESCRIPTOR_TYPE_SAMPLER || type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
}

template <class Apply>
void Walk(const DescriptorSetLayout& layout, uint32_t binding, uint32_t element, uint32_t count, Apply&& apply) {
    for (uint32_t done = 0; done < count && binding < layout.bindings.size(); ++binding, element = 0) {
        const auto& b = layout.bindings[binding];
        if (element >= b.count) continue;
        const uint32_t n = std::min(count - done, b.count - element);
        apply(b, element, n, done);
        done += n;
    }
}

DescriptorSet* MakeSet(DescriptorPool& pool, const DescriptorSetLayout& layout) {
    const NSUInteger bytes = SetBytes(layout);
    NSUInteger at = NSNotFound;
    for (auto it = pool.holes.begin(); it != pool.holes.end(); ++it) {
        if (it->bytes < bytes) continue;
        at = it->offset;
        it->offset += bytes;
        it->bytes -= bytes;
        if (!it->bytes) pool.holes.erase(it);
        break;
    }
    if (at == NSNotFound) {
        if (pool.cursor + bytes > pool.size) return nullptr;
        at = pool.cursor;
        pool.cursor += bytes;
    }
    auto set = std::make_unique<DescriptorSet>();
    set->pool = &pool;
    set->layout = &layout;
    set->offset = at;
    set->bytes = bytes;
    set->host = pool.host + at;
    set->index = uint32_t(pool.sets.size());

    const auto nulls = pool.device->nulls();
    auto* slots = reinterpret_cast<uint64_t*>(set->host);
    set->images.assign(layout.slots, nullptr);
    for (const auto& b : layout.bindings) {
        if (!b.count) continue;
        const VkDescriptorImageInfo none{};
        WriteDescriptors(nulls, slots + b.slot, set->images.data() + b.slot, set->uses, b.slot, b.type, b.count, 0, b.count, reinterpret_cast<const uint8_t*>(&none), 0,
                         b.immutableSamplers);
    }
    return pool.sets.emplace_back(std::move(set)).get();
}

}

uint32_t DescriptorSetLayout::SlotsPerDescriptor(VkDescriptorType type) noexcept {
    switch (type) {
    case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: return 2;
    default: return 1;
    }
}

DescriptorSet::DescriptorSet() = default;
DescriptorSet::~DescriptorSet() = default;

void WriteDescriptors(const NullHandles& nulls, uint64_t* out, const Image** images, std::vector<DescriptorUse>& uses, uint32_t first, VkDescriptorType type,
                      uint32_t bindingCount, uint32_t element, uint32_t count, const uint8_t* data, size_t stride,
                      const std::vector<Sampler*>& immutableSamplers) noexcept {
    const auto note = [&](uint32_t at, const ImageView* view, bool storage) {
        images[at] = view ? view->image : nullptr;
        if (!uses.empty()) std::erase_if(uses, [&](const DescriptorUse& use) { return use.slot == first + at; });
        if (view && view->image->unwritten && view->image->unwritten->Open())
            uses.push_back({first + at, storage, PartsOf(*view, view->range.aspectMask), view->image->unwritten});
    };
    switch (type) {
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto& info = *reinterpret_cast<const VkDescriptorBufferInfo*>(data);
            out[element + i] = info.buffer ? From<Buffer>(info.buffer)->address + info.offset : nulls.buffer;
        }
        break;
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto& info = *reinterpret_cast<const VkDescriptorBufferInfo*>(data);
            const auto* buffer = From<Buffer>(info.buffer);
            out[element + i] = buffer ? buffer->address + info.offset : nulls.buffer;
            out[bindingCount + element + i] =
                !buffer ? 0 : info.range == VK_WHOLE_SIZE ? buffer->size - info.offset : info.range;
        }
        break;
    case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
    case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto view = *reinterpret_cast<const VkBufferView*>(data);
            out[element + i] = view ? From<BufferView>(view)->handle : 0;
        }
        break;
    case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto& info = *reinterpret_cast<const VkDescriptorImageInfo*>(data);
            const auto* view = From<ImageView>(info.imageView);
            out[element + i] = view ? view->sampledHandle : 0;
            note(element + i, view, false);
            const Sampler* sampler = immutableSamplers.empty() ? From<Sampler>(info.sampler) : immutableSamplers[element + i];
            out[bindingCount + element + i] = sampler ? sampler->handle : nulls.sampler;
        }
        break;
    case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto& info = *reinterpret_cast<const VkDescriptorImageInfo*>(data);
            const auto* view = From<ImageView>(info.imageView);
            out[element + i] = view ? view->sampledHandle : 0;
            note(element + i, view, false);
        }
        break;
    case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
    case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto& info = *reinterpret_cast<const VkDescriptorImageInfo*>(data);
            const auto* view = From<ImageView>(info.imageView);
            out[element + i] = view ? view->storageHandle : 0;
            note(element + i, view, true);
        }
        break;
    case VK_DESCRIPTOR_TYPE_SAMPLER:
        for (uint32_t i = 0; i < count; ++i, data += stride) {
            const auto& info = *reinterpret_cast<const VkDescriptorImageInfo*>(data);
            const Sampler* sampler = immutableSamplers.empty() ? From<Sampler>(info.sampler) : immutableSamplers[element + i];
            out[element + i] = sampler ? sampler->handle : nulls.sampler;
        }
        break;
    default: break;
    }
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateDescriptorSetLayout(VkDevice, const VkDescriptorSetLayoutCreateInfo* info,
                                                           const VkAllocationCallbacks*, VkDescriptorSetLayout* out) {
    auto layout = std::make_unique<DescriptorSetLayout>();
    layout->push = info->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;
    for (uint32_t i = 0; i < info->bindingCount; ++i) {
        const auto& in = info->pBindings[i];
        if (in.binding >= layout->bindings.size()) layout->bindings.resize(in.binding + 1);
        auto& b = layout->bindings[in.binding];
        b.type = in.descriptorType;
        b.count = in.descriptorCount;
        b.stages = in.stageFlags;
        if (in.pImmutableSamplers && Immutable(in.descriptorType))
            for (uint32_t s = 0; s < in.descriptorCount; ++s) b.immutableSamplers.push_back(From<Sampler>(in.pImmutableSamplers[s]));
    }
    for (auto& b : layout->bindings) {
        b.slot = layout->slots;
        layout->slots += b.count * DescriptorSetLayout::SlotsPerDescriptor(b.type);
    }
    *out = To<VkDescriptorSetLayout>(layout.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyDescriptorSetLayout(VkDevice, VkDescriptorSetLayout layout, const VkAllocationCallbacks*) {
    delete From<DescriptorSetLayout>(layout);
}

VKAPI_ATTR void VKAPI_CALL vkGetDescriptorSetLayoutSupport(VkDevice, const VkDescriptorSetLayoutCreateInfo*,
                                                           VkDescriptorSetLayoutSupport* out) {
    out->supported = VK_TRUE;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineLayout(VkDevice, const VkPipelineLayoutCreateInfo* info,
                                                      const VkAllocationCallbacks*, VkPipelineLayout* out) {
    if (info->setLayoutCount > MaxSets) return Fail(VK_ERROR_OUT_OF_HOST_MEMORY, "%u descriptor sets", info->setLayoutCount);
    auto layout = std::make_unique<PipelineLayout>();
    layout->setCount = info->setLayoutCount;
    for (uint32_t i = 0; i < info->setLayoutCount; ++i)
        if (info->pSetLayouts[i]) layout->sets[i] = *From<DescriptorSetLayout>(info->pSetLayouts[i]);
    for (uint32_t i = 0; i < info->pushConstantRangeCount; ++i)
        layout->pushBytes = std::max(layout->pushBytes, info->pPushConstantRanges[i].offset + info->pPushConstantRanges[i].size);
    *out = To<VkPipelineLayout>(layout.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyPipelineLayout(VkDevice, VkPipelineLayout layout, const VkAllocationCallbacks*) {
    delete From<PipelineLayout>(layout);
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateDescriptorPool(VkDevice handle, const VkDescriptorPoolCreateInfo* info,
                                                      const VkAllocationCallbacks*, VkDescriptorPool* out) {
    @autoreleasepool {
        auto* device = From<Device>(handle);
        auto pool = std::make_unique<DescriptorPool>();
        pool->device = device;
        pool->flags = info->flags;
        pool->maxSets = info->maxSets;
        pool->size = info->maxSets * SetAlign;
        for (uint32_t i = 0; i < info->poolSizeCount; ++i)
            pool->size += NSUInteger(info->pPoolSizes[i].descriptorCount) *
                          DescriptorSetLayout::SlotsPerDescriptor(info->pPoolSizes[i].type) * DescriptorSize;
        pool->buffer = [device->mtl newBufferWithLength:pool->size
                                                options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked];
        if (!pool->buffer) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "descriptor pool of %lu bytes", (unsigned long)pool->size);
        pool->host = static_cast<uint8_t*>(pool->buffer.contents);
        pool->address = pool->buffer.gpuAddress;
        device->MakeResident(pool->buffer);
        *out = To<VkDescriptorPool>(pool.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyDescriptorPool(VkDevice device, VkDescriptorPool pool, const VkAllocationCallbacks*) {
    if (!pool) return;
    @autoreleasepool {
        From<Device>(device)->EndResidency(From<DescriptorPool>(pool)->buffer);
        delete From<DescriptorPool>(pool);
    }
}

VKAPI_ATTR VkResult VKAPI_CALL vkResetDescriptorPool(VkDevice, VkDescriptorPool handle, VkDescriptorPoolResetFlags) {
    auto* pool = From<DescriptorPool>(handle);
    pool->sets.clear();
    pool->holes.clear();
    pool->cursor = 0;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkAllocateDescriptorSets(VkDevice device, const VkDescriptorSetAllocateInfo* info,
                                                        VkDescriptorSet* out) {
    auto* pool = From<DescriptorPool>(info->descriptorPool);
    for (uint32_t i = 0; i < info->descriptorSetCount; ++i) {
        auto* set = pool->sets.size() < pool->maxSets ? MakeSet(*pool, *From<DescriptorSetLayout>(info->pSetLayouts[i])) : nullptr;
        if (!set) {
            if (i) vkFreeDescriptorSets(device, info->descriptorPool, i, out);
            std::fill_n(out, info->descriptorSetCount, VkDescriptorSet{});
            return VK_ERROR_OUT_OF_POOL_MEMORY;
        }
        out[i] = To<VkDescriptorSet>(set);
    }
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkFreeDescriptorSets(VkDevice, VkDescriptorPool handle, uint32_t count,
                                                    const VkDescriptorSet* sets) {
    auto* pool = From<DescriptorPool>(handle);
    for (uint32_t i = 0; i < count; ++i) {
        auto* set = From<DescriptorSet>(sets[i]);
        if (!set) continue;
        pool->holes.push_back({set->offset, set->bytes});
        const uint32_t index = set->index;
        std::swap(pool->sets[index], pool->sets.back());
        pool->sets[index]->index = index;
        pool->sets.pop_back();
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkUpdateDescriptorSets(VkDevice device, uint32_t writeCount, const VkWriteDescriptorSet* writes,
                                                  uint32_t copyCount, const VkCopyDescriptorSet* copies) {
    const auto nulls = From<Device>(device)->nulls();
    for (uint32_t i = 0; i < writeCount; ++i) {
        const auto& w = writes[i];
        auto* set = From<DescriptorSet>(w.dstSet);
        WriteSet(nulls, *set->layout, reinterpret_cast<uint64_t*>(set->host), set->images.data(), set->uses, w);
    }
    for (uint32_t i = 0; i < copyCount; ++i) {
        const auto& c = copies[i];
        const auto* from = From<DescriptorSet>(c.srcSet);
        auto* to = From<DescriptorSet>(c.dstSet);
        const auto& source = from->layout->bindings[c.srcBinding];
        const auto& target = to->layout->bindings[c.dstBinding];
        const auto* in = reinterpret_cast<const uint64_t*>(from->host) + source.slot;
        auto* dst = reinterpret_cast<uint64_t*>(to->host) + target.slot;
        for (uint32_t part = 0; part < DescriptorSetLayout::SlotsPerDescriptor(source.type); ++part) {
            const uint32_t first = part * source.count + c.srcArrayElement, offset_ = part * target.count + c.dstArrayElement;
            std::copy_n(in + first, c.descriptorCount, dst + offset_);
            std::copy_n(from->images.data() + source.slot + first, c.descriptorCount, to->images.data() + target.slot + offset_);
            const uint32_t begin = source.slot + first, place = target.slot + offset_;
            std::erase_if(to->uses, [&](const DescriptorUse& use) { return use.slot >= place && use.slot < place + c.descriptorCount; });
            for (DescriptorUse use : std::vector<DescriptorUse>(from->uses)) {
                if (use.slot < begin || use.slot >= begin + c.descriptorCount) continue;
                use.slot += place - begin;
                to->uses.push_back(std::move(use));
            }
        }
    }
}

void WriteSet(const NullHandles& nulls, const DescriptorSetLayout& layout, uint64_t* slots, const Image** images,
              std::vector<DescriptorUse>& uses, const VkWriteDescriptorSet& w) noexcept {
    const uint8_t* data = nullptr;
    size_t stride = 0;
    switch (w.descriptorType) {
    case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
    case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
        data = reinterpret_cast<const uint8_t*>(w.pTexelBufferView);
        stride = sizeof(VkBufferView);
        break;
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
        data = reinterpret_cast<const uint8_t*>(w.pBufferInfo);
        stride = sizeof(VkDescriptorBufferInfo);
        break;
    default:
        data = reinterpret_cast<const uint8_t*>(w.pImageInfo);
        stride = sizeof(VkDescriptorImageInfo);
        break;
    }
    Walk(layout, w.dstBinding, w.dstArrayElement, w.descriptorCount,
         [&](const SetLayoutBinding& b, uint32_t element, uint32_t count, uint32_t done) {
             WriteDescriptors(nulls, slots + b.slot, images + b.slot, uses, b.slot, w.descriptorType, b.count, element, count, data + done * stride, stride,
                              b.immutableSamplers);
         });
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateDescriptorUpdateTemplate(VkDevice, const VkDescriptorUpdateTemplateCreateInfo* info,
                                                                const VkAllocationCallbacks*, VkDescriptorUpdateTemplate* out) {
    auto t = std::make_unique<UpdateTemplate>();
    if (info->templateType == VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS)
        t->layout = From<PipelineLayout>(info->pipelineLayout)->sets[info->set], t->bindPoint = info->pipelineBindPoint;
    else
        t->layout = *From<DescriptorSetLayout>(info->descriptorSetLayout);
    for (uint32_t i = 0; i < info->descriptorUpdateEntryCount; ++i) {
        const auto& e = info->pDescriptorUpdateEntries[i];
        Walk(t->layout, e.dstBinding, e.dstArrayElement, e.descriptorCount,
             [&](const SetLayoutBinding& b, uint32_t element, uint32_t count, uint32_t done) {
                 t->entries.push_back({.type = e.descriptorType,
                                       .binding = uint32_t(&b - t->layout.bindings.data()),
                                       .element = element,
                                       .count = count,
                                       .offset = e.offset + done * e.stride,
                                       .stride = e.stride});
             });
    }
    *out = To<VkDescriptorUpdateTemplate>(t.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyDescriptorUpdateTemplate(VkDevice, VkDescriptorUpdateTemplate t, const VkAllocationCallbacks*) {
    delete From<UpdateTemplate>(t);
}

void ApplyTemplate(const NullHandles& nulls, const UpdateTemplate& t, uint64_t* slots, const Image** images,
                   std::vector<DescriptorUse>& uses, const void* data) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (const auto& e : t.entries) {
        const auto& b = t.layout.bindings[e.binding];
        WriteDescriptors(nulls, slots + b.slot, images + b.slot, uses, b.slot, e.type, b.count, e.element, e.count, bytes + e.offset, e.stride, b.immutableSamplers);
    }
}

VKAPI_ATTR void VKAPI_CALL vkUpdateDescriptorSetWithTemplate(VkDevice device, VkDescriptorSet set, VkDescriptorUpdateTemplate t,
                                                             const void* data) {
    auto* target = From<DescriptorSet>(set);
    ApplyTemplate(From<Device>(device)->nulls(), *From<UpdateTemplate>(t), reinterpret_cast<uint64_t*>(target->host), target->images.data(), target->uses, data);
}

}
