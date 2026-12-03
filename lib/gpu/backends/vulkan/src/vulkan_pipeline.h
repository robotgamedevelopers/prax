// The Vulkan backend's shader libraries and pipelines.

#pragma once

#include "gpu/backends/vulkan/src/vulkan_internal.h"

PR_ASSUME_NONNULL_BEGIN

namespace pr_impl {

// Sets `out[i]` to whether entry point `i` of a SPIR-V module of `count` words is a vertex shader that may store: one
// whose variables include a storage buffer that is not NonWritable, on the variable or on every member of its block, or
// a storage image or texel buffer that is not. Such a shader runs only on a device with stores from the vertex stage
// (vertexPipelineStoresAndAtomics). An entry point that the module does not hold stores nothing.
void vulkanSpirvStoresFromVertex(const uint32_t* words, size_t count, const PrGpuShaderEntry* entries,
    uint32_t entryCount, bool* out);

// Sets the device's backend functions that vulkan_pipeline.cpp implements.
void vulkanPipelineFunctions(VulkanDevice* d);

} // namespace pr_impl

PR_ASSUME_NONNULL_END
