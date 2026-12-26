// SPDX-License-Identifier: MPL-2.0
#include "device_report.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <vector>

#include "vk/vk.h"

namespace {

using gfx::R;

struct Text {
    std::string all;
    __attribute__((format(printf, 2, 3))) void line(const char* format, ...) {
        char s[1024];
        va_list args;
        va_start(args, format);
        std::vsnprintf(s, sizeof s, format, args);
        va_end(args);
        all += s;
        all += '\n';
    }
};

std::vector<VkExtensionProperties> extensions() {
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(R.pd, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> e(n);
    vkEnumerateDeviceExtensionProperties(R.pd, nullptr, &n, e.data());
    e.resize(n);
    std::sort(e.begin(), e.end(), [](const auto& a, const auto& b) { return std::string(a.extensionName) < b.extensionName; });
    return e;
}

const char* yes(bool b) { return b ? "yes" : "NO"; }

std::string uses(VkFormat format) {
    VkFormatProperties p{};
    vkGetPhysicalDeviceFormatProperties(R.pd, format, &p);
    static constexpr struct { VkFormatFeatureFlags bit; const char* name; } kUses[] = {
        {VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT, "depth"}, {VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT, "colour"}, {VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT, "blending"},
        {VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT, "sampled"}, {VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT, "linear"}, {VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT, "storage"},
        {VK_FORMAT_FEATURE_BLIT_SRC_BIT, "blit from"}, {VK_FORMAT_FEATURE_BLIT_DST_BIT, "blit to"},
    };
    std::string s;
    for (const auto& u : kUses)
        if (p.optimalTilingFeatures & u.bit) s += (s.empty() ? "" : ", ") + std::string(u.name);
    return s.empty() ? "NO" : s;
}

}  // namespace

std::string device_lacks() {
    VkPhysicalDeviceFeatures f{};
    vkGetPhysicalDeviceFeatures(R.pd, &f);
    std::string s;
    if (!f.fullDrawIndexUint32) s += "fullDrawIndexUint32: an index holds the numbers of a vertex and of its object; without it nothing can be drawn\n";
    if (R.props.limits.maxPerStageDescriptorStorageBuffers < 2) s += "storage buffers: the vertex shader reads vertices and tables from two\n";
    return s;
}

std::string device_report() {
    Text t;
    const VkPhysicalDeviceLimits& l = R.props.limits;
    VkPhysicalDeviceFeatures f{};
    vkGetPhysicalDeviceFeatures(R.pd, &f);
    const std::vector<VkExtensionProperties> all = extensions();
    auto has = [&](const char* name) { return std::any_of(all.begin(), all.end(), [&](const auto& e) { return !std::string(name).compare(e.extensionName); }); };

    t.line("device: %s, vendor %04X, device %04X", R.props.deviceName, R.props.vendorID, R.props.deviceID);
    t.line("driver: %s, version %08X", R.driverInfo.c_str(), R.props.driverVersion);
    t.line("Vulkan: %u.%u.%u", VK_API_VERSION_MAJOR(R.props.apiVersion), VK_API_VERSION_MINOR(R.props.apiVersion), VK_API_VERSION_PATCH(R.props.apiVersion));

    t.line("\nneeded:");
    t.line("  fullDrawIndexUint32: %s, largest index %u", yes(f.fullDrawIndexUint32), l.maxDrawIndexedIndexValue);
    t.line("  storage buffers in one stage: %u, of %u bytes at most, in one pipeline %u", l.maxPerStageDescriptorStorageBuffers, l.maxStorageBufferRange, l.maxDescriptorSetStorageBuffers);
    t.line("\nwanted:");
    t.line("  dualSrcBlend: %s, targets with it %u", yes(f.dualSrcBlend), l.maxFragmentDualSrcAttachments);
    t.line("  logicOp: %s", yes(f.logicOp));
    t.line("  depthClamp: %s", yes(f.depthClamp));
    t.line("  textureCompressionBC: %s", yes(f.textureCompressionBC));
    t.line("  textureCompressionASTC_LDR: %s", yes(f.textureCompressionASTC_LDR));
    t.line("  vertexPipelineStoresAndAtomics: %s (not used)", yes(f.vertexPipelineStoresAndAtomics));
    t.line("  fragmentStoresAndAtomics: %s (not used)", yes(f.fragmentStoresAndAtomics));
    t.line("  shaderInt16: %s (not used)", yes(f.shaderInt16));

    t.line("\nformats:");
    static constexpr struct { VkFormat format; const char* name; } kFormats[] = {
        {VK_FORMAT_D32_SFLOAT, "D32_SFLOAT"}, {VK_FORMAT_X8_D24_UNORM_PACK32, "X8_D24_UNORM"}, {VK_FORMAT_D24_UNORM_S8_UINT, "D24_UNORM_S8"}, {VK_FORMAT_D32_SFLOAT_S8_UINT, "D32_SFLOAT_S8"},
        {VK_FORMAT_D16_UNORM, "D16_UNORM"}, {VK_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM"}, {VK_FORMAT_R16G16B16A16_SFLOAT, "R16G16B16A16_SFLOAT"}, {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "BC1_RGBA"},
        {VK_FORMAT_BC7_UNORM_BLOCK, "BC7"}, {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, "ASTC_4x4"}, {VK_FORMAT_ASTC_8x8_UNORM_BLOCK, "ASTC_8x8"}, {VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, "ETC2_RGBA8"},
    };
    for (const auto& k : kFormats) t.line("  %s: %s", k.name, uses(k.format).c_str());

    VkPhysicalDeviceSubgroupProperties groups{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &groups, {}};
    vkGetPhysicalDeviceProperties2(R.pd, &p2);
    VkPhysicalDeviceShaderFloat16Int8Features small{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES};
    VkPhysicalDevice16BitStorageFeatures stored{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
    const bool asks_small = has(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME) || R.props.apiVersion >= VK_API_VERSION_1_2;
    if (asks_small) stored.pNext = &small;
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &stored, {}};
    vkGetPhysicalDeviceFeatures2(R.pd, &f2);
    t.line("\nshaders:");
    t.line("  16-bit floats: %s; in storage buffers: %s; 8-bit whole numbers: %s", yes(small.shaderFloat16), yes(stored.storageBuffer16BitAccess), yes(small.shaderInt8));
    static constexpr const char* kOperations[] = {"basic", "vote", "arithmetic", "ballot", "shuffle", "relative shuffle", "clustered", "quad"};
    std::string operations, stages;
    for (unsigned i = 0; i < 8; ++i)
        if (groups.supportedOperations >> i & 1) operations += (operations.empty() ? "" : ", ") + std::string(kOperations[i]);
    if (groups.supportedStages & VK_SHADER_STAGE_VERTEX_BIT) stages += " vertex";
    if (groups.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) stages += " fragment";
    if (groups.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) stages += " compute";
    t.line("  subgroups: of %u, in%s; %s", groups.subgroupSize, stages.empty() ? " no stage" : stages.c_str(), operations.c_str());
    t.line("  compute: %u invocations, group %u x %u x %u, shared memory %u bytes", l.maxComputeWorkGroupInvocations, l.maxComputeWorkGroupSize[0], l.maxComputeWorkGroupSize[1],
           l.maxComputeWorkGroupSize[2], l.maxComputeSharedMemorySize);

    t.line("\nlimits:");
    t.line("  uniform buffer: %u bytes, steps of %llu; storage buffer: steps of %llu", l.maxUniformBufferRange, static_cast<unsigned long long>(l.minUniformBufferOffsetAlignment),
           static_cast<unsigned long long>(l.minStorageBufferOffsetAlignment));
    t.line("  dynamic uniform buffers in a pipeline: %u; descriptor sets: %u", l.maxDescriptorSetUniformBuffersDynamic, l.maxBoundDescriptorSets);
    t.line("  textures in one stage: %u; push constants: %u bytes; picture: %u", l.maxPerStageDescriptorSampledImages, l.maxPushConstantsSize, l.maxImageDimension2D);
    t.line("  bits below a pixel: corners %u, viewport %u", l.subPixelPrecisionBits, l.viewportSubPixelBits);

    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(R.pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> queues(n);
    vkGetPhysicalDeviceQueueFamilyProperties(R.pd, &n, queues.data());
    t.line("\nqueues (the renderer uses %u):", R.queueFamily);
    for (uint32_t i = 0; i < n; ++i)
        t.line("  %u: %u queues,%s%s%s, timestamps of %u bits, one is %g ns", i, queues[i].queueCount, queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT ? " graphics" : "",
               queues[i].queueFlags & VK_QUEUE_COMPUTE_BIT ? " compute" : "", queues[i].queueFlags & VK_QUEUE_TRANSFER_BIT ? " transfer" : "", queues[i].timestampValidBits, l.timestampPeriod);

    VkPhysicalDeviceMemoryProperties m{};
    vkGetPhysicalDeviceMemoryProperties(R.pd, &m);
    t.line("\nmemory:");
    for (uint32_t i = 0; i < m.memoryTypeCount; ++i) {
        const VkMemoryPropertyFlags p = m.memoryTypes[i].propertyFlags;
        t.line("  type %u: heap %u of %llu MB,%s%s%s%s%s", i, m.memoryTypes[i].heapIndex, static_cast<unsigned long long>(m.memoryHeaps[m.memoryTypes[i].heapIndex].size >> 20),
               p & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ? " device" : "", p & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ? " visible" : "", p & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT ? " coherent" : "",
               p & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? " cached" : "", p & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT ? " lazy" : "");
    }

    t.line("\nextensions that matter here (a newer Vulkan can have them without naming them):");
    for (const char* e : {VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME, VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME, VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
                          VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME, VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME, VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME, VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME})
        t.line("  %s: %s", e, yes(has(e)));
    t.line("\nall extensions:");
    for (const VkExtensionProperties& e : all) t.line("  %s %u", e.extensionName, e.specVersion);
    return t.all;
}
