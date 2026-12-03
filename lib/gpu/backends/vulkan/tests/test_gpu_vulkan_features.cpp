// The tests of what the Vulkan backend asks of a device and of a shader, without a device: the core features that it
// needs and those that it enables, and the vertex shaders that store, which a device without stores from the vertex
// stage refuses.

#include "pr/raw_array.h"

#include "gpu/backends/vulkan/src/vulkan_features.h"
#include "gpu/backends/vulkan/src/vulkan_pipeline.h"

#include "tools/harness/test.h"

using namespace pr;

namespace pr_impl {

namespace {

// The features of VkPhysicalDeviceFeatures, as the VkBool32 array that the structure is.
constexpr uint32_t kCoreFeatureCount = sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32);

VkBool32 featureAt(const VkPhysicalDeviceFeatures& features, uint32_t i) {
    return reinterpret_cast<const VkBool32*>(&features)[i];
}

// Returns true if every feature that `wanted` sets, `supported` has.
bool covers(const VkPhysicalDeviceFeatures& supported, const VkPhysicalDeviceFeatures& wanted) {
    for (uint32_t i = 0; i < kCoreFeatureCount; ++i) {
        if (featureAt(wanted, i) && !featureAt(supported, i))
            return false;
    }
    return true;
}

// The core features of a device like Mali-G1-Ultra's: those that the backend needs, and texture compression, without
// stores from the vertex stage.
VkPhysicalDeviceFeatures maliLike() {
    VkPhysicalDeviceFeatures features = vulkanCoreFeaturesRequired();
    features.textureCompressionETC2 = VK_TRUE;
    features.textureCompressionASTC_LDR = VK_TRUE;
    features.shaderInt16 = VK_TRUE;
    features.vertexPipelineStoresAndAtomics = VK_FALSE;
    return features;
}

// A SPIR-V module, assembled an instruction at a time.
struct Module {
    RawArray<uint32_t> words;

    Module() {
        const uint32_t header[] = {0x07230203, 0x00010600, 0, 64, 0};
        for (uint32_t word : header)
            words.push(word);
    }
    ~Module() {
        words.reset();
    }

    template <uint32_t N>
    void op(uint32_t opcode, const uint32_t (&operands)[N]) {
        words.push(((N + 1) << 16) | opcode);
        for (uint32_t operand : operands)
            words.push(operand);
    }

    // An entry point of `model` named by one character, whose variables are `variables`.
    void entry(uint32_t model, uint32_t function, char name, const uint32_t* variables, uint32_t count) {
        words.push(((count + 4) << 16) | 15);
        words.push(model);
        words.push(function);
        words.push(uint32_t(uint8_t(name)));
        for (uint32_t i = 0; i < count; ++i)
            words.push(variables[i]);
    }
    template <uint32_t N>
    void entry(uint32_t model, uint32_t function, char name, const uint32_t (&variables)[N]) {
        entry(model, function, name, variables, N);
    }
};

// SPIR-V's numbers that the module below uses.
constexpr uint32_t kOpTypeInt = 21;
constexpr uint32_t kOpTypeFloat = 22;
constexpr uint32_t kOpTypeImage = 25;
constexpr uint32_t kOpTypeRuntimeArray = 29;
constexpr uint32_t kOpTypeStruct = 30;
constexpr uint32_t kOpTypePointer = 32;
constexpr uint32_t kOpVariable = 59;
constexpr uint32_t kOpDecorate = 71;
constexpr uint32_t kOpMemberDecorate = 72;
constexpr uint32_t kModelVertex = 0;
constexpr uint32_t kModelFragment = 4;
constexpr uint32_t kClassUniformConstant = 0;
constexpr uint32_t kClassStorageBuffer = 12;
constexpr uint32_t kDecorationBlock = 2;
constexpr uint32_t kDecorationNonWritable = 24;

// The ids of the module's variables.
constexpr uint32_t kIdWritten = 20;         // a storage buffer whose block's member is writable
constexpr uint32_t kIdRead = 21;            // a storage buffer whose block's member is NonWritable
constexpr uint32_t kIdImages = 22;          // an array of storage images
constexpr uint32_t kIdReadVariable = 23;    // a storage buffer whose variable is NonWritable
constexpr uint32_t kIdSampled = 24;         // a sampled image

// Assembles a module of seven entry points, each of whose variables is one of the kinds above.
void assemble(Module& m) {
    m.entry(kModelVertex, 10, 'w', {kIdWritten});
    m.entry(kModelVertex, 11, 'r', {kIdRead});
    m.entry(kModelVertex, 12, 'i', {kIdImages});
    m.entry(kModelFragment, 13, 'f', {kIdWritten});
    m.entry(kModelVertex, 14, 'v', {kIdReadVariable});
    m.entry(kModelVertex, 15, 's', {kIdSampled});
    m.entry(kModelVertex, 16, 'n', nullptr, 0);
    m.op(kOpDecorate, {30, kDecorationBlock});
    m.op(kOpDecorate, {31, kDecorationBlock});
    m.op(kOpMemberDecorate, {31, 0, kDecorationNonWritable});
    m.op(kOpDecorate, {kIdReadVariable, kDecorationNonWritable});
    m.op(kOpTypeInt, {40, 32, 0});
    m.op(kOpTypeRuntimeArray, {41, 40});
    m.op(kOpTypeStruct, {30, 41});
    m.op(kOpTypeStruct, {31, 41});
    m.op(kOpTypePointer, {32, kClassStorageBuffer, 30});
    m.op(kOpTypePointer, {33, kClassStorageBuffer, 31});
    m.op(kOpTypeFloat, {42, 32});
    // Images of floats in 2D, neither depth nor arrayed nor multisampled: stored (2) in Rgba32f, and sampled (1).
    m.op(kOpTypeImage, {43, 42, 1, 0, 0, 0, 2, 1});
    m.op(kOpTypeRuntimeArray, {44, 43});
    m.op(kOpTypePointer, {34, kClassUniformConstant, 44});
    m.op(kOpTypeImage, {45, 42, 1, 0, 0, 0, 1, 0});
    m.op(kOpTypePointer, {35, kClassUniformConstant, 45});
    m.op(kOpVariable, {32, kIdWritten, kClassStorageBuffer});
    m.op(kOpVariable, {33, kIdRead, kClassStorageBuffer});
    m.op(kOpVariable, {34, kIdImages, kClassUniformConstant});
    m.op(kOpVariable, {32, kIdReadVariable, kClassStorageBuffer});
    m.op(kOpVariable, {35, kIdSampled, kClassUniformConstant});
}

} // namespace

} // namespace pr_impl

using namespace pr_impl;

TEST_CASE("vulkan needs no stores from the vertex stage, so a device without them, as Mali-G1-Ultra, has what it needs") {
    VkPhysicalDeviceFeatures required = vulkanCoreFeaturesRequired();
    CHECK(required.vertexPipelineStoresAndAtomics == VK_FALSE);
    CHECK(covers(maliLike(), required));
    // What the backend still needs, a device must have.
    VkPhysicalDeviceFeatures lacking = maliLike();
    lacking.fragmentStoresAndAtomics = VK_FALSE;
    CHECK_FALSE(covers(lacking, required));
}

TEST_CASE("vulkan enables stores from the vertex stage, and its other optional features, only where the device has them") {
    VkPhysicalDeviceFeatures required = vulkanCoreFeaturesRequired();
    VkPhysicalDeviceFeatures mali = maliLike();
    VkPhysicalDeviceFeatures enabled = vulkanCoreFeaturesEnabled(mali);
    CHECK(enabled.vertexPipelineStoresAndAtomics == VK_FALSE);
    CHECK(enabled.textureCompressionASTC_LDR == VK_TRUE);
    CHECK(enabled.textureCompressionBC == VK_FALSE);
    // It enables what it needs, and nothing that the device lacks.
    CHECK(covers(enabled, required));
    CHECK(covers(mali, enabled));

    VkPhysicalDeviceFeatures full{};
    for (uint32_t i = 0; i < kCoreFeatureCount; ++i)
        reinterpret_cast<VkBool32*>(&full)[i] = VK_TRUE;
    enabled = vulkanCoreFeaturesEnabled(full);
    CHECK(enabled.vertexPipelineStoresAndAtomics == VK_TRUE);
    CHECK(enabled.textureCompressionBC == VK_TRUE);
    // A device of only what the backend needs gets just that.
    enabled = vulkanCoreFeaturesEnabled(required);
    for (uint32_t i = 0; i < kCoreFeatureCount; ++i)
        CHECK(featureAt(enabled, i) == featureAt(required, i));
}

TEST_CASE("vulkan finds the vertex shaders that may store: to a writable storage buffer or a storage image") {
    Module module;
    assemble(module);
    const char names[] = {'w', 'r', 'i', 'f', 'v', 's', 'n', 'm'};
    PrGpuShaderEntry entries[8] = {};
    for (uint32_t i = 0; i < 8; ++i)
        entries[i].name = PrStringView{&names[i], 1};
    bool stores[8];
    vulkanSpirvStoresFromVertex(module.words.data, module.words.count, entries, 8, stores);
    CHECK(stores[0]);           // a block whose member is writable
    CHECK_FALSE(stores[1]);     // NonWritable on the block's member, as Slang compiles a ByteAddressBuffer
    CHECK(stores[2]);           // an array of storage images
    CHECK_FALSE(stores[3]);     // a fragment shader stores on every device
    CHECK_FALSE(stores[4]);     // NonWritable on the variable
    CHECK_FALSE(stores[5]);     // a sampled image
    CHECK_FALSE(stores[6]);     // no variables
    CHECK_FALSE(stores[7]);     // not in the module
}

TEST_CASE("vulkan reads a truncated SPIR-V module as far as its instructions fit, and finds no store past the end") {
    Module module;
    assemble(module);
    PrGpuShaderEntry entry{};
    entry.name = "w";
    bool stores = true;
    // The header alone holds no entry point.
    vulkanSpirvStoresFromVertex(module.words.data, 5, &entry, 1, &stores);
    CHECK_FALSE(stores);
    // The first entry point's variable is past the end, so it is not a storage buffer.
    vulkanSpirvStoresFromVertex(module.words.data, 10, &entry, 1, &stores);
    CHECK_FALSE(stores);
}
