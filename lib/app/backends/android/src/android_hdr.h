// The window's high dynamic range on Android: the display's HDR/SDR ratio, read through JNI, and a surface of the
// backend's own that the window's frames present to, whose layer tells the compositor how far past SDR white they go.
//
// A window that asks for HDR (android:colorMode="hdr") shows extended range, such as linear scRGB, past SDR white only
// while the layer that holds its buffers says the range that it wants and the range that they were drawn for
// (ASurfaceTransaction_setExtendedRangeBrightness, API level 34). The compositor then brightens the panel and maps the
// buffers' values, which are relative to SDR white, onto it. The UI toolkit says so for the views it draws, but a
// NativeActivity takes the window's surface, the toolkit draws nothing, and the window's layer stays SDR: values above
// 1 clip at SDR white. That layer belongs to the toolkit, which no public call reaches, and a Surface made from a
// SurfaceControl queues its buffers to a child layer of its own, which no call reaches either. So the backend makes
// both ends itself: an image reader (AImageReader), whose ANativeWindow it hands out as the window's surface, and a
// layer under the window's (ASurfaceControl_createFromWindow), to which it hands each image that the swap chain
// presents, in a transaction that also says the ratio that the frame was drawn for. The transactions wait for the
// compositor (back pressure), and each image goes back to the reader once the compositor has let it go.
//
// The display's ratio (Display.getHdrSdrRatio, API level 34) is the headroom of the frames: the brightest value that
// the display shows now, as a multiple of SDR white. It is 1 until a layer on screen asks for more, and then follows
// the panel as it brightens, and as the brightness, the ambient light or power saving change it. Android announces it
// only to a Java listener, which a NativeActivity has no class for, so the backend reads it again while frames run
// (kAndroidHdrPollMilliseconds). The layer asks for the display's highest ratio (Display.getHighestHdrSdrRatio, API
// level 36).
//
// Where any of it is missing (a display that reports no ratio, an Android before 14, a failed call), the backend hands
// out the window's own surface, as it did before, and the frames report SDR.

#pragma once

#include "pr/base.h"
#include "pr/clock.h"
#include "pr/color_space.h"

#include <android/native_activity.h>
#include <android/native_window.h>
#include <jni.h>

PR_ASSUME_NONNULL_BEGIN

namespace pr_impl {

// How often the display's HDR/SDR ratio is read again, in milliseconds, while frames run.
constexpr double kAndroidHdrPollMilliseconds = 100;

// The reader and the layer of the surface (android_hdr.cpp).
struct AndroidHdrPresenter;

// The activity's display, and the surface that shows HDR on it.
struct AndroidHdr {
    // The application's thread in the Java VM, attached by the backend if it was not.
    JavaVM* PR_NULLABLE vm;
    JNIEnv* PR_NULLABLE env;
    bool attached;

    // The activity's display and what it reports. `available` says that the display reports a ratio above 1 and that
    // the platform has the calls that the surface needs.
    jobject PR_NULLABLE display;
    jmethodID PR_NULLABLE getHdrSdrRatio;
    bool available;
    float highest;              // the display's highest ratio
    float limit;                // the most that the program asks for, or zero for all of it
    float ratio;                // the display's ratio, as last read
    PrClockTime readAt;         // when it was read, or the absent time
    float logged;               // the ratio that the log last named
    float drawing;              // the headroom of the frame being drawn, which its image is said to be drawn for

    // The surface while the backend hands one out: the reader and the layer, and the reader's window, its size.
    AndroidHdrPresenter* PR_NULLABLE presenter;
    ANativeWindow* PR_NULLABLE window;
    int32_t width;
    int32_t height;
};

// Reads the display of `activity` on the application's thread, which it attaches to the VM if it must.
void androidHdrStart(AndroidHdr& hdr, ANativeActivity* activity);

// Closes the surface if one is open, forgets the display, and detaches the thread if the start attached it.
void androidHdrEnd(AndroidHdr& hdr);

// Opens the backend's surface over `parent`, the activity's window, at its size, and returns its ANativeWindow, which
// stays valid until androidHdrClose. Returns null, with nothing open, where the window cannot show HDR this way.
ANativeWindow* PR_NULLABLE androidHdrOpen(AndroidHdr& hdr, ANativeWindow* parent);

// Takes the surface's layer off the screen and lets the surface go. A swap chain over it may outlive it, and presents
// to nothing then.
void androidHdrClose(AndroidHdr& hdr);

// Returns true if the surface is open at a size other than that of `parent`: the backend then opens it again.
bool androidHdrResized(const AndroidHdr& hdr, ANativeWindow* PR_NULLABLE parent);

// Runs after each frame: reads the display's ratio again, for the next frame, if kAndroidHdrPollMilliseconds passed
// since it was last read.
void androidHdrUpdate(AndroidHdr& hdr, PrClockTime time);

// Runs before each frame: keeps the headroom that the frame reports as the one that its image is drawn for.
void androidHdrDrawing(AndroidHdr& hdr, float headroom);

// Hands the newest image that the swap chain presented to the layer, if there is one. Runs after each frame, and as the
// loop runs, for a swap chain that presents from another thread.
void androidHdrPresent(AndroidHdr& hdr);

// Asks for the display's rate for the surface's layer, where the reader's window would ask in vain.
void androidHdrFrameRate(AndroidHdr& hdr, float rate);

// Writes the display's headroom to `color`: the display's ratio while the backend's surface is open, and SDR otherwise,
// since the window's own layer clips at SDR white. SDR white is 1 in the surface's values, whatever the panel shows it
// at, so `sdrWhite` stays 0, as on Apple's platforms.
void androidHdrColor(const AndroidHdr& hdr, PrColorDisplay& color);

} // namespace pr_impl

PR_ASSUME_NONNULL_END
