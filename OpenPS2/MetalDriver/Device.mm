// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "entries.h"
#include "loss.h"
#include "unwritten.h"

#include <TargetConditionals.h>
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nwvk {
namespace {

constexpr uint32_t ApiVersion = VK_MAKE_API_VERSION(0, 1, 3, 296);
constexpr uint32_t DriverVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);

constexpr VkExtensionProperties InstanceExtensions[] = {
    {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_SURFACE_SPEC_VERSION},
    {VK_EXT_METAL_SURFACE_EXTENSION_NAME, VK_EXT_METAL_SURFACE_SPEC_VERSION},
    {VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_SPEC_VERSION},
    {VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME, VK_KHR_PORTABILITY_ENUMERATION_SPEC_VERSION},
    {VK_EXT_DEBUG_UTILS_EXTENSION_NAME, VK_EXT_DEBUG_UTILS_SPEC_VERSION},
};

constexpr VkExtensionProperties DeviceExtensions[] = {
    {VK_KHR_16BIT_STORAGE_EXTENSION_NAME, 1},
    {VK_KHR_8BIT_STORAGE_EXTENSION_NAME, 1},
    {VK_KHR_BIND_MEMORY_2_EXTENSION_NAME, 1},
    {VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, 1},
    {VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME, 1},
    {VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME, 3},
    {VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME, 1},
    {VK_KHR_DESCRIPTOR_UPDATE_TEMPLATE_EXTENSION_NAME, 1},
    {VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME, 1},
    {VK_KHR_FORMAT_FEATURE_FLAGS_2_EXTENSION_NAME, 2},
    {VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME, 1},
    {VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME, 1},
    {VK_KHR_MAINTENANCE_1_EXTENSION_NAME, 2},
    {VK_KHR_MAINTENANCE_2_EXTENSION_NAME, 1},
    {VK_KHR_MAINTENANCE_3_EXTENSION_NAME, 1},
    {VK_KHR_MAINTENANCE_4_EXTENSION_NAME, 2},
    {VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME, 2},
    {VK_KHR_RELAXED_BLOCK_LAYOUT_EXTENSION_NAME, 1},
    {VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME, 3},
    {VK_KHR_SHADER_DRAW_PARAMETERS_EXTENSION_NAME, 1},
    {VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME, 1},
    {VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME, 4},
    {VK_KHR_SPIRV_1_4_EXTENSION_NAME, 1},
    {VK_KHR_STORAGE_BUFFER_STORAGE_CLASS_EXTENSION_NAME, 1},
    {VK_KHR_SWAPCHAIN_EXTENSION_NAME, 70},
    {VK_KHR_SWAPCHAIN_MUTABLE_FORMAT_EXTENSION_NAME, 1},
    {VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME, 1},
    {VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME, 2},
    {VK_KHR_UNIFORM_BUFFER_STANDARD_LAYOUT_EXTENSION_NAME, 1},
    {VK_KHR_VARIABLE_POINTERS_EXTENSION_NAME, 1},
    {VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME, 3},
    {VK_EXT_4444_FORMATS_EXTENSION_NAME, 1},
    {VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME, 2},
    {VK_EXT_HOST_QUERY_RESET_EXTENSION_NAME, 1},
    {VK_EXT_IMAGE_ROBUSTNESS_EXTENSION_NAME, 1},
    {VK_EXT_MEMORY_BUDGET_EXTENSION_NAME, 1},
    {VK_EXT_METAL_OBJECTS_EXTENSION_NAME, 2},
    {VK_EXT_ROBUSTNESS_2_EXTENSION_NAME, 1},
    {VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME, 1},
    {VK_EXT_SHADER_STENCIL_EXPORT_EXTENSION_NAME, 1},
    {VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME, 1},
    {VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME, 2},
    {VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME, 3},
};

template <class T>
VkResult Enumerate(std::span<const T> all, uint32_t* count, T* out) {
    if (!out) {
        *count = uint32_t(all.size());
        return VK_SUCCESS;
    }
    const auto n = std::min<size_t>(*count, all.size());
    std::copy_n(all.begin(), n, out);
    *count = uint32_t(n);
    return n < all.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkPhysicalDeviceFeatures BaseFeatures(id<MTLDevice> mtl) {
    VkPhysicalDeviceFeatures f{};
    f.robustBufferAccess = VK_TRUE;
    f.fullDrawIndexUint32 = VK_TRUE;
    f.imageCubeArray = VK_TRUE;
    f.independentBlend = VK_TRUE;
    f.sampleRateShading = VK_TRUE;
    f.dualSrcBlend = VK_TRUE;
    f.logicOp = VK_TRUE;
    f.multiDrawIndirect = VK_TRUE;
    f.drawIndirectFirstInstance = VK_TRUE;
    f.depthClamp = VK_TRUE;
    f.depthBiasClamp = VK_TRUE;
    f.fillModeNonSolid = VK_TRUE;
    f.largePoints = VK_TRUE;
    f.alphaToOne = VK_TRUE;
    f.multiViewport = VK_TRUE;
    f.samplerAnisotropy = VK_TRUE;
    f.textureCompressionETC2 = VK_TRUE;
    f.textureCompressionASTC_LDR = VK_TRUE;
    f.textureCompressionBC = mtl.supportsBCTextureCompression;
    f.occlusionQueryPrecise = VK_TRUE;
    f.vertexPipelineStoresAndAtomics = VK_TRUE;
    f.fragmentStoresAndAtomics = VK_TRUE;
    f.shaderImageGatherExtended = VK_TRUE;
    f.shaderStorageImageExtendedFormats = VK_TRUE;
    f.shaderStorageImageReadWithoutFormat = VK_TRUE;
    f.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    f.shaderUniformBufferArrayDynamicIndexing = VK_TRUE;
    f.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    f.shaderStorageBufferArrayDynamicIndexing = VK_TRUE;
    f.shaderStorageImageArrayDynamicIndexing = VK_TRUE;
    f.shaderClipDistance = VK_TRUE;
    f.shaderInt64 = VK_TRUE;
    f.shaderInt16 = VK_TRUE;
    f.inheritedQueries = VK_TRUE;
    return f;
}

void Features11(VkPhysicalDeviceVulkan11Features& f) {
    f.storageBuffer16BitAccess = VK_TRUE;
    f.uniformAndStorageBuffer16BitAccess = VK_TRUE;
    f.storagePushConstant16 = VK_TRUE;
    f.storageInputOutput16 = VK_TRUE;
    f.multiview = VK_FALSE;
    f.variablePointersStorageBuffer = VK_TRUE;
    f.variablePointers = VK_TRUE;
    f.shaderDrawParameters = VK_TRUE;
}

void Features12(VkPhysicalDeviceVulkan12Features& f) {
    f.samplerMirrorClampToEdge = VK_TRUE;
    f.storageBuffer8BitAccess = VK_TRUE;
    f.uniformAndStorageBuffer8BitAccess = VK_TRUE;
    f.storagePushConstant8 = VK_TRUE;
    f.shaderFloat16 = VK_TRUE;
    f.shaderInt8 = VK_TRUE;
    f.descriptorIndexing = VK_TRUE;
    f.shaderUniformTexelBufferArrayDynamicIndexing = VK_TRUE;
    f.shaderStorageTexelBufferArrayDynamicIndexing = VK_TRUE;
    f.shaderUniformBufferArrayNonUniformIndexing = VK_TRUE;
    f.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    f.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
    f.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
    f.shaderUniformTexelBufferArrayNonUniformIndexing = VK_TRUE;
    f.shaderStorageTexelBufferArrayNonUniformIndexing = VK_TRUE;
    f.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    f.descriptorBindingPartiallyBound = VK_TRUE;
    f.scalarBlockLayout = VK_TRUE;
    f.uniformBufferStandardLayout = VK_TRUE;
    f.shaderSubgroupExtendedTypes = VK_TRUE;
    f.separateDepthStencilLayouts = VK_TRUE;
    f.hostQueryReset = VK_TRUE;
    f.timelineSemaphore = VK_TRUE;
    f.bufferDeviceAddress = VK_TRUE;
    f.vulkanMemoryModel = VK_TRUE;
    f.vulkanMemoryModelDeviceScope = VK_TRUE;
    f.shaderOutputViewportIndex = VK_TRUE;
    f.shaderOutputLayer = VK_TRUE;
    f.subgroupBroadcastDynamicId = VK_TRUE;
}

void Features13(VkPhysicalDeviceVulkan13Features& f) {
    f.robustImageAccess = VK_TRUE;
    f.shaderDemoteToHelperInvocation = VK_TRUE;
    f.shaderTerminateInvocation = VK_TRUE;
    f.subgroupSizeControl = VK_TRUE;
    f.computeFullSubgroups = VK_TRUE;
    f.synchronization2 = VK_TRUE;
    f.maintenance4 = VK_TRUE;
    f.shaderIntegerDotProduct = VK_TRUE;
}

template <class T>
T CoreFeatures() {
    T value{};
    if constexpr (std::is_same_v<T, VkPhysicalDeviceVulkan11Features>) Features11(value);
    if constexpr (std::is_same_v<T, VkPhysicalDeviceVulkan12Features>) Features12(value);
    if constexpr (std::is_same_v<T, VkPhysicalDeviceVulkan13Features>) Features13(value);
    return value;
}

template <class T>
void Fill(VkBaseOutStructure* out, const T& value) {
    constexpr size_t header = sizeof(VkBaseOutStructure);
    std::memcpy(reinterpret_cast<uint8_t*>(out) + header, reinterpret_cast<const uint8_t*>(&value) + header,
                sizeof(T) - header);
}

VkPhysicalDeviceLimits Limits(id<MTLDevice> mtl) {
    const auto threads = mtl.maxThreadsPerThreadgroup;
    const VkSampleCountFlags samples = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT |
                                       ([mtl supportsTextureSampleCount:8] ? VK_SAMPLE_COUNT_8_BIT : 0);
    VkPhysicalDeviceLimits l{};
    l.maxImageDimension1D = l.maxImageDimension2D = l.maxImageDimensionCube = 16384;
    l.maxImageDimension3D = 2048;
    l.maxImageArrayLayers = 2048;
    l.maxTexelBufferElements = 256u << 20;
    l.maxUniformBufferRange = l.maxStorageBufferRange = UINT32_MAX;
    l.maxPushConstantsSize = MaxPushConstants;
    l.maxMemoryAllocationCount = 1u << 30;
    l.maxSamplerAllocationCount = uint32_t(std::min<NSUInteger>(mtl.maxArgumentBufferSamplerCount, 500000));
    l.bufferImageGranularity = 16;
    l.maxBoundDescriptorSets = MaxSets;
    l.maxPerStageDescriptorSamplers = 1024;
    l.maxPerStageDescriptorUniformBuffers = 1024;
    l.maxPerStageDescriptorStorageBuffers = 1024;
    l.maxPerStageDescriptorSampledImages = 1024;
    l.maxPerStageDescriptorStorageImages = 1024;
    l.maxPerStageDescriptorInputAttachments = MaxColors;
    l.maxPerStageResources = 4096;
    l.maxDescriptorSetSamplers = 4096;
    l.maxDescriptorSetUniformBuffers = 4096;
    l.maxDescriptorSetUniformBuffersDynamic = 0;
    l.maxDescriptorSetStorageBuffers = 4096;
    l.maxDescriptorSetStorageBuffersDynamic = 0;
    l.maxDescriptorSetSampledImages = 4096;
    l.maxDescriptorSetStorageImages = 4096;
    l.maxDescriptorSetInputAttachments = MaxColors;
    l.maxVertexInputAttributes = 31;
    l.maxVertexInputBindings = MaxVertexBindings;
    l.maxVertexInputAttributeOffset = 4095;
    l.maxVertexInputBindingStride = 4096;
    l.maxVertexOutputComponents = 124;
    l.maxFragmentInputComponents = 124;
    l.maxFragmentOutputAttachments = MaxColors;
    l.maxFragmentDualSrcAttachments = 1;
    l.maxFragmentCombinedOutputResources = 4096;
    l.maxComputeSharedMemorySize = uint32_t(mtl.maxThreadgroupMemoryLength);
    for (auto& n : l.maxComputeWorkGroupCount) n = 1u << 30;
    l.maxComputeWorkGroupInvocations = uint32_t(threads.width);
    l.maxComputeWorkGroupSize[0] = uint32_t(threads.width);
    l.maxComputeWorkGroupSize[1] = uint32_t(threads.height);
    l.maxComputeWorkGroupSize[2] = uint32_t(threads.depth);
    l.subPixelPrecisionBits = 8;
    l.subTexelPrecisionBits = 8;
    l.mipmapPrecisionBits = 8;
    l.maxDrawIndexedIndexValue = UINT32_MAX - 1;
    l.maxDrawIndirectCount = 1u << 30;
    l.maxSamplerLodBias = 16;
    l.maxSamplerAnisotropy = 16;
    l.maxViewports = MaxViewports;
    l.maxViewportDimensions[0] = l.maxViewportDimensions[1] = 16384;
    l.viewportBoundsRange[0] = -32768;
    l.viewportBoundsRange[1] = 32767;
    l.minMemoryMapAlignment = 16384;
    l.minTexelBufferOffsetAlignment = 16;
    for (auto format : {MTLPixelFormatR8Unorm, MTLPixelFormatRGBA8Unorm, MTLPixelFormatR32Uint, MTLPixelFormatRGBA16Float,
                        MTLPixelFormatRGBA32Float})
        l.minTexelBufferOffsetAlignment = std::max<VkDeviceSize>(
            l.minTexelBufferOffsetAlignment, [mtl minimumTextureBufferAlignmentForPixelFormat:format]);
    l.minUniformBufferOffsetAlignment = 16;
    l.minStorageBufferOffsetAlignment = 16;
    l.minTexelOffset = l.minTexelGatherOffset = -8;
    l.maxTexelOffset = l.maxTexelGatherOffset = 7;
    l.minInterpolationOffset = -0.5f;
    l.maxInterpolationOffset = 0.5f;
    l.subPixelInterpolationOffsetBits = 4;
    l.maxFramebufferWidth = l.maxFramebufferHeight = 16384;
    l.maxFramebufferLayers = 2048;
    l.framebufferColorSampleCounts = l.framebufferDepthSampleCounts = samples;
    l.framebufferStencilSampleCounts = l.framebufferNoAttachmentsSampleCounts = samples;
    l.maxColorAttachments = MaxColors;
    l.sampledImageColorSampleCounts = l.sampledImageIntegerSampleCounts = samples;
    l.sampledImageDepthSampleCounts = l.sampledImageStencilSampleCounts = samples;
    l.storageImageSampleCounts = VK_SAMPLE_COUNT_1_BIT;
    l.maxSampleMaskWords = 1;
    l.timestampPeriod = 1;
    l.maxClipDistances = 8;
    l.maxCombinedClipAndCullDistances = 8;
    l.discreteQueuePriorities = 2;
    l.pointSizeRange[0] = 1;
    l.pointSizeRange[1] = 511;
    l.lineWidthRange[0] = l.lineWidthRange[1] = 1;
    l.pointSizeGranularity = 0.125f;
    l.strictLines = VK_FALSE;
    l.standardSampleLocations = VK_TRUE;
    l.optimalBufferCopyOffsetAlignment = 16;
    l.optimalBufferCopyRowPitchAlignment = 1;
    l.nonCoherentAtomSize = 16;
    return l;
}

VkPhysicalDeviceProperties BaseProperties(id<MTLDevice> mtl) {
    VkPhysicalDeviceProperties p{};
    p.apiVersion = ApiVersion;
    p.driverVersion = DriverVersion;
    p.vendorID = 0x106b;
    p.deviceID = uint32_t(mtl.registryID);
    p.deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    std::snprintf(p.deviceName, sizeof(p.deviceName), "%s", mtl.name.UTF8String);
    const uint64_t identity[2] = {mtl.registryID, uint64_t(DriverVersion) << 32 | ApiVersion};
    std::memcpy(p.pipelineCacheUUID, identity, sizeof(identity));
    p.limits = Limits(mtl);
    return p;
}

constexpr VkSubgroupFeatureFlags SubgroupOps =
    VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_VOTE_BIT | VK_SUBGROUP_FEATURE_ARITHMETIC_BIT |
    VK_SUBGROUP_FEATURE_BALLOT_BIT | VK_SUBGROUP_FEATURE_SHUFFLE_BIT |
    VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT | VK_SUBGROUP_FEATURE_QUAD_BIT;

void Driver(VkDriverId& id, char (&name)[VK_MAX_DRIVER_NAME_SIZE], char (&info)[VK_MAX_DRIVER_INFO_SIZE],
            VkConformanceVersion& version) {
    id = VK_DRIVER_ID_MOLTENVK;
    std::snprintf(name, sizeof(name), "Metal");
    std::snprintf(info, sizeof(info), "native");
    version = {};
}

void FloatControls(VkPhysicalDeviceFloatControlsProperties& f) {
    f.denormBehaviorIndependence = VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE;
    f.roundingModeIndependence = VK_SHADER_FLOAT_CONTROLS_INDEPENDENCE_NONE;
    f.shaderSignedZeroInfNanPreserveFloat16 = VK_TRUE;
    f.shaderSignedZeroInfNanPreserveFloat32 = VK_TRUE;
    f.shaderRoundingModeRTEFloat16 = VK_TRUE;
    f.shaderRoundingModeRTEFloat32 = VK_TRUE;
}

constexpr VkMemoryPropertyFlags SharedFlags =
    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

VkImageType ImageType(VkImageType type) { return type; }

}

namespace {

struct Messenger {
    VkDebugUtilsMessengerCreateInfoEXT info;
};
std::mutex messengersMutex;
std::vector<std::unique_ptr<Messenger>> messengers;

void Tell(VkDebugUtilsMessageSeverityFlagBitsEXT severity, const char* text) {
    std::fprintf(stderr, "[metal-driver] %s\n", text);
    std::scoped_lock lock{messengersMutex};
    if (messengers.empty()) return;
    constexpr uint32_t LinesPerMinute = 120;
    static std::chrono::steady_clock::time_point minute;
    static uint32_t lines = 0;
    const auto now = std::chrono::steady_clock::now();
    if (now - minute >= std::chrono::minutes{1}) minute = now, lines = 0;
    if (++lines > LinesPerMinute) return;
    const VkDebugUtilsMessengerCallbackDataEXT data{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CALLBACK_DATA_EXT, .pMessageIdName = "driver", .pMessage = text};
    for (const auto& m : messengers)
        if (m->info.messageSeverity & severity && m->info.messageType & VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT && m->info.pfnUserCallback)
            m->info.pfnUserCallback(severity, VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT, &data, m->info.pUserData);
}

}

void Log(const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    Tell(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, text);
}

VkResult Fail(VkResult result, const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    Log("error %d: %s", int(result), text);
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t* version) {
    *version = ApiVersion;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char* layer, uint32_t* count,
                                                                      VkExtensionProperties* out) {
    if (layer) return VK_ERROR_LAYER_NOT_PRESENT;
    return Enumerate<VkExtensionProperties>(InstanceExtensions, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t* count, VkLayerProperties*) {
    *count = 0;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks*,
                                                VkInstance* out) {
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
        const auto same = [&](const VkExtensionProperties& e) {
            return !std::strcmp(e.extensionName, info->ppEnabledExtensionNames[i]);
        };
        if (std::none_of(std::begin(InstanceExtensions), std::end(InstanceExtensions), same))
            return Fail(VK_ERROR_EXTENSION_NOT_PRESENT, "instance extension %s", info->ppEnabledExtensionNames[i]);
    }
    auto instance = std::make_unique<Instance>();
    id<MTLDevice> mtl = MTLCreateSystemDefaultDevice();
    if (!mtl) return Fail(VK_ERROR_INCOMPATIBLE_DRIVER, "no Metal device");
    if (mtl.argumentBuffersSupport < MTLArgumentBuffersTier2)
        return Fail(VK_ERROR_INCOMPATIBLE_DRIVER, "argument buffers tier 2 are required");
    auto physical = std::make_unique<PhysicalDevice>();
    physical->mtl = mtl;
#if !TARGET_OS_SIMULATOR
    physical->metal4 = [mtl supportsFamily:MTLGPUFamilyMetal4];
#endif
    instance->physical.push_back(std::move(physical));
    *out = To<VkInstance>(instance.release());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyInstance(VkInstance instance, const VkAllocationCallbacks*) {
    delete From<Instance>(instance);
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumeratePhysicalDevices(VkInstance instance, uint32_t* count, VkPhysicalDevice* out) {
    std::vector<VkPhysicalDevice> all;
    for (auto& p : From<Instance>(instance)->physical) all.push_back(To<VkPhysicalDevice>(p.get()));
    return Enumerate<VkPhysicalDevice>(all, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateDebugUtilsMessengerEXT(VkInstance, const VkDebugUtilsMessengerCreateInfoEXT* info,
                                                              const VkAllocationCallbacks*,
                                                              VkDebugUtilsMessengerEXT* out) {
    std::scoped_lock lock{messengersMutex};
    *out = To<VkDebugUtilsMessengerEXT>(messengers.emplace_back(std::make_unique<Messenger>(*info)).get());
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyDebugUtilsMessengerEXT(VkInstance, VkDebugUtilsMessengerEXT messenger,
                                                           const VkAllocationCallbacks*) {
    std::scoped_lock lock{messengersMutex};
    std::erase_if(messengers, [&](const auto& m) { return m.get() == From<Messenger>(messenger); });
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures(VkPhysicalDevice device, VkPhysicalDeviceFeatures* out) {
    *out = BaseFeatures(From<PhysicalDevice>(device)->mtl);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures2(VkPhysicalDevice device, VkPhysicalDeviceFeatures2* out) {
    out->features = BaseFeatures(From<PhysicalDevice>(device)->mtl);
    const auto v11 = CoreFeatures<VkPhysicalDeviceVulkan11Features>();
    const auto v12 = CoreFeatures<VkPhysicalDeviceVulkan12Features>();
    const auto v13 = CoreFeatures<VkPhysicalDeviceVulkan13Features>();
    for (auto* next = static_cast<VkBaseOutStructure*>(out->pNext); next; next = next->pNext) {
        switch (next->sType) {
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES: Fill(next, v11); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES: Fill(next, v12); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES: Fill(next, v13); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES: {
            auto* f = reinterpret_cast<VkPhysicalDevice16BitStorageFeatures*>(next);
            f->storageBuffer16BitAccess = v11.storageBuffer16BitAccess;
            f->uniformAndStorageBuffer16BitAccess = v11.uniformAndStorageBuffer16BitAccess;
            f->storagePushConstant16 = v11.storagePushConstant16;
            f->storageInputOutput16 = v11.storageInputOutput16;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES: {
            auto* f = reinterpret_cast<VkPhysicalDevice8BitStorageFeatures*>(next);
            f->storageBuffer8BitAccess = v12.storageBuffer8BitAccess;
            f->uniformAndStorageBuffer8BitAccess = v12.uniformAndStorageBuffer8BitAccess;
            f->storagePushConstant8 = v12.storagePushConstant8;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES: {
            auto* f = reinterpret_cast<VkPhysicalDeviceShaderFloat16Int8Features*>(next);
            f->shaderFloat16 = v12.shaderFloat16;
            f->shaderInt8 = v12.shaderInt8;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES:
            reinterpret_cast<VkPhysicalDeviceShaderDrawParametersFeatures*>(next)->shaderDrawParameters = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_UNIFORM_BUFFER_STANDARD_LAYOUT_FEATURES:
            reinterpret_cast<VkPhysicalDeviceUniformBufferStandardLayoutFeatures*>(next)->uniformBufferStandardLayout = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES:
            reinterpret_cast<VkPhysicalDeviceScalarBlockLayoutFeatures*>(next)->scalarBlockLayout = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VARIABLE_POINTERS_FEATURES: {
            auto* f = reinterpret_cast<VkPhysicalDeviceVariablePointersFeatures*>(next);
            f->variablePointersStorageBuffer = f->variablePointers = VK_TRUE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES: {
            VkPhysicalDeviceDescriptorIndexingFeatures f{};
            std::memcpy(&f.shaderInputAttachmentArrayDynamicIndexing, &v12.shaderInputAttachmentArrayDynamicIndexing,
                        sizeof(f) - offsetof(VkPhysicalDeviceDescriptorIndexingFeatures, shaderInputAttachmentArrayDynamicIndexing));
            static_assert(offsetof(VkPhysicalDeviceVulkan12Features, runtimeDescriptorArray) -
                              offsetof(VkPhysicalDeviceVulkan12Features, shaderInputAttachmentArrayDynamicIndexing) ==
                          offsetof(VkPhysicalDeviceDescriptorIndexingFeatures, runtimeDescriptorArray) -
                              offsetof(VkPhysicalDeviceDescriptorIndexingFeatures, shaderInputAttachmentArrayDynamicIndexing));
            Fill(next, f);
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES:
            reinterpret_cast<VkPhysicalDeviceHostQueryResetFeatures*>(next)->hostQueryReset = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES:
            reinterpret_cast<VkPhysicalDeviceTimelineSemaphoreFeatures*>(next)->timelineSemaphore = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:
            reinterpret_cast<VkPhysicalDeviceBufferDeviceAddressFeatures*>(next)->bufferDeviceAddress = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES: {
            auto* f = reinterpret_cast<VkPhysicalDeviceVulkanMemoryModelFeatures*>(next);
            f->vulkanMemoryModel = f->vulkanMemoryModelDeviceScope = VK_TRUE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES:
            reinterpret_cast<VkPhysicalDeviceImageRobustnessFeatures*>(next)->robustImageAccess = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES:
            reinterpret_cast<VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures*>(next)->shaderDemoteToHelperInvocation = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES: {
            auto* f = reinterpret_cast<VkPhysicalDeviceSubgroupSizeControlFeatures*>(next);
            f->subgroupSizeControl = f->computeFullSubgroups = VK_TRUE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES:
            reinterpret_cast<VkPhysicalDeviceSynchronization2Features*>(next)->synchronization2 = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES:
            reinterpret_cast<VkPhysicalDeviceMaintenance4Features*>(next)->maintenance4 = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT:
            reinterpret_cast<VkPhysicalDeviceRobustness2FeaturesEXT*>(next)->nullDescriptor = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_4444_FORMATS_FEATURES_EXT: {
            auto* f = reinterpret_cast<VkPhysicalDevice4444FormatsFeaturesEXT*>(next);
            f->formatA4R4G4B4 = f->formatA4B4G4R4 = VK_TRUE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT:
            reinterpret_cast<VkPhysicalDeviceExtendedDynamicStateFeaturesEXT*>(next)->extendedDynamicState = VK_TRUE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT: {
            auto* f = reinterpret_cast<VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT*>(next);
            f->vertexAttributeInstanceRateDivisor = f->vertexAttributeInstanceRateZeroDivisor = VK_TRUE;
            break;
        }
        default: break;
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties(VkPhysicalDevice device, VkPhysicalDeviceProperties* out) {
    *out = BaseProperties(From<PhysicalDevice>(device)->mtl);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties2(VkPhysicalDevice device, VkPhysicalDeviceProperties2* out) {
    id<MTLDevice> mtl = From<PhysicalDevice>(device)->mtl;
    out->properties = BaseProperties(mtl);
    const uint64_t identity[2] = {mtl.registryID, 0};
    VkPhysicalDeviceFloatControlsProperties floats{};
    FloatControls(floats);
    for (auto* next = static_cast<VkBaseOutStructure*>(out->pNext); next; next = next->pNext) {
        switch (next->sType) {
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES: {
            VkPhysicalDeviceVulkan11Properties p{};
            std::memcpy(p.deviceUUID, identity, sizeof(identity));
            std::memcpy(p.driverUUID, identity, sizeof(identity));
            p.subgroupSize = 32;
            p.subgroupSupportedStages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            p.subgroupSupportedOperations = SubgroupOps;
            p.pointClippingBehavior = VK_POINT_CLIPPING_BEHAVIOR_ALL_CLIP_PLANES;
            p.maxPerSetDescriptors = 4096;
            p.maxMemoryAllocationSize = mtl.maxBufferLength;
            Fill(next, p);
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES: {
            VkPhysicalDeviceVulkan12Properties p{};
            Driver(p.driverID, p.driverName, p.driverInfo, p.conformanceVersion);
            p.denormBehaviorIndependence = floats.denormBehaviorIndependence;
            p.roundingModeIndependence = floats.roundingModeIndependence;
            p.shaderSignedZeroInfNanPreserveFloat16 = p.shaderSignedZeroInfNanPreserveFloat32 = VK_TRUE;
            p.shaderRoundingModeRTEFloat16 = p.shaderRoundingModeRTEFloat32 = VK_TRUE;
            p.supportedDepthResolveModes = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT | VK_RESOLVE_MODE_MIN_BIT | VK_RESOLVE_MODE_MAX_BIT;
            p.supportedStencilResolveModes = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
            p.independentResolveNone = VK_TRUE;
            p.maxTimelineSemaphoreValueDifference = UINT64_MAX;
            p.framebufferIntegerColorSampleCounts = out->properties.limits.framebufferColorSampleCounts;
            Fill(next, p);
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES: {
            VkPhysicalDeviceVulkan13Properties p{};
            p.minSubgroupSize = 4;
            p.maxSubgroupSize = 32;
            p.maxComputeWorkgroupSubgroups = out->properties.limits.maxComputeWorkGroupInvocations;
            p.requiredSubgroupSizeStages = VK_SHADER_STAGE_COMPUTE_BIT;
            p.storageTexelBufferOffsetAlignmentBytes = p.uniformTexelBufferOffsetAlignmentBytes = 16;
            p.maxBufferSize = mtl.maxBufferLength;
            Fill(next, p);
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES: {
            auto* p = reinterpret_cast<VkPhysicalDeviceDriverProperties*>(next);
            Driver(p->driverID, p->driverName, p->driverInfo, p->conformanceVersion);
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES: {
            auto* p = reinterpret_cast<VkPhysicalDeviceIDProperties*>(next);
            std::memcpy(p->deviceUUID, identity, sizeof(identity));
            std::memcpy(p->driverUUID, identity, sizeof(identity));
            p->deviceLUIDValid = VK_FALSE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES: {
            auto* p = reinterpret_cast<VkPhysicalDeviceSubgroupProperties*>(next);
            p->subgroupSize = 32;
            p->supportedStages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            p->supportedOperations = SubgroupOps;
            p->quadOperationsInAllStages = VK_FALSE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES: Fill(next, floats); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES:
            reinterpret_cast<VkPhysicalDevicePushDescriptorProperties*>(next)->maxPushDescriptors = MaxPushDescriptors;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES: {
            auto* p = reinterpret_cast<VkPhysicalDeviceDepthStencilResolveProperties*>(next);
            p->supportedDepthResolveModes = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT | VK_RESOLVE_MODE_MIN_BIT | VK_RESOLVE_MODE_MAX_BIT;
            p->supportedStencilResolveModes = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
            p->independentResolveNone = VK_TRUE;
            p->independentResolve = VK_FALSE;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES: {
            auto* p = reinterpret_cast<VkPhysicalDeviceSubgroupSizeControlProperties*>(next);
            p->minSubgroupSize = 4;
            p->maxSubgroupSize = 32;
            p->maxComputeWorkgroupSubgroups = out->properties.limits.maxComputeWorkGroupInvocations;
            p->requiredSubgroupSizeStages = VK_SHADER_STAGE_COMPUTE_BIT;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_PROPERTIES_EXT:
            reinterpret_cast<VkPhysicalDeviceVertexAttributeDivisorPropertiesEXT*>(next)->maxVertexAttribDivisor = UINT32_MAX;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES: {
            auto* p = reinterpret_cast<VkPhysicalDeviceMaintenance3Properties*>(next);
            p->maxPerSetDescriptors = 4096;
            p->maxMemoryAllocationSize = mtl.maxBufferLength;
            break;
        }
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES:
            reinterpret_cast<VkPhysicalDeviceMaintenance4Properties*>(next)->maxBufferSize = mtl.maxBufferLength;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_PROPERTIES_EXT: {
            auto* p = reinterpret_cast<VkPhysicalDeviceRobustness2PropertiesEXT*>(next);
            p->robustStorageBufferAccessSizeAlignment = p->robustUniformBufferAccessSizeAlignment = 4;
            break;
        }
        default: break;
        }
    }
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice device,
                                                               VkPhysicalDeviceMemoryProperties* out) {
    id<MTLDevice> mtl = From<PhysicalDevice>(device)->mtl;
    *out = {};
    out->memoryTypeCount = 2;
    out->memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
    out->memoryTypes[1] = {SharedFlags, 0};
    out->memoryHeapCount = 1;
    out->memoryHeaps[0] = {NSProcessInfo.processInfo.physicalMemory, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    if (const auto limit = mtl.recommendedMaxWorkingSetSize) out->memoryHeaps[0].size = limit;
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties2(VkPhysicalDevice device,
                                                                VkPhysicalDeviceMemoryProperties2* out) {
    vkGetPhysicalDeviceMemoryProperties(device, &out->memoryProperties);
    for (auto* next = static_cast<VkBaseOutStructure*>(out->pNext); next; next = next->pNext) {
        if (next->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT) continue;
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
        budget.heapBudget[0] = out->memoryProperties.memoryHeaps[0].size;
        budget.heapUsage[0] = From<PhysicalDevice>(device)->mtl.currentAllocatedSize;
        Fill(next, budget);
    }
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice, uint32_t* count,
                                                                    VkQueueFamilyProperties* out) {
    const VkQueueFamilyProperties family{
        .queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT,
        .queueCount = 1,
        .timestampValidBits = 0,
        .minImageTransferGranularity = {1, 1, 1},
    };
    Enumerate<VkQueueFamilyProperties>({&family, 1}, count, out);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceQueueFamilyProperties2(VkPhysicalDevice device, uint32_t* count,
                                                                     VkQueueFamilyProperties2* out) {
    if (out && *count) vkGetPhysicalDeviceQueueFamilyProperties(device, count, &out->queueFamilyProperties);
    else if (!out) *count = 1;
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice device, VkFormat format,
                                                               VkFormatProperties* out) {
    id<MTLDevice> mtl = From<PhysicalDevice>(device)->mtl;
    out->linearTilingFeatures = VkFormatFeatureFlags(LinearFeatures(mtl, format));
    out->optimalTilingFeatures = VkFormatFeatureFlags(OptimalFeatures(mtl, format));
    out->bufferFeatures = VkFormatFeatureFlags(BufferFeatures(mtl, format));
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties2(VkPhysicalDevice device, VkFormat format,
                                                                VkFormatProperties2* out) {
    vkGetPhysicalDeviceFormatProperties(device, format, &out->formatProperties);
    id<MTLDevice> mtl = From<PhysicalDevice>(device)->mtl;
    for (auto* next = static_cast<VkBaseOutStructure*>(out->pNext); next; next = next->pNext) {
        if (next->sType != VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3) continue;
        auto* p = reinterpret_cast<VkFormatProperties3*>(next);
        p->linearTilingFeatures = LinearFeatures(mtl, format);
        p->optimalTilingFeatures = OptimalFeatures(mtl, format);
        p->bufferFeatures = BufferFeatures(mtl, format);
    }
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceImageFormatProperties(VkPhysicalDevice device, VkFormat format,
                                                                        VkImageType type, VkImageTiling tiling,
                                                                        VkImageUsageFlags usage, VkImageCreateFlags,
                                                                        VkImageFormatProperties* out) {
    id<MTLDevice> mtl = From<PhysicalDevice>(device)->mtl;
    *out = {};
    const auto features = tiling == VK_IMAGE_TILING_LINEAR ? LinearFeatures(mtl, format) : OptimalFeatures(mtl, format);
    const auto missing = [&](VkImageUsageFlags bit, VkFormatFeatureFlags2 need) {
        return (usage & bit) && !(features & need);
    };
    if (!features || missing(VK_IMAGE_USAGE_SAMPLED_BIT, VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT) ||
        missing(VK_IMAGE_USAGE_STORAGE_BIT, VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT) ||
        missing(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT) ||
        missing(VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT))
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    const auto limits = Limits(mtl);
    out->maxResourceSize = mtl.maxBufferLength;
    out->sampleCounts = VK_SAMPLE_COUNT_1_BIT;
    switch (ImageType(type)) {
    case VK_IMAGE_TYPE_1D:
        out->maxExtent = {limits.maxImageDimension1D, 1, 1};
        out->maxArrayLayers = limits.maxImageArrayLayers;
        out->maxMipLevels = 1;
        break;
    case VK_IMAGE_TYPE_3D:
        out->maxExtent = {limits.maxImageDimension3D, limits.maxImageDimension3D, limits.maxImageDimension3D};
        out->maxArrayLayers = 1;
        out->maxMipLevels = 12;
        break;
    default:
        out->maxExtent = {limits.maxImageDimension2D, limits.maxImageDimension2D, 1};
        out->maxArrayLayers = limits.maxImageArrayLayers;
        out->maxMipLevels = 15;
        if (features & (VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT))
            out->sampleCounts = limits.framebufferColorSampleCounts;
        break;
    }
    if (tiling == VK_IMAGE_TILING_LINEAR) out->maxMipLevels = out->maxArrayLayers = 1;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceImageFormatProperties2(
    VkPhysicalDevice device, const VkPhysicalDeviceImageFormatInfo2* info, VkImageFormatProperties2* out) {
    return vkGetPhysicalDeviceImageFormatProperties(device, info->format, info->type, info->tiling, info->usage,
                                                    info->flags, &out->imageFormatProperties);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceSparseImageFormatProperties(VkPhysicalDevice, VkFormat, VkImageType,
                                                                          VkSampleCountFlagBits, VkImageUsageFlags,
                                                                          VkImageTiling, uint32_t* count,
                                                                          VkSparseImageFormatProperties*) {
    *count = 0;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceToolProperties(VkPhysicalDevice, uint32_t* count,
                                                                 VkPhysicalDeviceToolProperties*) {
    *count = 0;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(VkPhysicalDevice, const char* layer, uint32_t* count,
                                                                    VkExtensionProperties* out) {
    if (layer) return VK_ERROR_LAYER_NOT_PRESENT;
    return Enumerate<VkExtensionProperties>(DeviceExtensions, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceLayerProperties(VkPhysicalDevice, uint32_t* count, VkLayerProperties*) {
    *count = 0;
    return VK_SUCCESS;
}

Device::Device() = default;
Device::~Device() = default;

id<MTLBuffer> Device::Zeros() {
    std::scoped_lock lock{zerosMutex};
    if (!zeros) {
        zeros = [mtl newBufferWithLength:4u << 20 options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked];
        std::memset(zeros.contents, 0, zeros.length);
    }
    return zeros;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                              const VkAllocationCallbacks*, VkDevice* out) {
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
        const auto same = [&](const VkExtensionProperties& e) {
            return !std::strcmp(e.extensionName, info->ppEnabledExtensionNames[i]);
        };
        if (std::none_of(std::begin(DeviceExtensions), std::end(DeviceExtensions), same))
            return Fail(VK_ERROR_EXTENSION_NOT_PRESENT, "device extension %s", info->ppEnabledExtensionNames[i]);
    }
    @autoreleasepool {
        StartFirstUseReport();
        auto device = std::make_unique<Device>();
        device->physical = From<PhysicalDevice>(physical);
        device->mtl = device->physical->mtl;
        NSError* error = nil;
        MTLResidencySetDescriptor* set = [MTLResidencySetDescriptor new];
        set.initialCapacity = 4096;
        device->residency = [device->mtl newResidencySetWithDescriptor:set error:&error];
        if (!device->residency)
            return Fail(VK_ERROR_INITIALIZATION_FAILED, "residency set: %s", error.localizedDescription.UTF8String);
        auto queue = std::make_unique<Queue>();
        queue->device = device.get();
        queue->mtl = [device->mtl newCommandQueueWithMaxCommandBufferCount:256];
        if (!queue->mtl) return Fail(VK_ERROR_INITIALIZATION_FAILED, "command queue");
        [queue->mtl addResidencySet:device->residency];
        device->queue = std::move(queue);
        device->nullBuffer = [device->mtl newBufferWithLength:65536
                                                      options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked];
        MTLSamplerDescriptor* plain = [MTLSamplerDescriptor new];
        plain.supportArgumentBuffers = YES;
        device->nullSampler = [device->mtl newSamplerStateWithDescriptor:plain];
        if (!device->nullBuffer || !device->nullSampler) return Fail(VK_ERROR_OUT_OF_DEVICE_MEMORY, "empty descriptors");
        device->MakeResident(device->nullBuffer);
        device->shaders = ShaderCompiler::Create(device->mtl);
        device->meta = MetaPipelines::Create(*device);
        if (!device->shaders || !device->meta)
            return Fail(VK_ERROR_INITIALIZATION_FAILED, "driver pipelines");
        ForgetFailures(device.get());
        *out = To<VkDevice>(device.release());
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkDestroyDevice(VkDevice handle, const VkAllocationCallbacks*) {
    if (!handle) return;
    @autoreleasepool {
        vkDeviceWaitIdle(handle);
        ForgetFailures(From<Device>(handle));
        delete From<Device>(handle);
    }
}

VKAPI_ATTR void VKAPI_CALL vkGetDeviceQueue(VkDevice device, uint32_t, uint32_t, VkQueue* out) {
    *out = To<VkQueue>(From<Device>(device)->queue.get());
}

VKAPI_ATTR void VKAPI_CALL vkGetDeviceQueue2(VkDevice device, const VkDeviceQueueInfo2*, VkQueue* out) {
    *out = To<VkQueue>(From<Device>(device)->queue.get());
}

VKAPI_ATTR void VKAPI_CALL vkExportMetalObjectsEXT(VkDevice handle, VkExportMetalObjectsInfoEXT* info) {
    auto* device = From<Device>(handle);
    for (auto* next = reinterpret_cast<VkBaseOutStructure*>(const_cast<void*>(info->pNext)); next; next = next->pNext) {
        switch (next->sType) {
        case VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT:
            reinterpret_cast<VkExportMetalDeviceInfoEXT*>(next)->mtlDevice = device->mtl;
            break;
        case VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT:
            reinterpret_cast<VkExportMetalCommandQueueInfoEXT*>(next)->mtlCommandQueue = device->queue->mtl;
            break;
        case VK_STRUCTURE_TYPE_EXPORT_METAL_BUFFER_INFO_EXT: {
            auto* p = reinterpret_cast<VkExportMetalBufferInfoEXT*>(next);
            p->mtlBuffer = From<Memory>(p->memory)->buffer;
            break;
        }
        case VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT: {
            auto* p = reinterpret_cast<VkExportMetalTextureInfoEXT*>(next);
            if (p->imageView) p->mtlTexture = From<ImageView>(p->imageView)->attachment;
            else if (p->bufferView) p->mtlTexture = From<BufferView>(p->bufferView)->texture;
            else p->mtlTexture = From<Image>(p->image)->texture;
            break;
        }
        case VK_STRUCTURE_TYPE_EXPORT_METAL_SHARED_EVENT_INFO_EXT: {
            auto* p = reinterpret_cast<VkExportMetalSharedEventInfoEXT*>(next);
            p->mtlSharedEvent = p->semaphore ? From<Semaphore>(p->semaphore)->event : nil;
            break;
        }
        default: break;
        }
    }
}

void Device::MakeResident(id<MTLAllocation> allocation) {
    std::scoped_lock lock{residencyMutex};
    [residency addAllocation:allocation];
    residencyDirty = true;
}

void Device::EndResidency(id<MTLAllocation> allocation) {
    std::scoped_lock lock{residencyMutex};
    [residency removeAllocation:allocation];
    residencyDirty = true;
}

void Device::FlushResidency() {
    std::scoped_lock lock{residencyMutex};
    if (!residencyDirty) return;
    residencyDirty = false;
    [residency commit];
}

id<MTLBuffer> Device::AcquireUpload(NSUInteger bytes) {
    {
        std::scoped_lock lock{uploadMutex};
        for (auto it = freeUploads.begin(); it != freeUploads.end(); ++it) {
            if ((*it).length < bytes) continue;
            id<MTLBuffer> found = *it;
            freeUploads.erase(it);
            return found;
        }
    }
    id<MTLBuffer> buffer = [mtl newBufferWithLength:std::max(bytes, UploadRing::BlockBytes)
                                            options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeUntracked];
    if (buffer) MakeResident(buffer);
    return buffer;
}

void Device::ReleaseUploads(std::vector<id<MTLBuffer>>&& blocks) {
    std::scoped_lock lock{uploadMutex};
    for (id<MTLBuffer> block : blocks) {
        if (block.length > UploadRing::BlockBytes) EndResidency(block);
        else freeUploads.push_back(block);
    }
    blocks.clear();
}

UploadRing::~UploadRing() {
    if (!used_.empty()) device_.ReleaseUploads(std::move(used_));
}

Upload UploadRing::Take(NSUInteger bytes, NSUInteger align) {
    NSUInteger at = (cursor_ + align - 1) & ~(align - 1);
    if (at + bytes > size_) {
        id<MTLBuffer> block = device_.AcquireUpload(bytes);
        if (!block) return {};
        used_.push_back(block);
        current_ = block;
        host_ = static_cast<uint8_t*>(block.contents);
        address_ = block.gpuAddress;
        size_ = block.length;
        at = 0;
    }
    cursor_ = at + bytes;
    return {current_, at, host_ + at, address_ + at};
}

std::vector<id<MTLBuffer>> UploadRing::Detach() {
    current_ = nil;
    host_ = nullptr;
    cursor_ = size_ = 0;
    return std::exchange(used_, {});
}

}
