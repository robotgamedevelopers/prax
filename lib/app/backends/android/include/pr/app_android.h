// The Android application backend: a NativeActivity's window, input and lifecycle, through the NDK's native_app_glue.
//
// The program is a NativeActivity's shared library, whose android_main() native_app_glue calls on a thread of its own.
// android_main hands the glue's android_app to the backend (prAppAndroidSetActivity), creates the application, and runs
// it on that thread, which becomes the application's:
//
//     void android_main(struct android_app* activity) {
//         prAppAndroidSetActivity(activity);
//         PrApp* app = prAppCreate(PrAppBackend_Default, NULL);
//         prAppRun(app, handler);
//         prAppDestroy(app);
//     }
//
// The backend links the glue, and keeps its ANativeActivity_onCreate in a shared library that links pr_app. The run
// owns the glue's commands and input (android_app::onAppCmd and android_app::onInputEvent), and returns once the
// activity is destroyed. A program that stops the run finishes the activity, and the run returns once the activity is
// destroyed.
//
// The application has a Single window, which fills the activity. Its surface is a PrSurfaceKind_AndroidWindow, the
// activity's ANativeWindow, which exists only between the glue's INIT_WINDOW and TERM_WINDOW: prAppWindowSurface
// answers InvalidState while there is none. The window opens with its first frame, and its frames and its pointer and
// key events come only while the native window exists. A new native window is a new surface, so a program compares the
// surface's handle at each frame and makes its swap chain again when it changes. The frames follow the display's
// refreshes (AChoreographer). Their safe area and keyboard are the insets that the program's activity reports
// (prAppAndroidSetInsets), and until it reports any, the safe area is the content rect that native_app_glue reports.
//
// The lifecycle is Active while the activity is resumed and has the focus, Inactive while it is started otherwise, as
// when the notification shade takes the focus, and Background once it stops. The destruction of the activity sends the
// window CloseRequested, and the run ends. A change of configuration sends DisplaysChanged if the display's density,
// size or orientation changed, and LocaleChanged if the language or the country did. The system's low memory sends
// LowMemory.
//
// The one display is the device's screen, at the configuration's density. Its refresh rate is the choreographer's, or
// 60 Hz until it reports one. Its headroom is the display's HDR/SDR ratio (Display.getHdrSdrRatio), read again while
// frames run, and its potential headroom the highest it can be. Where the display reports a ratio (Android 14 and
// later), the window's surface is not the activity's native window but an image reader's, whose images the backend
// hands to a layer of its own under the window's, which asks the compositor for the display's highest ratio and says
// that each frame is drawn for the headroom that the frame reported: a NativeActivity's own layer shows nothing past
// SDR white. A change of the window's size makes a new surface. A swap chain in linear scRGB then shows values above 1
// as brighter than SDR white, up to the headroom; SDR white is 1. Elsewhere the surface is the native window, and the
// headroom 1.
//
// Fingers, pens and the mouse are pointers, and the mouse's wheel scrolls in lines. Keys report their position and
// their meaning on a US layout, without text, since the NDK has no keyboard layouts. Text comes from the input method
// that the program's activity hosts in Java, through prAppAndroidTextInput and prAppAndroidSetTextInputFn. The back key
// is a key whose meaning is GoBack, which the window receives instead of the system, so a program that goes back by
// leaving stops the run.
//
// The clipboard, files, dialogs, drags, sharing and URLs are not supported yet: reads and writes answer NotSupported, a
// drag ends with None, and a share answers NotSupported.

#pragma once

#include "pr/app.h"
#include "pr/base.h"

PR_ASSUME_NONNULL_BEGIN

#if defined(__cplusplus)
extern "C" {
#endif

// The glue's state of the activity (android_native_app_glue.h).
struct android_app;

// Hands the activity of native_app_glue to the backend, for the application that prAppAndroidCreate creates next.
// android_main calls it first. Null takes the activity back once the application is destroyed.
void prAppAndroidSetActivity(struct android_app* PR_NULLABLE activity);

// Returns the activity that prAppAndroidSetActivity handed over, or null.
struct android_app* PR_NULLABLE prAppAndroidActivity(void);

// Creates an application over the activity that prAppAndroidSetActivity handed over. Returns null if none was. A
// process runs one at a time.
PrApp* PR_NULLABLE prAppAndroidCreate(const PrAppOptions* options);

// The input method's side of text input, which the program's Java input method calls through JNI.
//
// The backend calls `fn` on the application's thread when the text input of the window's latest output changes:
// `editing` says whether text is being edited, which shows the on-screen keyboard, and `kind` and `caret`, in the
// window's logical pixels, describe it. A null `fn` stops the calls.
typedef void (*PrAppAndroidTextInputFn)(void* PR_NULLABLE context, bool editing, PrAppTextInputKind kind, PrRect caret);
void prAppAndroidSetTextInputFn(PrApp* app, PrAppAndroidTextInputFn PR_NULLABLE fn, void* PR_NULLABLE context);

// Delivers the input method's text to the window: a Text, CompositionUpdate or CompositionEnd event of `text`, with
// `selection` for a CompositionUpdate. The text is copied. Any thread may call it, and the event arrives on the
// application's thread, while the window has a surface.
void prAppAndroidTextInput(PrApp* app, PrAppEventKind kind, PrStringView text, PrAppTextRange selection);

// The window's insets and the on-screen keyboard, which the program's activity reports from Java, since the NDK has no
// insets. Under edge to edge, the window fills the screen, under the system's bars and the display's cutout, and the
// content rect of native_app_glue leaves none of them out.
//
// The activity's onApplyWindowInsets passes the insets of WindowInsets.Type.systemBars() | displayCutout() as `left`,
// `top`, `right` and `bottom`, and the bottom inset of WindowInsets.Type.ime() as `ime`, each in the window's pixels.
// The window's frames report them as the safe area and the keyboard (PrAppFrame), in logical pixels at the display's
// density, as the UIKit backend does. The input method's inset counts from the bottom of the window, over the
// navigation bar, so the keyboard is the band of `ime` at the bottom of the window, empty while `ime` is no more than
// `bottom`, and what the content keeps clear at the bottom is the larger of the two, never their sum. Any thread may
// call it, and a change arrives on the application's thread and requests a frame.
void prAppAndroidSetInsets(PrApp* app, int32_t left, int32_t top, int32_t right, int32_t bottom, int32_t ime);

// Asks the display for no more than `headroom` times SDR white for the window, or for all that it has, which it asks
// for until this is called, if `headroom` is 0. A bright panel costs heat, so a program asks for what its picture uses.
// The frames' headroom follows as the display answers. The application's thread calls it.
void prAppAndroidSetHeadroom(PrApp* app, float headroom);

// Asks the system to run the display at `rate` frames per second for the window, if it can change without a visible
// break, or leaves the rate to the system if `rate` is 0 (ANativeWindow_setFrameRateWithChangeStrategy). A program asks
// here and not through the surface's ANativeWindow, which may be an image reader's, whose rate reaches no display. The
// request holds for the surface that the window has now. The application's thread calls it. Returns false if the window
// has no surface or the system refuses.
bool prAppAndroidSetFrameRate(PrApp* app, float rate);

// Whether a hardware keyboard is attached, which the activity reads from its Configuration's keyboard and
// hardKeyboardHidden. The backend keeps it for the program, as each frame's hardwareKeyboard (PrAppFrame) and as
// prAppAndroidHardwareKeyboard. Any thread may call it, and a change arrives on the application's thread and requests a
// frame.
void prAppAndroidSetHardwareKeyboard(PrApp* app, bool attached);

// Returns whether a hardware keyboard is attached, as the change that last arrived on the application's thread says, or
// false before any. The application's thread calls it.
bool prAppAndroidHardwareKeyboard(const PrApp* app);

#if defined(__cplusplus)
}
#endif

PR_ASSUME_NONNULL_END
