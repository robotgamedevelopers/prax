// The Android application backend: a NativeActivity's window, input and lifecycle, over native_app_glue's looper.
//
// The run polls the thread's looper, on which the glue's commands and input queue, the choreographer's refreshes and
// the backend's wakes arrive. android_lifecycle.cpp decides what the glue's commands make of the lifecycle, the surface
// and the frames, and android_input.cpp translates the input. No callback runs during another: what arrives during one
// waits for it to return.

#include "pr/app_android.h"

#include "pr/alloc.h"
#include "pr/app_backend.h"
#include "pr/atomic.h"
#include "pr/mutex.h"
#include "pr/raw_array.h"
#include "pr/raw_string.h"
#include "pr/time.h"

#include "app/backends/android/src/android_hdr.h"
#include "app/backends/android/src/android_input.h"
#include "app/backends/android/src/android_lifecycle.h"
#include "app/backends/shared/src/app_shared_data.h"
#include "app/backends/shared/src/app_shared_delivery.h"
#include "app/backends/shared/src/app_shared_events.h"

#include <android/choreographer.h>
#include <android/configuration.h>
#include <android/input.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <pthread.h>
#include <time.h>

namespace pr_impl {

namespace {

// The id of the only display, the device's screen.
constexpr PrAppDisplayId kAndroidScreen = 1;

// The refresh rate of the display until the choreographer reports one.
constexpr float kAndroidDefaultRefreshRate = 60.0f;

// A timer of the program: its tag, when it fires next, and the interval of its repeats, or zero.
struct AndroidTimer {
    uint64_t tag;
    PrClockTime due;
    double interval;
};

// Text of the input method, which waits for the loop.
struct AndroidText {
    PrAppEventKind kind;
    PrRawString text;
    PrAppTextRange selection;
};

// What the configuration says of the display, the locale and the user's preferences.
struct AndroidConfig {
    float pixelRatio;           // the density's pixels per logical pixel, which Android calls a dp
    PrVec2 screen;              // the screen's extent in logical pixels, or zero where the configuration has none
    PrAppOrientation orientation;
    bool dark;
    char language[2];
    char country[2];
};

struct AndroidWindow;

// The application. A process runs one at a time.
struct AndroidApp : PrApp {
    android_app* activity;
    PrAppHandler handler;
    AppDataSources sources;
    AppDataRequests requests;
    AndroidLifecycle lifecycle;
    bool inCallback;                        // a callback is running, and no other may start
    AndroidWindow* PR_NULLABLE window;

    // The window's surface while the backend hands one out, which the backend keeps acquired: the surface of its own
    // that shows HDR (android_hdr.h), or the activity's native window where that cannot be made.
    ANativeWindow* PR_NULLABLE native;
    AndroidHdr hdr;

    AndroidConfig config;
    float refreshRate;
    AChoreographer* PR_NULLABLE choreographer;
    bool vsync;                             // the choreographer called back for a frame

    AndroidPointers pointers;
    bool capsLock;
    RawArray<AndroidTimer> timers;
    PrClock eventClock;                     // the application's clock (prAppClock): the platform's clock of events

    // The events and answers that arrived during the running callback, in order.
    AppEventQueue held;

    // What other threads hand the loop, which `soonLock` guards: the wake that prAppWake asked for, the answers, the
    // input method's text, and the activity's insets and hardware keyboard, each with whether it came since the loop
    // last took it.
    Atomic<bool> wakePending;
    PrMutex soonLock;
    RawArray<AppAnswer*> soon;
    RawArray<AndroidText> texts;
    AndroidInsets handedInsets;
    bool insetsHanded;
    bool handedHardwareKeyboard;
    bool hardwareKeyboardHanded;

    // The activity's insets and hardware keyboard, as the loop last took them. Until the activity reports insets, the
    // safe area is the glue's content rect.
    AndroidInsets insets;
    bool hasInsets;
    bool hardwareKeyboard;

    PrAppAndroidTextInputFn PR_NULLABLE textInputFn;
    void* PR_NULLABLE textInputContext;
};

// The window, which fills the activity.
struct AndroidWindow : PrAppWindow {
    AndroidApp* app;
    AppWindowDelivery delivery;
    PrRawString title;
    PrClockTime lastFrame;
    PrClockTime frameAt;                    // the time that the latest output asked a frame for, or the absent time

    // The text input of the latest output, as the input method was told.
    bool editing;
    PrAppTextInputKind textInputKind;
    PrRect textInput;
};

// The activity that android_main handed over, and the application that runs.
android_app* PR_NULLABLE handedActivity = nullptr;
AndroidApp* PR_NULLABLE runningApp = nullptr;

AndroidApp* appOf(PrApp* app) {
    return static_cast<AndroidApp*>(app);
}

const AndroidApp* appOf(const PrApp* app) {
    return static_cast<const AndroidApp*>(app);
}

AndroidWindow* windowOf(PrAppWindow* window) {
    return static_cast<AndroidWindow*>(window);
}

const AndroidWindow* windowOf(const PrAppWindow* window) {
    return static_cast<const AndroidWindow*>(window);
}

// The time now on the clock that events and frames report, the application's clock (prAppClock): CLOCK_MONOTONIC, as
// Android times input and refreshes.
PrClockTime now() {
    // The clock's identity is one for the process.
    static const PrClockId clock = prClockIdNew();
    timespec time{};
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        PR_FATAL("the monotonic clock is unavailable");
    return PrClockTime{double(time.tv_sec) * 1e3 + double(time.tv_nsec) / 1e6, clock};
}

PrTimeSystem systemNow() {
    timespec time{};
    if (clock_gettime(CLOCK_REALTIME, &time) != 0)
        PR_FATAL("the system time is unavailable");
    return prTimeSystemFromUnix(int64_t(time.tv_sec), uint32_t(time.tv_nsec));
}

// ---------------------------------------------------------------------------------------------------------------------
// The configuration

AndroidConfig configOf(AConfiguration* configuration) {
    AndroidConfig config{};
    int32_t density = AConfiguration_getDensity(configuration);
    if (density == ACONFIGURATION_DENSITY_DEFAULT || density == ACONFIGURATION_DENSITY_ANY ||
            density == ACONFIGURATION_DENSITY_NONE)
        density = ACONFIGURATION_DENSITY_MEDIUM;
    config.pixelRatio = float(density) / float(ACONFIGURATION_DENSITY_MEDIUM);
    config.screen = PrVec2{
        float(AConfiguration_getScreenWidthDp(configuration)),
        float(AConfiguration_getScreenHeightDp(configuration)),
    };
    bool landscape = AConfiguration_getOrientation(configuration) == ACONFIGURATION_ORIENTATION_LAND;
    config.orientation = landscape ? PrAppOrientation_Landscape : PrAppOrientation_Portrait;
    config.dark = AConfiguration_getUiModeNight(configuration) == ACONFIGURATION_UI_MODE_NIGHT_YES;
    AConfiguration_getLanguage(configuration, config.language);
    AConfiguration_getCountry(configuration, config.country);
    return config;
}

// Returns the extent of the window's surface in its pixels, or zero without one. The backend's own surface takes the
// size of the activity's native window, which is the window's.
PrVec2 nativeExtent(const AndroidApp* app) {
    if (app->native == nullptr)
        return PrVec2{0, 0};
    bool presents = app->hdr.window != nullptr && app->activity->window != nullptr;
    ANativeWindow* sized = presents ? app->activity->window : app->native;
    return PrVec2{float(ANativeWindow_getWidth(sized)), float(ANativeWindow_getHeight(sized))};
}

PrAppDisplayInfo screenInfo(const AndroidApp* app) {
    PrAppDisplayInfo info{};
    info.id = kAndroidScreen;
    info.name = "Screen";
    info.display = prAppDisplayDefault();
    info.display.pixelRatio = app->config.pixelRatio;
    androidHdrColor(app->hdr, info.display.color);
    PrVec2 extent = app->config.screen;
    if (extent.x <= 0 || extent.y <= 0) {
        PrVec2 pixels = nativeExtent(app);
        extent = PrVec2{pixels.x / app->config.pixelRatio, pixels.y / app->config.pixelRatio};
    }
    info.extent = extent;
    info.workArea = PrRect{0, 0, extent.x, extent.y};
    info.refreshRate = app->refreshRate;
    info.orientation = app->config.orientation;
    info.main = true;
    return info;
}

// ---------------------------------------------------------------------------------------------------------------------
// Delivery

void endCallback(AndroidApp* app);
void command(AndroidApp* app, AndroidCommand command);
void syncSurface(AndroidApp* app);

// Returns the frame as the window is now. The safe area and the keyboard are the insets that the activity reported
// (androidFrameInsets), and until it reports any, the safe area is the content rect that the glue reports, which the
// system's bars leave. The hardware keyboard is the one the activity last reported (prAppAndroidSetHardwareKeyboard).
PrAppFrame frameNow(AndroidWindow* window) {
    AndroidApp* app = window->app;
    float ratio = app->config.pixelRatio;
    PrVec2 pixels = nativeExtent(app);
    PrClockTime time = now();
    PrAppFrame frame{};
    frame.time = time;
    frame.delta = !prClockTimeIsNone(window->lastFrame) ? time - window->lastFrame : 0;
    frame.extent = PrVec2{pixels.x / ratio, pixels.y / ratio};
    frame.display = prAppDisplayDefault();
    frame.display.pixelRatio = ratio;
    androidHdrColor(app->hdr, frame.display.color);
    frame.preferences = prAppUserPreferencesDefault();
    frame.preferences.colorScheme = app->config.dark ? PrAppColorScheme_Dark : PrAppColorScheme_Light;
    frame.hardwareKeyboard = app->hardwareKeyboard;
    if (app->hasInsets) {
        AndroidFrameInsets insets = androidFrameInsets(app->insets, pixels, ratio);
        frame.safeArea = insets.safeArea;
        frame.keyboard = insets.keyboard;
        return frame;
    }
    pthread_mutex_lock(&app->activity->mutex);
    ARect content = app->activity->contentRect;
    pthread_mutex_unlock(&app->activity->mutex);
    if (content.right > content.left && content.bottom > content.top && pixels.x > 0) {
        frame.safeArea = PrAppInsets{
            .top = float(content.top) / ratio,
            .right = (pixels.x > float(content.right) ? pixels.x - float(content.right) : 0) / ratio,
            .bottom = (pixels.y > float(content.bottom) ? pixels.y - float(content.bottom) : 0) / ratio,
            .left = float(content.left) / ratio,
        };
    }
    return frame;
}

PrAppFrame frameState(PrAppWindow* window) {
    return frameNow(windowOf(window));
}

// Calls the program with an event, as no other callback runs. A window that the program destroyed during the call is
// freed.
void callEvent(AndroidApp* app, AndroidWindow* PR_NULLABLE window, const PrAppEvent& event) {
    app->inCallback = true;
    if (window == nullptr)
        app->handler.event(app->handler.context, app, &event);
    else if (!appWindowDeliverEvent(window->delivery, window, &event, frameState))
        window->destroyFn(window);
    app->inCallback = false;
}

void callAnswer(AndroidApp* app, AppAnswer& answer) {
    app->inCallback = true;
    appAnswerCall(answer, app->requests, app->sources);
    app->inCallback = false;
}

// Delivers an event to `window`, or to the application if it is null, now if no callback runs, and otherwise after the
// callback.
void deliver(AndroidApp* app, AndroidWindow* PR_NULLABLE window, const PrAppEvent& event) {
    bool running = app->lifecycle.running;
    if (running && app->inCallback) {
        appEventQueueHold(app->held, window, event);
        return;
    }
    if (running)
        callEvent(app, window, event);
    appDataSourceRelease(app->sources, prAppEventSource(&event));
    if (running)
        endCallback(app);
}

void deliverKind(AndroidApp* app, PrAppEventKind kind) {
    PrAppEvent event{};
    event.kind = kind;
    event.time = now();
    deliver(app, nullptr, event);
}

// Delivers an event to the window while it has a surface. The window has no input without one, and opens only with it.
void deliverToWindow(AndroidApp* app, const PrAppEvent& event) {
    if (app->window != nullptr && app->lifecycle.surface)
        deliver(app, app->window, event);
}

void endCallback(AndroidApp* app) {
    app->inCallback = false;
    uint32_t at = 0;
    PrAppWindow* window = nullptr;
    PrAppEvent event{};
    AppAnswer* answer = nullptr;
    while (app->lifecycle.running && appEventQueueNext(app->held, &at, &window, &event, &answer)) {
        if (answer != nullptr)
            callAnswer(app, *answer);
        else
            callEvent(app, static_cast<AndroidWindow*>(window), event);
    }
    appEventQueueClear(app->held, &app->sources);
}

void answerDeliver(AndroidApp* app, AppAnswer* answer) {
    if (!app->lifecycle.running) {
        appAnswerDestroy(answer, &app->sources);
        return;
    }
    if (app->inCallback) {
        appEventQueueHoldAnswer(app->held, answer);
        return;
    }
    callAnswer(app, *answer);
    appAnswerDestroy(answer, &app->sources);
    endCallback(app);
}

// Hands an answer to the loop, which delivers it soon. Any thread may call it.
void answerSoon(AndroidApp* app, AppAnswer* answer) {
    prMutexLock(&app->soonLock);
    app->soon.push(answer);
    prMutexUnlock(&app->soonLock);
    ALooper_wake(app->activity->looper);
}

// ---------------------------------------------------------------------------------------------------------------------
// Frames and the surface

void vsync(int64_t, void*) {
    if (runningApp != nullptr)
        runningApp->vsync = true;
}

// Tells the input method of the window's text input, as its latest output gives it.
void textInputChanged(AndroidWindow* window, bool editing, PrAppTextInputKind kind, PrRect caret) {
    bool same =
        editing == window->editing && (!editing || (kind == window->textInputKind && caret == window->textInput));
    if (same)
        return;
    window->editing = editing;
    window->textInputKind = kind;
    window->textInput = caret;
    AndroidApp* app = window->app;
    if (app->textInputFn != nullptr)
        app->textInputFn(app->textInputContext, editing, kind, caret);
}

void applyOutput(AndroidWindow* window, const PrAppOutput& output) {
    if (output.wantsFrame)
        command(window->app, AndroidCommand_RequestFrame);
    window->frameAt = output.frameTime;
    bool editing = output.hasTextInput && (output.textInputWindow == nullptr || output.textInputWindow == window);
    textInputChanged(window, editing, output.textInputKind, output.textInput);
}

// Runs the window's frame, which the lifecycle allows only while the window has a surface.
void runFrame(AndroidApp* app) {
    AndroidWindow* window = app->window;
    if (window == nullptr || app->inCallback)
        return;
    // The backend's surface follows the window's size as a new surface. The frame's image is said to be drawn for the
    // headroom that the frame reports.
    if (androidHdrResized(app->hdr, app->activity->window)) {
        androidHdrClose(app->hdr);
        app->native = nullptr;
        syncSurface(app);
    }
    PrAppFrame frame = frameNow(window);
    androidHdrDrawing(app->hdr, frame.display.color.headroom);
    window->lastFrame = frame.time;
    PrAppOutput output{};
    app->inCallback = true;
    bool open = appWindowDeliverFrame(window->delivery, window, &frame, &output);
    app->inCallback = false;
    if (open)
        applyOutput(window, output);
    else
        window->destroyFn(window);
    // After the next frame is asked for: work before that could end past the next refresh, and the frame would miss it.
    androidHdrPresent(app->hdr);
    androidHdrUpdate(app->hdr, now());
    endCallback(app);
}

// Holds the window's surface while the lifecycle hands it out, and lets it go once it does not: the backend's own
// surface over the activity's native window, which shows HDR, or the native window itself.
void syncSurface(AndroidApp* app) {
    if (app->lifecycle.surface && app->native == nullptr && app->activity->window != nullptr) {
        app->native = androidHdrOpen(app->hdr, app->activity->window);
        if (app->native == nullptr) {
            app->native = app->activity->window;
            ANativeWindow_acquire(app->native);
        }
    } else if (!app->lifecycle.surface && app->native != nullptr) {
        if (app->native == app->hdr.window)
            androidHdrClose(app->hdr);
        else
            ANativeWindow_release(app->native);
        app->native = nullptr;
    }
}

// Applies a command to the lifecycle, and does what it says. The window's CloseRequested comes as the activity ends,
// before the run does, if the window opened.
// The lifecycle clears the surface flag before syncSurface releases the native window.
// One frame in that gap is the host's chance to destroy its swap chain while the window is still acquired.
// prAppWindowSurface is already empty, so the host forgets the address and the next window is new.
void endSurfaceWhileHeld(AndroidApp* app) {
    AndroidWindow* window = app->window;
    if (window == nullptr || app->inCallback || app->native == nullptr || !window->delivery.opened)
        return;
    PrAppFrame frame = frameNow(window);
    window->lastFrame = frame.time;
    PrAppOutput output{};
    app->inCallback = true;
    bool open = appWindowDeliverFrame(window->delivery, window, &frame, &output);
    app->inCallback = false;
    if (!open)
        window->destroyFn(window);
}

void command(AndroidApp* app, AndroidCommand which) {
    const bool heldSurface = app->lifecycle.surface && app->native != nullptr;
    AndroidLifecycleEffects effects = androidLifecycleApply(app->lifecycle, which);
    if (heldSurface && !app->lifecycle.surface)
        endSurfaceWhileHeld(app);
    syncSurface(app);
    if (effects.scheduleFrame && app->choreographer != nullptr)
        AChoreographer_postFrameCallback64(app->choreographer, vsync, nullptr);
    if (effects.lifecycleChanged)
        deliverKind(app, PrAppEventKind_LifecycleChanged);
    if (effects.runFrame)
        runFrame(app);
    if (effects.closeRequested && app->window != nullptr && app->window->delivery.opened && !app->inCallback) {
        PrAppEvent event{};
        event.kind = PrAppEventKind_CloseRequested;
        event.time = now();
        callEvent(app, app->window, event);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The glue's commands and input

void refreshRateChanged(int64_t period, void* context) {
    AndroidApp* app = static_cast<AndroidApp*>(context);
    float rate = period > 0 ? float(1e9 / double(period)) : kAndroidDefaultRefreshRate;
    if (rate == app->refreshRate)
        return;
    app->refreshRate = rate;
    deliverKind(app, PrAppEventKind_DisplaysChanged);
}

// Reads the configuration that the glue updated, and reports what changed.
void configChanged(AndroidApp* app) {
    AndroidConfig old = app->config;
    app->config = configOf(app->activity->config);
    app->pointers.pixelRatio = app->config.pixelRatio;
    const AndroidConfig& config = app->config;
    bool display = config.pixelRatio != old.pixelRatio || config.screen.x != old.screen.x ||
        config.screen.y != old.screen.y || config.orientation != old.orientation;
    bool locale = config.language[0] != old.language[0] || config.language[1] != old.language[1] ||
        config.country[0] != old.country[0] || config.country[1] != old.country[1];
    if (display)
        deliverKind(app, PrAppEventKind_DisplaysChanged);
    if (locale)
        deliverKind(app, PrAppEventKind_LocaleChanged);
    // The frame reports the preferences, such as the dark mode.
    command(app, AndroidCommand_RequestFrame);
}

void onCommand(android_app*, int32_t cmd) {
    AndroidApp* app = runningApp;
    if (app == nullptr)
        return;
    switch (cmd) {
        case APP_CMD_START: command(app, AndroidCommand_Start); break;
        case APP_CMD_RESUME: command(app, AndroidCommand_Resume); break;
        case APP_CMD_PAUSE: command(app, AndroidCommand_Pause); break;
        case APP_CMD_STOP: command(app, AndroidCommand_Stop); break;
        case APP_CMD_DESTROY: command(app, AndroidCommand_Destroy); break;
        case APP_CMD_INIT_WINDOW: command(app, AndroidCommand_InitWindow); break;
        case APP_CMD_TERM_WINDOW: command(app, AndroidCommand_TermWindow); break;
        case APP_CMD_GAINED_FOCUS: command(app, AndroidCommand_GainedFocus); break;
        case APP_CMD_LOST_FOCUS: command(app, AndroidCommand_LostFocus); break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_WINDOW_REDRAW_NEEDED:
        case APP_CMD_CONTENT_RECT_CHANGED: command(app, AndroidCommand_RequestFrame); break;
        case APP_CMD_CONFIG_CHANGED: configChanged(app); break;
        case APP_CMD_LOW_MEMORY: deliverKind(app, PrAppEventKind_LowMemory); break;
        default: break;
    }
}

// Delivers a key that the table knows, and claims it, so that the system does not act on it too. The back key is the
// program's. A lock key sends KeyDown as it turns on and KeyUp as it turns off.
int32_t key(AndroidApp* app, const AInputEvent* input) {
    AndroidKey known{};
    if (!androidKeyOf(AKeyEvent_getKeyCode(input), &known))
        return 0;
    int32_t action = AKeyEvent_getAction(input);
    if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP)
        return 0;
    bool down = action == AKEY_EVENT_ACTION_DOWN;
    int32_t meta = AKeyEvent_getMetaState(input);
    PrAppEvent event{};
    event.kind = down ? PrAppEventKind_KeyDown : PrAppEventKind_KeyUp;
    event.time = now();
    event.modifiers = androidModifiersOf(meta);
    event.keyboard.key = known.key;
    event.keyboard.code = known.code;
    event.keyboard.repeat = down && AKeyEvent_getRepeatCount(input) > 0;
    if (known.code == PrAppKeyCode_CapsLock) {
        if (!down || event.keyboard.repeat)
            return 1;
        app->capsLock = !app->capsLock;
        event.kind = app->capsLock ? PrAppEventKind_KeyDown : PrAppEventKind_KeyUp;
    } else {
        app->capsLock = (meta & AMETA_CAPS_LOCK_ON) != 0;
    }
    deliverToWindow(app, event);
    return 1;
}

// Delivers the pointer and scroll events of a motion event.
int32_t motion(AndroidApp* app, const AInputEvent* input) {
    AndroidMotion read{};
    read.action = AMotionEvent_getAction(input);
    read.actionButton = AMotionEvent_getActionButton(input);
    read.buttons = AMotionEvent_getButtonState(input);
    read.time = now();
    read.modifiers = androidModifiersOf(AMotionEvent_getMetaState(input));
    size_t count = AMotionEvent_getPointerCount(input);
    read.count = uint32_t(count < kAndroidMotionPointers ? count : kAndroidMotionPointers);
    for (uint32_t i = 0; i < read.count; ++i) {
        AndroidMotionPointer& pointer = read.pointers[i];
        pointer.id = AMotionEvent_getPointerId(input, i);
        pointer.tool = AMotionEvent_getToolType(input, i);
        pointer.position = PrVec2{AMotionEvent_getX(input, i), AMotionEvent_getY(input, i)};
        pointer.pressure = AMotionEvent_getPressure(input, i);
        pointer.touchMajor = AMotionEvent_getTouchMajor(input, i);
        pointer.touchMinor = AMotionEvent_getTouchMinor(input, i);
        pointer.tilt = AMotionEvent_getAxisValue(input, AMOTION_EVENT_AXIS_TILT, i);
        pointer.orientation = AMotionEvent_getOrientation(input, i);
    }
    read.scroll = PrVec2{
        AMotionEvent_getAxisValue(input, AMOTION_EVENT_AXIS_HSCROLL, 0),
        AMotionEvent_getAxisValue(input, AMOTION_EVENT_AXIS_VSCROLL, 0),
    };
    PrAppEvent events[kAndroidMotionEvents];
    uint32_t made = androidMotionEvents(app->pointers, read, events);
    for (uint32_t i = 0; i < made; ++i)
        deliverToWindow(app, events[i]);
    return 1;
}

int32_t onInput(android_app*, AInputEvent* input) {
    AndroidApp* app = runningApp;
    if (app == nullptr || !app->lifecycle.surface)
        return 0;
    switch (AInputEvent_getType(input)) {
        case AINPUT_EVENT_TYPE_KEY: return key(app, input);
        case AINPUT_EVENT_TYPE_MOTION: return motion(app, input);
        default: return 0;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The loop

// Returns the wait of the loop, in milliseconds: until the next timer, or the frame that the output asked a time for,
// or -1 for none.
int waitOf(AndroidApp* app) {
    PrClockTime until = app->window != nullptr ? app->window->frameAt : prClockTimeNone();
    for (uint32_t i = 0; i < app->timers.count; ++i)
        until = prClockTimeEarliest(until, app->timers.data[i].due);
    if (prClockTimeIsNone(until))
        return -1;
    double milliseconds = until - now();
    // The wait rounds up, so that what it waits for has come when it returns.
    return milliseconds <= 0 ? 0 : milliseconds > 1e9 ? 1000000000 : int(milliseconds) + 1;
}

// Delivers the timers that are due. A timer that repeats is due again an interval later. The program may set or cancel
// timers during each event, so the timers that are due are taken first, and each fires if it is still due.
void serviceTimers(AndroidApp* app) {
    PrClockTime time = now();
    RawArray<uint64_t> due;
    for (uint32_t i = 0; i < app->timers.count; ++i) {
        if (app->timers.data[i].due <= time)
            due.push(app->timers.data[i].tag);
    }
    for (uint32_t i = 0; i < due.count && app->lifecycle.running; ++i) {
        for (uint32_t j = 0; j < app->timers.count; ++j) {
            AndroidTimer& timer = app->timers.data[j];
            if (timer.tag != due.data[i] || timer.due > time)
                continue;
            uint64_t tag = timer.tag;
            if (timer.interval == 0)
                app->timers.erase(j);
            else
                timer.due = time + timer.interval;
            PrAppEvent event{};
            event.kind = PrAppEventKind_Timer;
            event.time = time;
            event.tag = tag;
            deliver(app, nullptr, event);
            break;
        }
    }
    due.reset();
}

// Takes the insets and the hardware keyboard that the activity handed over, where they came, and requests a frame if
// either changed. The window's frame reports them, and a request without a window waits for one.
void systemUiChanged(AndroidApp* app, bool insetsHanded, const AndroidInsets& insets, bool hardwareKeyboardHanded,
        bool hardwareKeyboard) {
    bool changed = false;
    if (insetsHanded && (!app->hasInsets || !(insets == app->insets))) {
        app->insets = insets;
        app->hasInsets = true;
        changed = true;
    }
    if (hardwareKeyboardHanded && hardwareKeyboard != app->hardwareKeyboard) {
        app->hardwareKeyboard = hardwareKeyboard;
        changed = true;
    }
    if (changed && app->lifecycle.running)
        command(app, AndroidCommand_RequestFrame);
}

// Delivers what came since the last pass: the frame of a refresh, the answers, the input method's text, the insets and
// the hardware keyboard that other threads handed over, the wake, the timers, and the frame that the output asked a
// time for.
void service(AndroidApp* app) {
    if (app->vsync) {
        app->vsync = false;
        command(app, AndroidCommand_Vsync);
    }
    prMutexLock(&app->soonLock);
    RawArray<AppAnswer*> answers = app->soon;
    app->soon = RawArray<AppAnswer*>{};
    RawArray<AndroidText> texts = app->texts;
    app->texts = RawArray<AndroidText>{};
    bool insetsHanded = app->insetsHanded;
    AndroidInsets insets = app->handedInsets;
    bool hardwareKeyboardHanded = app->hardwareKeyboardHanded;
    bool hardwareKeyboard = app->handedHardwareKeyboard;
    app->insetsHanded = false;
    app->hardwareKeyboardHanded = false;
    prMutexUnlock(&app->soonLock);
    systemUiChanged(app, insetsHanded, insets, hardwareKeyboardHanded, hardwareKeyboard);
    for (uint32_t i = 0; i < answers.count; ++i)
        answerDeliver(app, answers.data[i]);
    answers.reset();
    for (uint32_t i = 0; i < texts.count; ++i) {
        PrAppEvent event{};
        event.kind = texts.data[i].kind;
        event.time = now();
        event.input.text = prRawStringView(&texts.data[i].text);
        event.input.selection = texts.data[i].selection;
        deliverToWindow(app, event);
        prRawStringReset(&texts.data[i].text);
    }
    texts.reset();
    if (app->lifecycle.running && app->wakePending.exchange(false))
        deliverKind(app, PrAppEventKind_Wake);
    if (app->lifecycle.running)
        serviceTimers(app);
    androidHdrPresent(app->hdr);
    AndroidWindow* window = app->window;
    if (window != nullptr && !prClockTimeIsNone(window->frameAt) && window->frameAt <= now()) {
        window->frameAt = prClockTimeNone();
        command(app, AndroidCommand_RequestFrame);
    }
}

// Waits on the looper once, and runs what the glue's source that woke it has, its command or its input.
void poll(android_app* activity, int wait) {
    int events = 0;
    android_poll_source* source = nullptr;
    int ident = ALooper_pollOnce(wait, nullptr, &events, reinterpret_cast<void**>(&source));
    if (ident >= 0 && source != nullptr)
        source->process(activity, source);
}

// Frees what waits for the loop, as the run ends or the application goes.
void discardSoon(AndroidApp* app) {
    prMutexLock(&app->soonLock);
    for (uint32_t i = 0; i < app->soon.count; ++i)
        appAnswerDestroy(app->soon.data[i], &app->sources);
    app->soon.count = 0;
    for (uint32_t i = 0; i < app->texts.count; ++i)
        prRawStringReset(&app->texts.data[i].text);
    app->texts.count = 0;
    prMutexUnlock(&app->soonLock);
}

// ---------------------------------------------------------------------------------------------------------------------
// The application's functions

void stop(PrApp* base);

void run(PrApp* base, PrAppHandler handler) {
    AndroidApp* app = appOf(base);
    android_app* activity = app->activity;
    app->handler = handler;
    app->lifecycle = androidLifecycleStart();
    app->config = configOf(activity->config);
    app->pointers = androidPointersStart(app->config.pixelRatio);
    app->wakePending.store(false);
    runningApp = app;
    activity->onAppCmd = onCommand;
    activity->onInputEvent = onInput;
    app->choreographer = AChoreographer_getInstance();
    if (app->choreographer != nullptr)
        AChoreographer_registerRefreshRateCallback(app->choreographer, refreshRateChanged, app);
    androidHdrStart(app->hdr, activity->activity);
    app->inCallback = true;
    if (!handler.start(handler.context, app))
        stop(app);
    endCallback(app);
    while (app->lifecycle.running) {
        poll(activity, waitOf(app));
        service(app);
    }
    app->inCallback = true;
    handler.shutdown(handler.context, app);
    endCallback(app);
    // The window that the program left open closes with the run.
    if (app->window != nullptr)
        prAppWindowDestroy(app->window);
    app->timers.reset();
    discardSoon(app);
    syncSurface(app);
    androidHdrEnd(app->hdr);
    if (app->choreographer != nullptr)
        AChoreographer_unregisterRefreshRateCallback(app->choreographer, refreshRateChanged, app);
    app->choreographer = nullptr;
    runningApp = nullptr;
    // The activity ends with the run: a run that the program stopped finishes it, and the glue's commands run until it
    // is destroyed, so that android_main returns as the glue expects.
    if (activity->destroyRequested == 0)
        ANativeActivity_finish(activity->activity);
    while (activity->destroyRequested == 0)
        poll(activity, -1);
    activity->onAppCmd = nullptr;
    activity->onInputEvent = nullptr;
}

void stop(PrApp* base) {
    AndroidApp* app = appOf(base);
    if (!app->lifecycle.running)
        return;
    command(app, AndroidCommand_RunStop);
    ALooper_wake(app->activity->looper);
}

void destroy(PrApp* base) {
    AndroidApp* app = appOf(base);
    discardSoon(app);
    appDataRequestsReset(app->requests);
    appEventQueueReset(app->held, &app->sources);
    appDataSourcesReset(app->sources);
    prMutexReset(&app->soonLock);
    app->soon.reset();
    app->texts.reset();
    app->timers.reset();
    prMemoryFree(app);
}

void wake(PrApp* base) {
    AndroidApp* app = appOf(base);
    if (app->wakePending.exchange(true))
        return;
    ALooper_wake(app->activity->looper);
}

void cancel(PrApp* base, void* PR_NULLABLE context) {
    appDataRequestsCancel(appOf(base)->requests, context);
}

PrAppWindowModel windowModel(const PrApp*) {
    return PrAppWindowModel_Single;
}

PrAppLifecycle lifecycle(const PrApp* base) {
    return appOf(base)->lifecycle.reported;
}

void timerCancel(PrApp* base, uint64_t tag) {
    AndroidApp* app = appOf(base);
    for (uint32_t i = 0; i < app->timers.count; ++i) {
        if (app->timers.data[i].tag == tag) {
            app->timers.erase(i);
            return;
        }
    }
}

void timerSet(PrApp* base, uint64_t tag, double delay, double interval) {
    AndroidApp* app = appOf(base);
    if (!app->lifecycle.running)
        return;
    timerCancel(base, tag);
    PrClockTime due = now() + (delay > 0 ? delay : 0);
    app->timers.push(AndroidTimer{.tag = tag, .due = due, .interval = interval > 0 ? interval : 0});
}

uint32_t displays(const PrApp* base, PrAppDisplayInfo* PR_NULLABLE out, uint32_t capacity) {
    if (capacity != 0)
        out[0] = screenInfo(appOf(base));
    return 1;
}

bool displayInfo(const PrApp* base, PrAppDisplayId id, PrAppDisplayInfo* out) {
    if (id != kAndroidScreen)
        return false;
    *out = screenInfo(appOf(base));
    return true;
}

PrStatus openUrl(PrApp*, PrStringView) {
    return PrStatus_NotSupported;
}

// The data functions. The backend reaches neither the clipboard nor files yet, so each read and write answers
// NotSupported.
void dataRetain(PrApp* base, PrAppDataSource source) {
    appDataSourceRetain(appOf(base)->sources, source);
}

void dataRelease(PrApp* base, PrAppDataSource source) {
    appDataSourceRelease(appOf(base)->sources, source);
}

void dataRead(PrApp* base, const PrAppDataRead* read) {
    AndroidApp* app = appOf(base);
    uint32_t id = appDataRequestsAdd(app->requests, read->source, read->kind, read->done, read->context, read->type);
    AppAnswerKind kind = read->kind == PrAppDataReadKind_File ? AppAnswerKind_Bytes : AppAnswerKind_Store;
    answerSoon(app, appAnswerCreate(kind, id, PrStatus_NotSupported));
}

PrStatus dataWrite(PrApp*, PrAppDataSource, const PrAppDataContent*) {
    return PrStatus_NotSupported;
}

void dataWriteFile(PrApp* base, PrAppDataSource source, uint32_t, uint64_t, PrByteView, PrAppDataStatusFn done,
        void* PR_NULLABLE context) {
    AndroidApp* app = appOf(base);
    uint32_t id = appDataRequestsAdd(app->requests, source, AppDataAnswer_Status, (void (*)(void))done, context);
    answerSoon(app, appAnswerCreate(AppAnswerKind_Status, id, PrStatus_NotSupported));
}

void fileDialog(PrApp* base, const PrAppFileDialogDesc*, PrAppFileDialogFn done, void* PR_NULLABLE context) {
    AndroidApp* app = appOf(base);
    uint32_t id = appDataRequestsAdd(app->requests, kPrAppDataSourceNone, AppDataAnswer_Source, (void (*)(void))done, context);
    answerSoon(app, appAnswerCreate(AppAnswerKind_Source, id, PrStatus_NotSupported));
}

// ---------------------------------------------------------------------------------------------------------------------
// The window's functions

void windowDestroy(PrAppWindow* base) {
    AndroidWindow* window = windowOf(base);
    if (appWindowDeliveryDeferDestroy(window->delivery))
        return;
    AndroidApp* app = window->app;
    textInputChanged(window, false, PrAppTextInputKind_Text, PrRect{});
    if (app->window == window)
        app->window = nullptr;
    appEventQueueForget(app->held, window);
    prRawStringReset(&window->title);
    prMemoryFree(window);
}

PrApp* windowApp(const PrAppWindow* base) {
    return windowOf(base)->app;
}

void requestFrame(PrAppWindow* base) {
    command(windowOf(base)->app, AndroidCommand_RequestFrame);
}

// The activity's title is the application's label, so the window keeps its title for itself.
void setTitle(PrAppWindow* base, PrStringView title) {
    AndroidWindow* window = windowOf(base);
    prRawStringReset(&window->title);
    window->title = prRawStringCopy(title);
}

PrStringView title(const PrAppWindow* base) {
    return prRawStringView(&windowOf(base)->title);
}

bool isActive(const PrAppWindow* base) {
    return windowOf(base)->app->lifecycle.reported == PrAppLifecycle_Active;
}

bool isOccluded(const PrAppWindow* base) {
    const AndroidLifecycle& state = windowOf(base)->app->lifecycle;
    return !state.surface || state.reported == PrAppLifecycle_Background;
}

// The window starts no drags, so a drag ends at once, after the callback that asked for it.
void dragStart(PrAppWindow* base, const PrAppDragDesc*) {
    AndroidWindow* window = windowOf(base);
    PrAppEvent event{};
    event.kind = PrAppEventKind_DragEnd;
    event.time = now();
    event.drag.operation = PrAppDragOperation_None;
    deliver(window->app, window, event);
}

void share(PrAppWindow* base, const PrAppDataContent*, PrRect, PrAppShareFn done, void* PR_NULLABLE context) {
    AndroidApp* app = windowOf(base)->app;
    uint32_t id = appDataRequestsAdd(app->requests, kPrAppDataSourceNone, AppDataAnswer_Status, (void (*)(void))done, context);
    answerSoon(app, appAnswerCreate(AppAnswerKind_Status, id, PrStatus_NotSupported));
}

PrSurface surface(const PrAppWindow* base) {
    const AndroidApp* app = windowOf(base)->app;
    if (!app->lifecycle.surface || app->native == nullptr)
        return PrSurface{};
    return PrSurface{.kind = PrSurfaceKind_AndroidWindow, .handle = app->native};
}

PrStatus windowCreate(PrApp* base, const PrAppWindowDesc* desc, PrAppWindow* PR_NULLABLE* PR_NONNULL out) {
    AndroidApp* app = appOf(base);
    if (!app->lifecycle.running)
        return PrStatus_InvalidState;
    if (app->window != nullptr || desc->role != PrAppWindowRole_Normal)
        return PrStatus_NotSupported;
    AndroidWindow* window = allocZeroed<AndroidWindow>();
    window->destroyFn = windowDestroy;
    window->appFn = windowApp;
    window->requestFrameFn = requestFrame;
    window->setTitleFn = setTitle;
    window->titleFn = title;
    window->isActiveFn = isActive;
    window->isOccludedFn = isOccluded;
    window->dragStartFn = dragStart;
    window->shareFn = share;
    window->surfaceFn = surface;
    window->app = app;
    window->delivery.handler = desc->handler;
    window->title = prRawStringCopy(desc->title);
    app->window = window;
    command(app, AndroidCommand_RequestFrame);
    *out = window;
    return PrStatus_Ok;
}

} // namespace

} // namespace pr_impl

using namespace pr_impl;

void prAppAndroidSetActivity(struct android_app* PR_NULLABLE activity) {
    handedActivity = activity;
}

struct android_app* PR_NULLABLE prAppAndroidActivity(void) {
    return handedActivity;
}

PrApp* PR_NULLABLE prAppAndroidCreate(const PrAppOptions*) {
    if (handedActivity == nullptr) {
        __android_log_print(ANDROID_LOG_ERROR, "prax",
            "prAppAndroidCreate: no activity; android_main calls prAppAndroidSetActivity first");
        return nullptr;
    }
    AndroidApp* app = allocZeroed<AndroidApp>();
    app->destroyFn = destroy;
    app->runFn = run;
    app->stopFn = stop;
    app->wakeFn = wake;
    app->cancelFn = cancel;
    app->windowModelFn = windowModel;
    app->lifecycleFn = lifecycle;
    app->timerSetFn = timerSet;
    app->eventClock = PrClock{
        .destroyFn = [](PrClock*) { PR_FATAL("an application frees its own clock"); },
        .nowFn = [](const PrClock*) { return now(); },
        .systemNowFn = [](const PrClock*) { return systemNow(); },
    };
    app->clock = &app->eventClock;
    app->timerCancelFn = timerCancel;
    app->displaysFn = displays;
    app->displayInfoFn = displayInfo;
    app->dataRetainFn = dataRetain;
    app->dataReleaseFn = dataRelease;
    app->dataReadFn = dataRead;
    app->dataWriteFn = dataWrite;
    app->dataWriteFileFn = dataWriteFile;
    app->fileDialogFn = fileDialog;
    app->openUrlFn = openUrl;
    app->windowCreateFn = windowCreate;
    app->activity = handedActivity;
    app->lifecycle.reported = PrAppLifecycle_Background;
    app->refreshRate = kAndroidDefaultRefreshRate;
    appDataSourcesInit(app->sources);
    appDataRequestsInit(app->requests, app->sources);
    prMutexInit(&app->soonLock);
    return app;
}

void prAppAndroidSetTextInputFn(PrApp* app, PrAppAndroidTextInputFn PR_NULLABLE fn, void* PR_NULLABLE context) {
    AndroidApp* android = appOf(app);
    android->textInputFn = fn;
    android->textInputContext = context;
}

void prAppAndroidTextInput(PrApp* app, PrAppEventKind kind, PrStringView text, PrAppTextRange selection) {
    if (kind != PrAppEventKind_Text && kind != PrAppEventKind_CompositionUpdate &&
            kind != PrAppEventKind_CompositionEnd)
        return;
    AndroidApp* android = appOf(app);
    prMutexLock(&android->soonLock);
    android->texts.push(AndroidText{.kind = kind, .text = prRawStringCopy(text), .selection = selection});
    prMutexUnlock(&android->soonLock);
    ALooper_wake(android->activity->looper);
}

void prAppAndroidSetInsets(PrApp* app, int32_t left, int32_t top, int32_t right, int32_t bottom, int32_t ime) {
    AndroidApp* android = appOf(app);
    prMutexLock(&android->soonLock);
    android->handedInsets = AndroidInsets{.left = left, .top = top, .right = right, .bottom = bottom, .ime = ime};
    android->insetsHanded = true;
    prMutexUnlock(&android->soonLock);
    ALooper_wake(android->activity->looper);
}

void prAppAndroidSetHeadroom(PrApp* app, float headroom) {
    appOf(app)->hdr.limit = headroom;
}

bool prAppAndroidSetFrameRate(PrApp* app, float rate) {
    AndroidApp* android = appOf(app);
    if (android->native == nullptr)
        return false;
    if (android->native == android->hdr.window) {
        androidHdrFrameRate(android->hdr, rate);
        return true;
    }
    return ANativeWindow_setFrameRateWithChangeStrategy(android->native, rate,
        ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT, ANATIVEWINDOW_CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS) == 0;
}

void prAppAndroidSetHardwareKeyboard(PrApp* app, bool attached) {
    AndroidApp* android = appOf(app);
    prMutexLock(&android->soonLock);
    android->handedHardwareKeyboard = attached;
    android->hardwareKeyboardHanded = true;
    prMutexUnlock(&android->soonLock);
    ALooper_wake(android->activity->looper);
}

bool prAppAndroidHardwareKeyboard(const PrApp* app) {
    return appOf(app)->hardwareKeyboard;
}
