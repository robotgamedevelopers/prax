// The Vulkan backend's core features.

#include "gpu/backends/vulkan/src/vulkan_features.h"

namespace pr_impl {

VkPhysicalDeviceFeatures vulkanCoreFeaturesRequired() {
    VkPhysicalDeviceFeatures core{};
    core.samplerAnisotropy = VK_TRUE;
    core.independentBlend = VK_TRUE;
    core.multiDrawIndirect = VK_TRUE;
    core.drawIndirectFirstInstance = VK_TRUE;
    core.depthBiasClamp = VK_TRUE;
    core.fragmentStoresAndAtomics = VK_TRUE;
    core.shaderStorageImageReadWithoutFormat = VK_TRUE;
    core.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    return core;
}

VkPhysicalDeviceFeatures vulkanCoreFeaturesEnabled(const VkPhysicalDeviceFeatures& supported) {
    VkPhysicalDeviceFeatures core = vulkanCoreFeaturesRequired();
    core.fillModeNonSolid = supported.fillModeNonSolid;
    core.dualSrcBlend = supported.dualSrcBlend;
    core.textureCompressionBC = supported.textureCompressionBC;
    core.textureCompressionETC2 = supported.textureCompressionETC2;
    core.textureCompressionASTC_LDR = supported.textureCompressionASTC_LDR;
    core.shaderInt64 = supported.shaderInt64;
    core.shaderInt16 = supported.shaderInt16;
    core.vertexPipelineStoresAndAtomics = supported.vertexPipelineStoresAndAtomics;
    return core;
}

} // namespace pr_impl
