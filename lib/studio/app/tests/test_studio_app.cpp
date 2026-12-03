// Tests of Studio's applications.

#include "pr/array.h"
#include "pr/environment.h"
#include "pr/font_set.h"
#include "pr/studio_app.h"

#include "studio/app/src/studio_app_shared.h"

#include "tools/harness/test.h"

extern "C" int prTestStudioAppCApi(void);

TEST_CASE("app: the public headers compile as C") {
    CHECK(prTestStudioAppCApi() == 0);
}

using namespace pr;

namespace pr_impl {
namespace {

// What the window of a run reported.
struct Reports {
    Array<PrStatus> drawStatuses;
    bool closed = false;
    PrStatus closeStatus = PrStatus_Ok;
};

} // namespace
} // namespace pr_impl

using namespace pr_impl;

TEST_CASE("app: a window whose swap chain cannot be made says why it does not draw, and stays open") {
    // The memory device makes no swap chains, so the window can never draw.
    REQUIRE(prEnvironmentSetVariable("PR_BACKEND_GPU", "memory"));
    PrFontSet* fonts = prFontSetCreate(nullptr);
    Reports reports;
    PrStudioWindowDesc window{
        .title = "Draw status",
        .extent = {200, 100},
        .build = [](void*, PrStudioWindow*, PrLayoutNode, PrVec2) {},
        .drawStatus = [](void* context, PrStudioWindow* w, PrStatus status) {
            static_cast<Reports*>(context)->drawStatuses.push(status);
            prStudioAppStop(prStudioWindowStudioApp(w));
        },
        .close = [](void* context, PrStudioWindow*, PrStatus status) {
            Reports& r = *static_cast<Reports*>(context);
            r.closed = true;
            r.closeStatus = status;
        },
        .context = &reports,
    };
    PrStudioAppDesc app{.fonts = fonts, .window = &window};
    PrStatus status = prStudioAppRun(&app);
    prEnvironmentRemoveVariable("PR_BACKEND_GPU");
    prFontSetDestroy(fonts);
    if (status == PrStatus_NotSupported)
        return;     // the build has no application backend
    CHECK(status == PrStatus_Ok);
    // It is told once, and not again for each frame that still cannot draw.
    REQUIRE(reports.drawStatuses.count() == 1);
    CHECK(reports.drawStatuses[0] == PrStatus_NotSupported);
    // The window opened, so it closes without a failure of its own.
    CHECK(reports.closed);
    CHECK(reports.closeStatus == PrStatus_Ok);
}

TEST_CASE("app: a window's swap chain follows its surface, dropped while it has none and made again for a new one") {
    // Two native surfaces of one window, as an Android activity's native window goes with the background and a new one
    // comes with the foreground, and a stand-in for the swap chain that the target holds once it made one.
    int first = 0;
    int second = 0;
    PrSurface before{.kind = PrSurfaceKind_Wayland, .handle = &first};
    PrSurface after{.kind = PrSurfaceKind_Wayland, .handle = &second};
    PrGpuSwapChain* made = reinterpret_cast<PrGpuSwapChain*>(&first);
    StudioWindowTarget target{};
    uint32_t generation = 1;

    // The first frame makes the swap chain.
    CHECK(studioWindowTargetAction(target, generation, false, &before) == StudioWindowTargetAction_Open);
    target.swapChain = made;
    target.generation = generation;
    target.surface = before;
    // The frames after it keep it, while the surface stays.
    CHECK(studioWindowTargetAction(target, generation, false, &before) == StudioWindowTargetAction_Keep);
    PrSurface copy = before;
    CHECK(studioWindowTargetAction(target, generation, false, &copy) == StudioWindowTargetAction_Keep);
    // The window goes to the background, and its surface with it: the swap chain is dropped.
    CHECK(studioWindowTargetAction(target, generation, false, nullptr) == StudioWindowTargetAction_Drop);
    target = StudioWindowTarget{};
    CHECK(studioWindowTargetAction(target, generation, false, nullptr) == StudioWindowTargetAction_Drop);
    // It comes back with a new surface, which gets a swap chain of its own.
    CHECK(studioWindowTargetAction(target, generation, false, &after) == StudioWindowTargetAction_Open);
    target.swapChain = made;
    target.generation = generation;
    target.surface = after;
    CHECK(studioWindowTargetAction(target, generation, false, &after) == StudioWindowTargetAction_Keep);

    // A new surface makes the swap chain again even when no frame saw the old one go.
    CHECK(studioWindowTargetAction(target, generation, false, &before) == StudioWindowTargetAction_Open);
    // So does a surface of another kind with the same handle.
    PrSurface other{.kind = PrSurfaceKind_Xcb, .handle = &second};
    CHECK(studioWindowTargetAction(target, generation, false, &other) == StudioWindowTargetAction_Open);
    // A new device and a change to or from alpha make it again, as before.
    CHECK(studioWindowTargetAction(target, generation + 1, false, &after) == StudioWindowTargetAction_Open);
    CHECK(studioWindowTargetAction(target, generation, true, &after) == StudioWindowTargetAction_Open);
}
