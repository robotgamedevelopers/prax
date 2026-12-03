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
// refreshes (AChoreographer), and report the content rect that the system's bars leave as the safe area.
//
// The lifecycle is Active while the activity is resumed and has the focus, Inactive while it is started otherwise, as
// when the notification shade takes the focus, and Background once it stops. The destruction of the activity sends the
// window CloseRequested, and the run ends. A change of configuration sends DisplaysChanged if the display's density,
// size or orientation changed, and LocaleChanged if the language or the country did. The system's low memory sends
// LowMemory.
//
// The one display is the device's screen, at the configuration's density. Its refresh rate is the choreographer's, or
// 60 Hz until it reports one.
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

#if defined(__cplusplus)
}
#endif

PR_ASSUME_NONNULL_END
