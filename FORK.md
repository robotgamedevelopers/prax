# robotgamedevelopers/prax

This is robotgamedevelopers' maintained fork of [pdoane/prax](https://github.com/pdoane/prax), Patrick Doane's Prax
library. Everything of ours is on `main`, over upstream's `main` of 2026-12-28 (d3afdaaa), and `main` is all there is to
read. The branches beside it are the heads of the pull requests that are open on upstream, which main holds too.

## Reading our work

Only what `main` has over upstream's `main`:

```sh
git remote add upstream https://github.com/pdoane/prax.git
git fetch upstream
git diff upstream/main...main                             # as it is today, all of it
git diff upstream/main...main -- lib/audio                # or one subject, by its files below
git log --no-merges --reverse upstream/main..main         # the commits
```

Read the diff first. The commits before e0a90e50 were made on upstream's code of 2026-12-10. That merge brought
upstream's 130 commits since, and ported what they had changed under ours: times on a `PrClock` in milliseconds, files
through a `PrFileSystem`, popups with a gap and a direction, and `prAppRequestQuit` on Linux. So a file's diff is its
present form, and an old commit alone is not. The commits after e0a90e50 are plain, of one subject each, and pick
cleanly in their order.

## What `main` has over upstream

"Needs" names the rows that a row builds on. A row without one stands alone. The number is the pull request that was
opened on upstream, if one was. Unit tests are Prax's own, run on Linux, macOS, Windows and the web.

### Fixes to what upstream has

| Subject | Commits | Files | Why | Tested | Needs |
| --- | --- | --- | --- | --- | --- |
| Layout: a moved node's placement (#288) | fc0500f0 | `lib/layout/src/layout_query.cpp` | A text moved into a new box that took its old box's slot made a query before the next layout read a null fragment. | Two unit tests | |
| AppKit: modifiers do not repeat (#137) | 8e8d2e2d | `lib/app/backends/appkit/src/app_appkit_window.mm` | AppKit throws when `flagsChanged` is asked whether it repeats. | Unit test | |
| clang-cl: `atomicFence` | 3683e0c1 | `lib/core/cpp/include/pr/atomic.h` | It called MSVC's fence, whose header clang-cl does not include, so nothing built with clang-cl. | Nova Stella's Windows build | |
| D3D12: `dxguid` | 3b06013a | `lib/gpu/CMakeLists.txt` | The video decoder's profile GUIDs did not link in a build without the Direct3D 11 backend. | Nova Stella's Windows build | |
| D3D: no software adapters (#173) | 6306c357 | `lib/gpu/backends/shared/src/gpu_shared_adapter.h`, `gpu_shared_dxgi.*` | A machine without a GPU driver got WARP, by an adapter that is not flagged as software, and its window showed nothing. | Unit test | |
| Surface: depth range names (#172) | 88cbaf53 | `lib/surface` | `windows.h` defines `near` and `far` away, which emptied the fields. | Unit test, and visionOS builds | |
| Vulkan: vertex stores optional (#174) | 83c67231 | `lib/gpu/backends/vulkan/src/vulkan_pipeline.*`, `gpu.slang` | Mobile GPUs lack stores from the vertex stage, and had no device at all. | Unit test | |
| Vulkan: a lost surface is made again | 8b2b98a1 | `lib/gpu/backends/vulkan/src/vulkan_swap_chain.cpp` | A lost `VkSurfaceKHR` read as a window that takes no images now, for ever. It is made again once, and is Lost if that fails. | Builds for Linux and Android | |
| Draw: Wayland presents the newest frame | e33c3b72 | `lib/draw/src/draw_display.*` | A FIFO swap chain blocks for ever over a hidden Wayland surface. | Unit test | Linux windows |
| Draw: a presenter follows its surface | d270d583 | `lib/draw/src/draw_display.*`, `pr/draw_display.h` | A window's surface can be replaced while it lives. `prDrawPresenterSetSurface` is new. | Unit test | |
| UIKit: display link rate | 91fac67a | `lib/app/backends/uikit/src/app_uikit.mm` | A 120 Hz iPad stayed at 60 Hz. | On an iPad, before the last update | |
| UIKit: no shortcuts bar (#175) | 5782a48e | `lib/app/backends/uikit/src/uikit_view.mm` | The bar covered a window in which nothing is edited. | Builds for iOS | |
| UIKit: hardware keyboard (#177) | 2e8817fa | `lib/app/backends/uikit`, `pr/app_window.h` | The frame says that a hardware keyboard is the input. | Builds for iOS | UIKit: no shortcuts bar |
| UIKit: a finger pans (#176) | 17e1fad7 | `lib/app/backends/uikit`, `lib/ui`, `examples/app_features` | A drag arrives as Scroll events with the system's coast, where the output asks for it. | Builds for iOS | UIKit: no shortcuts bar |
| Process: start time on Linux | a5b4d9a2 | `lib/process/backends/posix` | The wrong field of `/proc/<id>/stat` was read, always zero. | The launcher's unit test, which failed | |
| Process: `environ` | da2c9c6d, a3c6e718 | `lib/process/backends/posix` | Declared in an anonymous namespace, it did not link on Linux. | Builds on Linux | |

### Building

| Subject | Commits | Files | Why | Tested | Needs |
| --- | --- | --- | --- | --- | --- |
| Shader stamps (#171) | 463c6719 | `cmake/build.cmake`, `cmake/shader_library.cmake` | A no-op rebuild compiled every shader under MSBuild and Make. | Built with Ninja in CI | |
| Metal shaders as source | 7dfe1608 | `cmake/shader_library.cmake`, `gpu_shared_metal.mm` | `PR_GPU_METAL_SHADER_SOURCE`, off by default, lets a machine without the Metal Toolchain build. The device compiles the source. | An application built with it draws | Shader stamps |
| Download retries (#178) | 6716373b | `cmake/pr_dependency.cmake` | A dependency's download is tried again. | In CI | |
| GCC before 16 (#183) | 5d71a46e | `lib/core/cpp/include/pr/type_traits.h` | It lacks `__is_trivially_destructible`. | Not since the last update | |
| A Wasm test under Clang on Linux | 19aa0b07 | `lib/wasm/js/tests/test_wasm_js.cpp` | Clang refuses its unreachable code. | Builds on Linux | |

### Linux

| Subject | Commits | Files | Why | Tested | Needs |
| --- | --- | --- | --- | --- | --- |
| Linux windows and fonts (#179) | 38fcbdc8, cea8bfe9, d543a954, c90a2452, e0a90e50 | `lib/app/backends/{x11,wayland}`, `lib/app/backends/shared/src/app_shared_{linux,xkb,freedesktop}.*`, `lib/font/backends/fontconfig`, `vulkan_platform.cpp`, `cmake/install.cmake` | X11 and Wayland applications, Vulkan's surfaces over both, and the system's fonts. | fontconfig's unit tests. The windows build, and are not covered by a test | |
| Wayland overlay | 780f7f31, 37db93ab | `lib/app/backends/wayland` | An Overlay window is a layer surface where the compositor has wlr-layer-shell. | Builds | Linux windows |
| X11 hotkeys | 1e1864a6 | `lib/app/backends/x11/src/app_x11_input.cpp` | `prAppHotkeyRegister` on X11. | By hand on Xvfb: one event a press, a held key, Caps Lock, a combination that is taken, unregistering | Linux windows |
| PulseAudio output | 7f6f8a71 | `lib/audio/backends/pulse` | Linux had only the memory output, so programs were silent without knowing. One backend serves PulseAudio, and PipeWire by the server that desktops ship with it. libpulse is loaded as the program runs, so neither the build nor the program needs it. | Unit tests over a server that they stand in for. By hand on both servers' null sinks: the samples arrive unchanged, and it follows the default device, an unplugged one and a restarted server | |

### Android

| Subject | Commits | Files | Why | Tested | Needs |
| --- | --- | --- | --- | --- | --- |
| Surface (#180) | 8e11820f | `vulkan_platform.cpp`, `pr/surface.h` | Vulkan presents to an `ANativeWindow`. | Builds with NDK r29 | |
| Fonts (#181) | 32f68288, f9a80e1d | `lib/font/backends/android` | The system's fonts, from `/system/etc/fonts.xml`. | Unit tests, on Linux too | |
| Application | afe99f7b, 41e807c2 | `lib/app/backends/android` | A NativeActivity's window, input, insets and lifecycle. `AndroidLifecycle.tla` models the lifecycle. | Unit tests of the lifecycle, on every platform | Surface |
| A frame as the window goes | 0be9f818 | `lib/app/backends/android/src/app_android.cpp` | The host gets one frame, without a surface, while the native window is still held, so that it destroys its swap chain first. | Builds with NDK r29 | Application |
| HDR | c6720c81 | `lib/app/backends/android/src/android_hdr.*`, `vulkan_swap_chain.cpp` | A NativeActivity's own layer shows nothing past SDR white, and the display's headroom moves. | On a Galaxy tablet before the last update, and it builds since | Application |
| AAudio output (#182) | 27ee0de6, 1bfde482 | `lib/audio/backends/aaudio` | Android's sound. | Unit tests of its decisions, on Linux too | |
| A game's sound | 7ef7cc4b | `lib/audio/select`, `pr/audio.h`, `lib/audio/backends/aaudio` | `prAudioOutputCreateWithUsage`. An interface's sounds, the default, follow the ringer, so a game's were silent on vibrate. | Unit tests | AAudio output |

### GPU

| Subject | Commits | Files | Why | Tested | Needs |
| --- | --- | --- | --- | --- | --- |
| Shared memory | 2b2ab354 | `pr/gpu.h`, `gpu_d3d12.cpp`, `gpu_vulkan.cpp` | `PrGpuFeatureFlag_SharedMemory` is a GPU without memory of its own. Patrick wrote it. | Builds | |

The changes to `tools/lint/lint.py` register the system headers that these files include (fbf69610, 861d21cd, 44f18c61 and
404547a3 are such). 62b61e60 is the Linux work once more, from another branch.

## Not carried

- The build's warnings for clang-cl (#184, 9603995e): upstream has its own (#203), which the merge took.

## Updating from upstream

1. `git fetch upstream`, and merge `upstream/main` into `main` with one merge commit, which also ports our work to what
   changed. Never rebase or force-push `main`: other repositories pin its commits.
2. Run CI (`.github/workflows/ci.yml`, by `workflow_dispatch`, or `./dev.sh ci` on a build machine). It covers neither
   Linux nor Android: run `./dev.sh ci debug default linux` on Linux, and build the libraries for arm64 with the NDK
   (`-DPR_TLS_OPENSSL=OFF`).
3. When upstream takes a row, remove it here.

## Rules

- `main` is the only branch that lasts, but for the head of an open pull request, which its deletion would close. A change is a plain commit of one subject on top of it, whose message says what
  and why, with its row in the tables above. The only merge commits are the updates from upstream.
- We never push to `pdoane/prax`. It is read-only to us.
- Nothing here is of a particular program that uses Prax.

## Licence

Unchanged: MIT OR Apache-2.0, as upstream (`LICENSE-MIT`, `LICENSE-APACHE`). The licence files are upstream's,
untouched.
