// The tests of which DXGI adapters the Direct3D backends pass over (gpu_shared_dxgi.h), which need no device.

#include "gpu/backends/shared/src/gpu_shared_dxgi.h"

#include "tools/harness/test.h"

namespace pr_impl {

namespace {

constexpr uint32_t kNvidia = 0x10de;
constexpr uint32_t kAmd = 0x1002;
constexpr uint32_t kIntel = 0x8086;

} // namespace

TEST_CASE("gpu shared dxgi: hardware adapters are kept") {
    CHECK(!gpuSharedDxgiRendersInSoftware(0, kNvidia));
    CHECK(!gpuSharedDxgiRendersInSoftware(0, kAmd));
    CHECK(!gpuSharedDxgiRendersInSoftware(0, kIntel));
    // DXGI_ADAPTER_FLAG_REMOTE alone is not software.
    CHECK(!gpuSharedDxgiRendersInSoftware(1, kNvidia));
}

TEST_CASE("gpu shared dxgi: the Basic Render Driver is passed over") {
    CHECK(gpuSharedDxgiRendersInSoftware(kGpuSharedDxgiFlagSoftware, kGpuSharedDxgiVendorMicrosoft));
    CHECK(gpuSharedDxgiRendersInSoftware(kGpuSharedDxgiFlagSoftware, 0));
}

TEST_CASE("gpu shared dxgi: Microsoft adapters without the software flag are passed over") {
    // The Basic Display Adapter of a machine with no GPU driver, and the Remote Display Adapter, report no flags.
    CHECK(gpuSharedDxgiRendersInSoftware(0, kGpuSharedDxgiVendorMicrosoft));
    CHECK(gpuSharedDxgiRendersInSoftware(1, kGpuSharedDxgiVendorMicrosoft));
}

} // namespace pr_impl
