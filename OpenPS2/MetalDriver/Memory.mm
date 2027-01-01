// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "entries.h"
#include "unwritten.h"

#include <algorithm>
#include <cfloat>

namespace nwvk {
namespace {

constexpr NSUInteger PageBytes = 16384;
constexpr uint32_t SharedType = 1;
constexpr uint32_t AllTypes = 0b11;

NSUInteger AlignUp(NSUInteger value, NSUInteger align) { return (value + align - 1) & ~(align - 1); }

MTLStorageMode Storage(uint32_t type) {
    return type == SharedType ? MTLStorageModeShared : MTLStorageModePrivate;
}

MTLResourceOptions Options(uint32_t type) {
    return (type == SharedType ? MTLResourceStorageModeShared : MTLResourceStorageModePrivate) |
           MTLResourceHazardTrackingModeUntracked;
}

NSUInteger LinearPitch(id<MTLDevice> mtl, const Image& image) {
    const NSUInteger row = (image.extent.width + image.info->blockWidth - 1) / image.info->blockWidth * image.info->blockBytes;
    return AlignUp(row, std::max<NSUInteger>([mtl minimumLinearTextureAlignmentForPixelFormat:image.info->pixel], 16));
}

bool Atomic(VkFormat format) {
    return format == VK_FORMAT_R32_UINT || format == VK_FORMAT_R32_SINT || format == VK_FORMAT_R32G32_UINT;
}

MTLTextureUsage Usage(id<MTLDevice> mtl, const VkImageCreateInfo& info, const FormatInfo& format) {
    MTLTextureUsage usage = MTLTextureUsageShaderRead;
    const auto features = OptimalFeatures(mtl, info.format);
    if (info.usage & VK_IMAGE_USAGE_STORAGE_BIT) {
        usage |= MTLTextureUsageShaderWrite;
        if (Atomic(info.format)) usage |= MTLTextureUsageShaderAtomic;
    }
    constexpr VkImageUsageFlags targets = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                          VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    constexpr VkFormatFeatureFlags2 renderable =
        VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT;
    if ((info.usage & targets) && (features & renderable)) usage |= MTLTextureUsageRenderTarget;
    if ((info.flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) || (format.depth() && format.stencil()))
        usage |= MTLTextureUsagePixelFormatView;
    return usage;
}

MTLTextureDescriptor* Describe(id<MTLDevice> mtl, const VkImageCreateInfo& info, const FormatInfo& format) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor new];
    d.pixelFormat = format.pixel;
    d.width = info.extent.width;
    d.height = info.extent.height;
    d.depth = info.extent.depth;
    d.mipmapLevelCount = info.mipLevels;
    d.arrayLength = info.arrayLayers;
    d.sampleCount = info.samples;
    if (info.imageType == VK_IMAGE_TYPE_3D) d.textureType = MTLTextureType3D;
    else if (info.samples > 1) d.textureType = info.arrayLayers > 1 ? MTLTextureType2DMultisampleArray : MTLTextureType2DMultisample;
    else d.textureType = info.arrayLayers > 1 ? MTLTextureType2DArray : MTLTextureType2D;
    d.usage = Usage(mtl, info, format);
    d.hazardTrackingMode = MTLHazardTrackingModeUntracked;
    d.storageMode = MTLStorageModePrivate;
    return d;
}

void Requirements(const Image& image, VkMemoryRequirements& out) {
    out.size = image.footprint.size;
    out.alignment = std::max<VkDeviceSize>(image.footprint.align, 16);
    out.memoryTypeBits = image.linear ? 1u << SharedType : AllTypes;
}

bool Setup(Device& device, const VkImageCreateInfo& info, Image& image) {
    image.device = &device;
    image.type = info.imageType;
    image.flags = info.flags;
    image.format = info.format;
    image.info = &Format(info.format);
    image.extent = info.extent;
    image.levels = info.mipLevels;
    image.layers = info.arrayLayers;
    image.samples = info.samples;
    image.usage = info.usage;
    if (image.info->pixel == MTLPixelFormatInvalid) return false;
    image.descriptor = Describe(device.mtl, info, *image.info);
    if (info.tiling == VK_IMAGE_TILING_LINEAR) {
        image.linear = true;
        image.descriptor.storageMode = MTLStorageModeShared;
        const NSUInteger rows = (info.extent.height + image.info->blockHeight - 1) / image.info->blockHeight;
        image.footprint.size = LinearPitch(device.mtl, image) * rows;
        image.footprint.align = std::max<NSUInteger>([device.mtl minimumLinearTextureAlignmentForPixelFormat:image.info->pixel], 16);
    } else {
        image.footprint = [device.mtl heapTextureSizeAndAlignWithDescriptor:image.descriptor];
    }
    return true;
}

void Requirements(id<MTLDevice> mtl, VkDeviceSize size, VkMemoryRequirements& out) {
    const auto place = [mtl heapBufferSizeAndAlignWithLength:std::max<NSUInteger>(size, 1) options:Options(SharedType)];
    out.alignment = std::max<VkDeviceSize>(place.align, 256);
    out.size = AlignUp(place.size, out.alignment);
    out.memoryTypeBits = AllTypes;
}

void DedicatedHint(void* next) {
    for (auto* p = static_cast<VkBaseOutStructure*>(next); p; p = p->pNext) {
        if (p->sType != VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS) continue;
        auto* d = reinterpret_cast<VkMemoryDedicatedRequirements*>(p);
        d->prefersDedicatedAllocation = d->requiresDedicatedAllocation = VK_FALSE;
    }
}

uint64_t Raw(MTLResourceID id) { return id._impl; }

MTLTextureSwizzle Channel(VkComponentSwizzle swizzle, MTLTextureSwizzle identity) {
    switch (swizzle) {
    case VK_COMPONENT_SWIZZLE_ZERO: return MTLTextureSwizzleZero;
    case VK_COMPONENT_SWIZZLE_ONE: return MTLTextureSwizzleOne;
    case VK_COMPONENT_SWIZZLE_R: return MTLTextureSwizzleRed;
    case VK_COMPONENT_SWIZZLE_G: return MTLTextureSwizzleGreen;
    case VK_COMPONENT_SWIZZLE_B: return MTLTextureSwizzleBlue;
    case VK_COMPONENT_SWIZZLE_A: return MTLTextureSwizzleAlpha;
    default: return identity;
    }
}

MTLTextureSwizzleChannels Compose(const VkComponentMapping& map, const MTLTextureSwizzleChannels& format) {
    const auto pick = [&](MTLTextureSwizzle s) {
        switch (s) {
        case MTLTextureSwizzleRed: return format.red;
        case MTLTextureSwizzleGreen: return format.green;
        case MTLTextureSwizzleBlue: return format.blue;
        case MTLTextureSwizzleAlpha: return format.alpha;
        default: return s;
        }
    };
    return MTLTextureSwizzleChannelsMake(pick(Channel(map.r, MTLTextureSwizzleRed)), pick(Channel(map.g, MTLTextureSwizzleGreen)),
                                         pick(Channel(map.b, MTLTextureSwizzleBlue)), pick(Channel(map.a, MTLTextureSwizzleAlpha)));
}

bool Identity(const MTLTextureSwizzleChannels& s) {
    return s.red == MTLTextureSwizzleRed && s.green == MTLTextureSwizzleGreen && s.blue == MTLTextureSwizzleBlue &&
           s.alpha == MTLTextureSwizzleAlpha;
}

MTLTextureType ViewType(VkImageViewType type, uint32_t samples) {
    switch (type) {
    case VK_IMAGE_VIEW_TYPE_3D: return MTLTextureType3D;
    case VK_IMAGE_VIEW_TYPE_CUBE: return MTLTextureTypeCube;
    case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY: return MTLTextureTypeCubeArray;
    case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
    case VK_IMAGE_VIEW_TYPE_2D_ARRAY: return samples > 1 ? MTLTextureType2DMultisampleArray : MTLTextureType2DArray;
    default: return samples > 1 ? MTLTextureType2DMultisample : MTLTextureType2D;
    }
}

MTLCompareFunction Compare(VkCompareOp op) { return MTLCompareFunction(op); }
static_assert(int(MTLCompareFunctionNever) == VK_COMPARE_OP_NEVER && int(MTLCompareFunctionLess) == VK_COMPARE_OP_LESS &&
              int(MTLCompareFunctionEqual) == VK_COMPARE_OP_EQUAL && int(MTLCompareFunctionLessEqual) == VK_COMPARE_OP_LESS_OR_EQUAL &&
              int(MTLCompareFunctionGreater) == VK_COMPARE_OP_GREATER && int(MTLCompareFunctionNotEqual) == VK_COMPARE_OP_NOT_EQUAL &&
              int(MTLCompareFunctionGreaterEqual) == VK_COMPARE_OP_GREATER_OR_EQUAL && int(MTLCompareFunctionAlways) == VK_COMPARE_OP_ALWAYS);

MTLSamplerAddressMode Address(VkSamplerAddressMode mode) {
    switch (mode) {
    case VK_SAMPLER_ADDRESS_MODE_REPEAT: return MTLSamplerAddressModeRepeat;
    case VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT: return MTLSamplerAddressModeMirrorRepeat;
    case VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER: return MTLSamplerAddressModeClampToBorderColor;
    case VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE: return MTLSamplerAddressModeMirrorClampToEdge;
    default: return MTLSamplerAddressModeClampToEdge;
    }
}

}

VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(VkDevice handle, const VkMemoryAllocateInfo* info,
                                                const VkAllocationCallbacks*, VkDeviceMemory* out) {
    @autoreleasepool {
        auto* device = From<Device>(handle);
        auto memory = std::make_unique<Memory>();
        memory->placement = std::make_shared<Placement>();
        memory->device = device;
        memory->type = info->memoryTypeIndex;
        memory->size = AlignUp(info->allocationSize, PageBytes);
        MTLHeapDescriptor* d = [MTLHeapDescriptor new];
        d.type = MTLHeapTypePlacement;
        d.size = memory->size;
        d.storageMode = Storage(memory->type);
        d.hazardTrackingMode = MTLHazardTrackingModeUntracked;
        memory->heap = [device->mtl newHeapWithDescriptor:d];
        if (!memory->heap) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "heap of %llu bytes", memory->size);
        if (memory->type == SharedType && memory->size <= device->mtl.maxBufferLength)
            memory->buffer = [memory->heap newBufferWithLength:memory->size options:Options(memory->type) offset:0];
        if (memory->type == SharedType) {
            if (!memory->buffer) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "mappable buffer of %llu bytes", memory->size);
            memory->host = static_cast<uint8_t*>(memory->buffer.contents);
        }
        device->MakeResident(memory->heap);
        *out = To<VkDeviceMemory>(memory.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice handle, VkDeviceMemory memory, const VkAllocationCallbacks*) {
    if (!memory) return;
    @autoreleasepool {
        From<Device>(handle)->EndResidency(From<Memory>(memory)->heap);
        delete From<Memory>(memory);
    }
}

VKAPI_ATTR VkResult VKAPI_CALL vkMapMemory(VkDevice, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize,
                                           VkMemoryMapFlags, void** out) {
    auto* host = From<Memory>(memory)->host;
    if (!host) return VK_ERROR_MEMORY_MAP_FAILED;
    *out = host + offset;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkUnmapMemory(VkDevice, VkDeviceMemory) {}

VKAPI_ATTR VkResult VKAPI_CALL vkFlushMappedMemoryRanges(VkDevice, uint32_t, const VkMappedMemoryRange*) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkInvalidateMappedMemoryRanges(VkDevice, uint32_t, const VkMappedMemoryRange*) {
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkGetDeviceMemoryCommitment(VkDevice, VkDeviceMemory memory, VkDeviceSize* out) {
    *out = From<Memory>(memory)->size;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*,
                                              VkBuffer* out) {
    auto buffer = std::make_unique<Buffer>();
    buffer->size = info->size;
    buffer->usage = info->usage;
    *out = To<VkBuffer>(buffer.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<Buffer>(buffer); }
}

VKAPI_ATTR void VKAPI_CALL vkGetBufferMemoryRequirements(VkDevice device, VkBuffer buffer, VkMemoryRequirements* out) {
    Requirements(From<Device>(device)->mtl, From<Buffer>(buffer)->size, *out);
}

VKAPI_ATTR void VKAPI_CALL vkGetBufferMemoryRequirements2(VkDevice device, const VkBufferMemoryRequirementsInfo2* info,
                                                          VkMemoryRequirements2* out) {
    vkGetBufferMemoryRequirements(device, info->buffer, &out->memoryRequirements);
    DedicatedHint(out->pNext);
}

VKAPI_ATTR void VKAPI_CALL vkGetDeviceBufferMemoryRequirements(VkDevice device, const VkDeviceBufferMemoryRequirements* info,
                                                               VkMemoryRequirements2* out) {
    Requirements(From<Device>(device)->mtl, info->pCreateInfo->size, out->memoryRequirements);
    DedicatedHint(out->pNext);
}

VKAPI_ATTR VkResult VKAPI_CALL vkBindBufferMemory(VkDevice, VkBuffer handle, VkDeviceMemory memory, VkDeviceSize offset) {
    auto* buffer = From<Buffer>(handle);
    buffer->memory = From<Memory>(memory);
    @autoreleasepool {
        buffer->mtl = [buffer->memory->heap newBufferWithLength:std::max<NSUInteger>(buffer->size, 1)
                                                        options:Options(buffer->memory->type)
                                                         offset:offset];
    }
    if (!buffer->mtl) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "buffer of %llu bytes at offset %llu", buffer->size, offset);
    buffer->base = 0;
    buffer->address = buffer->mtl.gpuAddress;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkBindBufferMemory2(VkDevice device, uint32_t count, const VkBindBufferMemoryInfo* info) {
    for (uint32_t i = 0; i < count; ++i)
        if (const auto r = vkBindBufferMemory(device, info[i].buffer, info[i].memory, info[i].memoryOffset)) return r;
    return VK_SUCCESS;
}

VKAPI_ATTR VkDeviceAddress VKAPI_CALL vkGetBufferDeviceAddress(VkDevice, const VkBufferDeviceAddressInfo* info) {
    return From<Buffer>(info->buffer)->address;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateBufferView(VkDevice, const VkBufferViewCreateInfo* info,
                                                  const VkAllocationCallbacks*, VkBufferView* out) {
    @autoreleasepool {
        auto view = std::make_unique<BufferView>();
        view->buffer = From<Buffer>(info->buffer);
        const auto& format = Format(info->format);
        if (format.pixel == MTLPixelFormatInvalid || format.compressed())
            return Fail(VK_ERROR_FORMAT_NOT_SUPPORTED, "texel buffer format %d", int(info->format));
        const auto bytes = info->range == VK_WHOLE_SIZE ? view->buffer->size - info->offset : info->range;
        const NSUInteger texels = std::max<NSUInteger>(bytes / format.blockBytes, 1);
        MTLTextureUsage usage = MTLTextureUsageShaderRead;
        if (view->buffer->usage & VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT) {
            usage |= MTLTextureUsageShaderWrite;
            if (Atomic(info->format)) usage |= MTLTextureUsageShaderAtomic;
        }
        MTLTextureDescriptor* d = [MTLTextureDescriptor textureBufferDescriptorWithPixelFormat:format.pixel
                                                                                        width:texels
                                                                              resourceOptions:Options(view->buffer->memory->type)
                                                                                        usage:usage];
        if (format.swizzled) d.swizzle = format.swizzle;
        view->texture = [view->buffer->mtl newTextureWithDescriptor:d
                                                             offset:view->buffer->base + info->offset
                                                        bytesPerRow:AlignUp(texels * format.blockBytes, 16)];
        if (!view->texture) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "texel buffer of %lu texels", (unsigned long)texels);
        view->handle = Raw(view->texture.gpuResourceID);
        *out = To<VkBufferView>(view.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyBufferView(VkDevice, VkBufferView view, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<BufferView>(view); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateImage(VkDevice device, const VkImageCreateInfo* info, const VkAllocationCallbacks*,
                                             VkImage* out) {
    @autoreleasepool {
        auto image = std::make_unique<Image>();
        if (!Setup(*From<Device>(device), *info, *image))
            return Fail(VK_ERROR_FORMAT_NOT_SUPPORTED, "image format %d", int(info->format));
        *out = To<VkImage>(image.release());
    }
    return VK_SUCCESS;
}

id<MTLTexture> Image::As(const FormatInfo& format) {
    const auto plain = [](const FormatInfo& f) { return f.aspects == VK_IMAGE_ASPECT_COLOR_BIT && !f.compressed(); };
    if (!(texture.usage & MTLTextureUsagePixelFormatView) || !plain(*info) || !plain(format) || format.blockBytes != info->blockBytes)
        return nil;
    std::scoped_lock lock{viewsMutex};
    for (const auto& [pixel, view] : views)
        if (pixel == format.pixel) return view;
    return views.emplace_back(format.pixel, [texture newTextureViewWithPixelFormat:format.pixel]).second;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyImage(VkDevice, VkImage handle, const VkAllocationCallbacks*) {
    @autoreleasepool {
        auto* image = From<Image>(handle);
        if (image && image->placement) image->placement->Remove(*image);
        if (image && image->unwritten) {
            std::scoped_lock lock{image->unwritten->mutex};
            image->unwritten->image = nullptr;
        }
        delete image;
    }
}

VKAPI_ATTR void VKAPI_CALL vkGetImageMemoryRequirements(VkDevice, VkImage image, VkMemoryRequirements* out) {
    Requirements(*From<Image>(image), *out);
}

VKAPI_ATTR void VKAPI_CALL vkGetImageMemoryRequirements2(VkDevice device, const VkImageMemoryRequirementsInfo2* info,
                                                         VkMemoryRequirements2* out) {
    vkGetImageMemoryRequirements(device, info->image, &out->memoryRequirements);
    DedicatedHint(out->pNext);
}

VKAPI_ATTR void VKAPI_CALL vkGetDeviceImageMemoryRequirements(VkDevice device, const VkDeviceImageMemoryRequirements* info,
                                                              VkMemoryRequirements2* out) {
    @autoreleasepool {
        Image image;
        out->memoryRequirements = {};
        if (Setup(*From<Device>(device), *info->pCreateInfo, image))
            Requirements(image, out->memoryRequirements);
        DedicatedHint(out->pNext);
    }
}

VKAPI_ATTR void VKAPI_CALL vkGetImageSparseMemoryRequirements(VkDevice, VkImage, uint32_t* count,
                                                              VkSparseImageMemoryRequirements*) {
    *count = 0;
}

VKAPI_ATTR VkResult VKAPI_CALL vkBindImageMemory(VkDevice handle, VkImage image_, VkDeviceMemory memory_, VkDeviceSize offset) {
    @autoreleasepool {
        auto* device = From<Device>(handle);
        auto* image = From<Image>(image_);
        auto* memory = From<Memory>(memory_);
        image->memory = memory;
        image->offset = offset;
        image->descriptor.storageMode = Storage(memory->type);
        if (image->linear) {
            image->texture = [memory->buffer newTextureWithDescriptor:image->descriptor
                                                               offset:offset
                                                          bytesPerRow:LinearPitch(device->mtl, *image)];
        } else {
            image->texture = [memory->heap newTextureWithDescriptor:image->descriptor offset:offset];
        }
        if (!image->texture) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "image %ux%u format %d", image->extent.width,
                                         image->extent.height, int(image->format));
        if (!image->linear) image->unwritten = std::make_shared<Unwritten>(*image);
        image->placement = memory->placement;
        image->placement->Add(*image);
    }
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkBindImageMemory2(VkDevice device, uint32_t count, const VkBindImageMemoryInfo* info) {
    for (uint32_t i = 0; i < count; ++i)
        if (const auto r = vkBindImageMemory(device, info[i].image, info[i].memory, info[i].memoryOffset)) return r;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkGetImageSubresourceLayout(VkDevice device, VkImage handle, const VkImageSubresource*,
                                                       VkSubresourceLayout* out) {
    const auto* image = From<Image>(handle);
    *out = {};
    if (!image->linear) return;
    out->rowPitch = LinearPitch(From<Device>(device)->mtl, *image);
    out->size = out->arrayPitch = out->depthPitch = image->footprint.size;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(VkDevice, const VkImageViewCreateInfo* info, const VkAllocationCallbacks*,
                                                 VkImageView* out) {
    @autoreleasepool {
        auto view = std::make_unique<ImageView>();
        Image* image = From<Image>(info->image);
        view->image = image;
        view->format = info->format == VK_FORMAT_UNDEFINED ? image->format : info->format;
        view->info = &Format(view->format);
        view->type = info->viewType;
        view->range = info->subresourceRange;
        auto& range = view->range;
        if (range.levelCount == VK_REMAINING_MIP_LEVELS) range.levelCount = image->levels - range.baseMipLevel;
        const bool volume = image->type == VK_IMAGE_TYPE_3D;
        const uint32_t slices = volume ? std::max(image->extent.depth >> range.baseMipLevel, 1u) : image->layers;
        if (range.layerCount == VK_REMAINING_ARRAY_LAYERS) range.layerCount = slices - range.baseArrayLayer;

        MTLPixelFormat pixel = view->info->pixel;
        if (pixel == MTLPixelFormatInvalid) return Fail(VK_ERROR_FORMAT_NOT_SUPPORTED, "view format %d", int(view->format));
        MTLPixelFormat sampledPixel = pixel;
        if (range.aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT && pixel == MTLPixelFormatDepth32Float_Stencil8)
            sampledPixel = MTLPixelFormatX32_Stencil8;

        id<MTLTexture> base = image->texture;
        view->attachment = base.pixelFormat == pixel ? base : [base newTextureViewWithPixelFormat:pixel];
        view->level = range.baseMipLevel;
        view->slice = volume ? 0 : range.baseArrayLayer;
        view->depthPlane = volume ? range.baseArrayLayer : 0;
        view->layerCount = range.layerCount;

        MTLTextureSwizzleChannels format = view->info->swizzle;
        if (view->info->aspects != VK_IMAGE_ASPECT_COLOR_BIT)
            format = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed, MTLTextureSwizzleZero, MTLTextureSwizzleZero, MTLTextureSwizzleOne);
        const auto swizzle = Compose(info->components, format);

        const bool sampleable = !volume || info->viewType == VK_IMAGE_VIEW_TYPE_3D;
        if (sampleable) {
            const MTLTextureType type = ViewType(info->viewType, image->samples);
            const NSRange levels = NSMakeRange(range.baseMipLevel, range.levelCount);
            const NSRange layers = volume ? NSMakeRange(0, 1) : NSMakeRange(range.baseArrayLayer, range.layerCount);
            const bool whole = type == base.textureType && sampledPixel == base.pixelFormat && levels.location == 0 &&
                               levels.length == base.mipmapLevelCount && layers.location == 0 &&
                               layers.length == base.arrayLength;
            view->storage = whole ? base
                                  : [base newTextureViewWithPixelFormat:sampledPixel textureType:type levels:levels slices:layers];
            view->sampled = Identity(swizzle) ? view->storage
                                              : [base newTextureViewWithPixelFormat:sampledPixel
                                                                        textureType:type
                                                                             levels:levels
                                                                             slices:layers
                                                                            swizzle:swizzle];
            if (!view->storage || !view->sampled || !view->attachment)
                return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "view format %d of image format %d", int(view->format), int(image->format));
            view->storageHandle = Raw(view->storage.gpuResourceID);
            view->sampledHandle = Raw(view->sampled.gpuResourceID);
        }
        *out = To<VkImageView>(view.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyImageView(VkDevice, VkImageView view, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<ImageView>(view); }
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateSampler(VkDevice handle, const VkSamplerCreateInfo* info,
                                               const VkAllocationCallbacks*, VkSampler* out) {
    @autoreleasepool {
        MTLSamplerDescriptor* d = [MTLSamplerDescriptor new];
        d.supportArgumentBuffers = YES;
        d.minFilter = info->minFilter == VK_FILTER_LINEAR ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
        d.magFilter = info->magFilter == VK_FILTER_LINEAR ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
        d.mipFilter = info->mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNearest;
        d.sAddressMode = Address(info->addressModeU);
        d.tAddressMode = Address(info->addressModeV);
        d.rAddressMode = Address(info->addressModeW);
        d.lodMinClamp = std::max(info->minLod, 0.0f);
        d.lodMaxClamp = info->maxLod >= VK_LOD_CLAMP_NONE ? FLT_MAX : std::max(info->maxLod, d.lodMinClamp);
        d.lodBias = info->mipLodBias;
        if (info->anisotropyEnable) d.maxAnisotropy = NSUInteger(std::clamp(info->maxAnisotropy, 1.0f, 16.0f));
        if (info->compareEnable) d.compareFunction = Compare(info->compareOp);
        switch (info->borderColor) {
        case VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE:
        case VK_BORDER_COLOR_INT_OPAQUE_WHITE: d.borderColor = MTLSamplerBorderColorOpaqueWhite; break;
        case VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK:
        case VK_BORDER_COLOR_INT_OPAQUE_BLACK: d.borderColor = MTLSamplerBorderColorOpaqueBlack; break;
        default: d.borderColor = MTLSamplerBorderColorTransparentBlack; break;
        }
        if (info->unnormalizedCoordinates) {
            d.normalizedCoordinates = NO;
            d.mipFilter = MTLSamplerMipFilterNotMipmapped;
            d.maxAnisotropy = 1;
        }
        auto sampler = std::make_unique<Sampler>();
        sampler->state = [From<Device>(handle)->mtl newSamplerStateWithDescriptor:d];
        if (!sampler->state) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "sampler");
        sampler->handle = Raw(sampler->state.gpuResourceID);
        *out = To<VkSampler>(sampler.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroySampler(VkDevice, VkSampler sampler, const VkAllocationCallbacks*) {
    @autoreleasepool { delete From<Sampler>(sampler); }
}

}
