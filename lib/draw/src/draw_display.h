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

} // namespace pr_impl

PR_ASSUME_NONNULL_END
