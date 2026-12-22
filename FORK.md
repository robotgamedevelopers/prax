# robotgamedevelopers/prax

This is robotgamedevelopers' maintained fork of [pdoane/prax](https://github.com/pdoane/prax), Patrick Doane's Prax
library.

## Why it exists

Upstream is public, and Patrick reviews every line and tests on devices. He is not ready to take our Linux and Android
work yet, and asked us to keep it in a fork of our own until he is. This is that fork.

## What `main` is

`main` is upstream's `main` plus the branches below, each merged with a merge commit that names it. Each branch is also
an open pull request against upstream, by the number given.

| Branch | Upstream PR | What it adds |
| --- | --- | --- |
| `rowan/clang-cl-warning-flags` | #184 | The build gives clang-cl MSVC's warning options, not GCC's. |
| `rowan/gcc-trivially-destructible-fallback` | #183 | `type_traits.h` falls back to `__has_trivial_destructor` on GCC before 16. |
| `download-retries` | #178 | A dependency's download is retried when it fails. |
| `pr/slang-stamp` | #171 | `pr_slang` has a stamp output, so a no-op rebuild compiles no shader under MSBuild or Make. |
| `pr/d3d-skip-software-adapters` | #173 | The D3D backends pass over adapters that render in software. |
| `pr/surface-depth-names` | #172 | A session's depth range is `nearDistance` and `farDistance`, which `windows.h` does not define away. |
| `pr/vulkan-vertex-stores-optional` | #174 | Vulkan: stores from the vertex stage are optional, for mobile GPUs without them. |
| `appkit-modifier-repeat` | #137 | AppKit: a modifier's `flagsChanged` no longer asks whether it repeats. |
| `pr/uikit-no-shortcuts-bar` | #175 | UIKit: no shortcuts bar while nothing is edited. |
| `pr/uikit-hardware-keyboard` | #177 | UIKit: the frame says when a hardware keyboard is the input (on top of #175). |
| `pr/uikit-touch-pan` | #176 | UIKit: a finger's drag pans, as Scroll events with the system's coast. |
| `linux-split-112` | #179 | Linux: the X11 and Wayland app backends, Vulkan surfaces for both, and fontconfig system fonts. |
| `android-surface-split` | #180 | Android: an `ANativeWindow` surface, presented by Vulkan. |
| `android-font-split` | #181 | Android: system fonts from `/system/etc/fonts.xml`. |
| `android-audio-aaudio` | #182 | Android: an AAudio audio backend. |

Where two branches change the same lines (the Linux and Android surfaces and fonts), the merge keeps both.

### Also carried (no upstream PR yet)

Merged from the branch `nexus-v2-upstream`, where this work is ported onto upstream's split backend layout.

| Work | Commits | What it adds |
| --- | --- | --- |
| Android app backend | afe99f7b, 41e807c2 | `lib/app`'s Android backend over NativeActivity, with insets and the keyboard. |
| Wayland re-role | cea8bfe9 | A surface has no buffer when it takes its role again. |
| Wayland hidden frame | d543a954 | A hidden frame's first window geometry is never empty. |
| Wayland overlay | 780f7f31, 37db93ab, 44f18c61 | An Overlay window is a layer surface where the compositor has wlr-layer-shell. |
| UIKit display link rate | 91fac67a | Branch `uikit-display-link-rate`: the display link asks for the screen's fastest rate once the screen is known, so a 120 Hz iPad is not held at 60 Hz. |
| Metal shader source | 7dfe1608 | Branch `metal-shader-source`: with the CMake option `PR_GPU_METAL_SHADER_SOURCE` (off by default), a Metal shader library holds the Metal source that Slang generates and the device compiles it, so a machine without the Metal Toolchain builds it. Off, the metallib path is unchanged. Carried from nova-stella 9fe2563e. |

### Also carried: the two presenter fixes, cut again for `lib/draw`

Their old files (`lib/studio/app`) no longer exist upstream, so both were cut again against
`lib/draw/src/draw_display.cpp` (branch `nexus-v2-upstream-recut`):

- e33c3b72, "draw: a presenter over a Wayland surface presents the newest frame" (was c396c417).
- d270d583, "draw: a presenter's swap chain follows its window's surface" (was 8dbacfad). New public call
  `prDrawPresenterSetSurface`; an app calls it before each frame with `prAppWindowSurface(window)`.

### Owed

- A Linux desktop job and an Android job in this fork's CI: upstream's matrix has neither, so that work is
  built only on a fleet bench today. Android has not been built anywhere (no bench has an NDK).
- Linux build faults in upstream's own code, found building this line on Ubuntu (clang 21, GCC 15):
  `process_posix.cpp:169` (`extern char** environ` inside an anonymous namespace), `test_wasm_js.cpp:241`
  (unreachable code), and sign-conversion and shadow warnings under GCC in `format.cpp`, `image_process.cpp`
  and `texture*.cpp`. Five targets that link `libpr_process_posix.a` fail to link until the first is fixed.

### Not carried

- ec21badb, "X11: global hotkeys, by passive key grabs on the root" (optional).
- c99549fe, the Android `hardwareKeyboard` change as nexus v1 has it, on the old layout (optional).

## How to update

1. `git fetch upstream` (`upstream` is `https://github.com/pdoane/prax.git`, fetch only).
2. Merge `upstream/main` into `main` with a merge commit. Never rebase or force-push `main`: other repositories pin its
   commits.
3. Run CI again (`.github/workflows/ci.yml`, by `workflow_dispatch`, or `./dev.sh ci` on a build machine), and build the
   Linux and Android targets, which upstream's CI does not cover.
4. When upstream merges one of the pull requests above, remove its row here.

A new change is made on a branch of its own from `main`, merged here, and added to the table.

## Rules

- Fixes to our work are made here. They are offered upstream as pull requests when Patrick is ready for them.
- We never push to `pdoane/prax`. It is read-only to us.
- Upstream's files are changed only by the branches above, so that each change stays a pull request Patrick can read.

## Licence

Unchanged: MIT OR Apache-2.0, as upstream (`LICENSE-MIT`, `LICENSE-APACHE`). The licence files are upstream's,
untouched.
