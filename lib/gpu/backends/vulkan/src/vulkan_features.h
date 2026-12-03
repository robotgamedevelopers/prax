// The Vulkan backend's core features: those that it needs of a device, and those that it enables where the device has
// them.
//
// The backend needs no stores from the vertex stage (vertexPipelineStoresAndAtomics), which some mobile GPUs lack, such
// as Mali-G1-Ultra. Prax's vertex shaders only read their buffers, as ByteAddressBuffers, which Slang compiles
// NonWritable, as a device without the feature requires, and a device without it refuses a vertex shader that may store
// (vulkanSpirvStoresFromVertex).

#pragma once

#include "gpu/backends/vulkan/src/vulkan_internal.h"

PR_ASSUME_NONNULL_BEGIN

namespace pr_impl {

// Returns the core features that the backend needs of a device, which every device that it picks has.
VkPhysicalDeviceFeatures vulkanCoreFeaturesRequired();

// Returns the core features that the backend enables on a device that has `supported`, which covers those that it
// needs: those, and the optional ones that the device has, such as texture compression and stores from the vertex
// stage.
VkPhysicalDeviceFeatures vulkanCoreFeaturesEnabled(const VkPhysicalDeviceFeatures& supported);

} // namespace pr_impl

PR_ASSUME_NONNULL_END
