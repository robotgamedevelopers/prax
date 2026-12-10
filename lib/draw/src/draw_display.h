// Display internals: the decisions a presenter makes about its swap chain, apart from the device, so that tests drive
// them.

#pragma once

#include "pr/draw_display.h"

PR_ASSUME_NONNULL_BEGIN

namespace pr_impl {

// Returns the description that a presenter creates its swap chain over `surface` with, for a presenter whose
// description asks `asked`: as asked, except that a swap chain over a Wayland surface that asks Vsync presents the
// newest frame (Latest). The Wayland backend paces a window's frames by the surface's frame callbacks, and waits for
// them with a timeout, since the compositor sends none for a surface that it does not show. A swap chain that presents
// each frame in turn waits for the same callbacks inside its present, with no timeout (Mesa's FIFO), so a window that
// was hidden and shown again blocked its thread in the first present after the show, for good. Presenting the newest
// frame never waits, and the backend's pacing still keeps frames to the compositor's rate.
PrGpuSwapChainDesc drawPresenterSwapChainDesc(PrSurface surface, const PrGpuSwapChainDesc& asked);

// What a presenter does with its swap chain for a window's surface (prDrawPresenterSetSurface).
enum {
    DrawPresenterSurfaceAction_Keep,    // presents to the swap chain that it has
    DrawPresenterSurfaceAction_Make,    // makes the swap chain, again if it has one
    DrawPresenterSurfaceAction_Drop,    // drops the swap chain, if it has one, and presents nothing
};
typedef uint8_t DrawPresenterSurfaceAction;

// Returns what a presenter that has a swap chain over `held`, if `hasSwapChain`, does for `surface`. It keeps the swap
// chain while `surface` is `held`: the same kind and the same handle. It makes the swap chain again for any other
// surface, such as the new native window that an Android activity gets when it comes back from the background, and
// makes one when a surface comes. A surface whose handle is null is none, which a window gives while it has no surface,
// and drops the swap chain.
DrawPresenterSurfaceAction drawPresenterSurfaceAction(bool hasSwapChain, PrSurface held, PrSurface surface);

} // namespace pr_impl

PR_ASSUME_NONNULL_END
