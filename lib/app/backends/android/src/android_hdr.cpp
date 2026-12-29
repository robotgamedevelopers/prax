// The window's high dynamic range on Android (android_hdr.h).

#include "app/backends/android/src/android_hdr.h"

#include "pr/alloc.h"

#include <android/data_space.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/surface_control.h>
#include <dlfcn.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>
#include <pthread.h>
#include <unistd.h>

namespace pr_impl {

// The reader and the layer, which the transactions' callbacks reach after the surface closed: the last reference frees
// them. `shown` is the image on screen, which goes back to the reader once the next one replaces it.
struct AndroidHdrPresenter {
    pthread_mutex_t lock;
    int32_t references;
    AImageReader* reader;
    ASurfaceControl* layer;
    AImage* PR_NULLABLE shown;
    uint64_t sent;
    uint64_t done;
    uint64_t held;              // presents that found every image held, which hand on the frame at the next pass
};

namespace {

constexpr const char* kTag = "prax";

// The ratio that the layer asks for where the platform does not say the display's highest (Android 14 and 15). The
// system gives no more than the display has.
constexpr float kAndroidHdrDefaultHighest = 16.0f;

// The images that the reader lets the backend hold at once: the one on screen, which goes back only once the
// transaction after it is on screen and its callback has run, up to two in transactions, and the newest, which it hands
// on.
constexpr int32_t kAndroidHdrImages = 4;

// The calls that the backend finds at run time: extended range brightness and an image's data space, which came with
// API level 34, and the image reader's, from libmediandk, which a program then need not link.
struct AndroidHdrCalls {
    void (*extendedRange)(ASurfaceTransaction* transaction, ASurfaceControl* surfaceControl, float currentBufferRatio,
        float desiredRatio);
    media_status_t (*imageDataSpace)(const AImage* image, int32_t* dataSpace);
    media_status_t (*readerNew)(int32_t width, int32_t height, int32_t format, uint64_t usage, int32_t maxImages,
        AImageReader** reader);
    media_status_t (*readerWindow)(AImageReader* reader, ANativeWindow** window);
    void (*readerDelete)(AImageReader* reader);
    media_status_t (*readerAcquireLatest)(AImageReader* reader, AImage** image, int* acquireFenceFd);
    media_status_t (*imageBuffer)(const AImage* image, AHardwareBuffer** buffer);
    void (*imageDeleteAsync)(AImage* image, int releaseFenceFd);
    void (*imageDelete)(AImage* image);
};

AndroidHdrCalls calls{};

// Clears a pending Java exception, which it writes to the log. Returns true if there was one.
bool failed(JNIEnv* env, const char* what) {
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    __android_log_print(ANDROID_LOG_WARN, kTag, "HDR: %s failed", what);
    return true;
}

// Finds `calls`, and returns true if all are there.
template <typename Fn> bool find(void* PR_NULLABLE library, const char* name, Fn& fn) {
    fn = library != nullptr ? reinterpret_cast<Fn>(dlsym(library, name)) : nullptr;
    return fn != nullptr;
}

bool findCalls() {
    void* android = dlopen("libandroid.so", RTLD_NOW);
    void* media = dlopen("libmediandk.so", RTLD_NOW);
    bool all = find(android, "ASurfaceTransaction_setExtendedRangeBrightness", calls.extendedRange);
    all = find(media, "AImage_getDataSpace", calls.imageDataSpace) && all;
    all = find(media, "AImageReader_newWithUsage", calls.readerNew) && all;
    all = find(media, "AImageReader_getWindow", calls.readerWindow) && all;
    all = find(media, "AImageReader_delete", calls.readerDelete) && all;
    all = find(media, "AImageReader_acquireLatestImageAsync", calls.readerAcquireLatest) && all;
    all = find(media, "AImage_getHardwareBuffer", calls.imageBuffer) && all;
    all = find(media, "AImage_deleteAsync", calls.imageDeleteAsync) && all;
    all = find(media, "AImage_delete", calls.imageDelete) && all;
    return all;
}

// Reads the display's ratio now.
float readRatio(AndroidHdr& hdr) {
    float ratio = hdr.env->CallFloatMethod(hdr.display, hdr.getHdrSdrRatio);
    if (failed(hdr.env, "Display.getHdrSdrRatio"))
        return 1;
    return ratio > 1 ? ratio : 1;
}

// Returns the ratio that the layer asks for.
float askedFor(const AndroidHdr& hdr) {
    return hdr.limit >= 1 && hdr.limit < hdr.highest ? hdr.limit : hdr.highest;
}

void presenterRelease(AndroidHdrPresenter* presenter) {
    pthread_mutex_lock(&presenter->lock);
    bool last = --presenter->references == 0;
    pthread_mutex_unlock(&presenter->lock);
    if (!last)
        return;
    if (presenter->shown != nullptr)
        calls.imageDelete(presenter->shown);
    calls.readerDelete(presenter->reader);
    ASurfaceControl_release(presenter->layer);
    pthread_mutex_destroy(&presenter->lock);
    __android_log_print(ANDROID_LOG_INFO, kTag, "HDR: window content freed after %llu frames",
        static_cast<unsigned long long>(presenter->done));
    prMemoryFree(presenter);
}

// What a transaction that sets an image carries to its callback.
struct AndroidHdrSent {
    AndroidHdrPresenter* presenter;
    AImage* image;
};

// The transaction is on screen, so the image before it is free once the compositor's release fence signals. With back
// pressure, the compositor shows every image, in order, so the image before is the one on screen until now.
void presented(void* context, ASurfaceTransactionStats* stats) {
    AndroidHdrSent* sent = static_cast<AndroidHdrSent*>(context);
    AndroidHdrPresenter* presenter = sent->presenter;
    int fence = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, presenter->layer);
    pthread_mutex_lock(&presenter->lock);
    AImage* previous = presenter->shown;
    presenter->shown = sent->image;
    presenter->done++;
    pthread_mutex_unlock(&presenter->lock);
    if (previous != nullptr)
        calls.imageDeleteAsync(previous, fence);
    else if (fence >= 0)
        close(fence);
    prMemoryFree(sent);
    presenterRelease(presenter);
}

} // namespace

void androidHdrStart(AndroidHdr& hdr, ANativeActivity* activity) {
    float limit = hdr.limit;    // the program may ask before the run starts
    hdr = AndroidHdr{};
    hdr.limit = limit;
    hdr.ratio = 1;
    hdr.highest = 1;
    hdr.drawing = 1;
    hdr.vm = activity->vm;
    JNIEnv* env = nullptr;
    jint got = activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (got == JNI_EDETACHED) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
            env = nullptr;
        hdr.attached = env != nullptr;
    } else if (got != JNI_OK) {
        env = nullptr;
    }
    if (env == nullptr) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "HDR: no JNI environment on the application's thread; SDR");
        return;
    }
    hdr.env = env;
    bool found = findCalls();
    if (env->PushLocalFrame(8) != JNI_OK)
        return;
    do {
        jmethodID getDisplay = env->GetMethodID(env->GetObjectClass(activity->clazz), "getDisplay",
            "()Landroid/view/Display;");
        if (failed(env, "Activity.getDisplay lookup"))
            break;
        jobject display = env->CallObjectMethod(activity->clazz, getDisplay);
        if (failed(env, "Activity.getDisplay") || display == nullptr)
            break;
        jclass displayClass = env->GetObjectClass(display);
        jmethodID available = env->GetMethodID(displayClass, "isHdrSdrRatioAvailable", "()Z");
        jmethodID ratio = env->GetMethodID(displayClass, "getHdrSdrRatio", "()F");
        if (failed(env, "Display HDR/SDR ratio (API level 34)"))
            break;
        bool reports = env->CallBooleanMethod(display, available);
        if (failed(env, "Display.isHdrSdrRatioAvailable"))
            break;
        hdr.highest = kAndroidHdrDefaultHighest;
        jmethodID highest = env->GetMethodID(displayClass, "getHighestHdrSdrRatio", "()F");
        if (!failed(env, "Display.getHighestHdrSdrRatio lookup (API level 36)")) {
            float value = env->CallFloatMethod(display, highest);
            if (!failed(env, "Display.getHighestHdrSdrRatio"))
                hdr.highest = value;
        }
        hdr.display = env->NewGlobalRef(display);
        hdr.getHdrSdrRatio = ratio;
        hdr.available = reports && hdr.highest > 1 && found;
        hdr.ratio = readRatio(hdr);
        hdr.logged = hdr.ratio;
        __android_log_print(ANDROID_LOG_INFO, kTag,
            "HDR: display reports a ratio: %s, now %.2f, highest %.2f; extended range brightness and image reader: %s; %s",
            reports ? "yes" : "no", double(hdr.ratio), double(hdr.highest), found ? "yes" : "no",
            hdr.available ? "the window presents to a layer of its own" : "SDR");
    } while (false);
    env->PopLocalFrame(nullptr);
}

void androidHdrEnd(AndroidHdr& hdr) {
    androidHdrClose(hdr);
    if (hdr.env != nullptr && hdr.display != nullptr)
        hdr.env->DeleteGlobalRef(hdr.display);
    if (hdr.attached && hdr.vm != nullptr)
        hdr.vm->DetachCurrentThread();
    hdr = AndroidHdr{};
}

ANativeWindow* PR_NULLABLE androidHdrOpen(AndroidHdr& hdr, ANativeWindow* parent) {
    if (!hdr.available)
        return nullptr;
    if (hdr.window != nullptr)
        return hdr.window;
    int32_t width = ANativeWindow_getWidth(parent);
    int32_t height = ANativeWindow_getHeight(parent);
    if (width <= 0 || height <= 0)
        return nullptr;
    AImageReader* reader = nullptr;
    uint64_t usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
    media_status_t status = calls.readerNew(width, height, AIMAGE_FORMAT_PRIVATE, usage, kAndroidHdrImages, &reader);
    ANativeWindow* window = nullptr;
    if (status == AMEDIA_OK)
        status = calls.readerWindow(reader, &window);
    ASurfaceControl* layer = status == AMEDIA_OK ? ASurfaceControl_createFromWindow(parent, "prax HDR window") : nullptr;
    if (layer == nullptr) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "HDR: the window's own layer could not be made (%d); SDR",
            int(status));
        if (reader != nullptr)
            calls.readerDelete(reader);
        hdr.available = false;
        return nullptr;
    }
    AndroidHdrPresenter* presenter = allocZeroed<AndroidHdrPresenter>();
    pthread_mutex_init(&presenter->lock, nullptr);
    presenter->references = 1;
    presenter->reader = reader;
    presenter->layer = layer;
    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    ASurfaceTransaction_setVisibility(transaction, layer, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    ASurfaceTransaction_setBufferTransparency(transaction, layer, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
    ASurfaceTransaction_setEnableBackPressure(transaction, layer, true);
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
    hdr.presenter = presenter;
    hdr.window = window;
    hdr.width = width;
    hdr.height = height;
    hdr.readAt = prClockTimeNone();
    __android_log_print(ANDROID_LOG_INFO, kTag, "HDR: window content %dx%d presents to its own layer, asking for %.2f",
        width, height, double(askedFor(hdr)));
    return window;
}

void androidHdrClose(AndroidHdr& hdr) {
    AndroidHdrPresenter* presenter = hdr.presenter;
    if (presenter == nullptr)
        return;
    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    ASurfaceTransaction_reparent(transaction, presenter->layer, nullptr);
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
    __android_log_print(ANDROID_LOG_INFO, kTag, "HDR: window content closed after %llu frames sent, %llu waits for an image",
        static_cast<unsigned long long>(presenter->sent), static_cast<unsigned long long>(presenter->held));
    presenterRelease(presenter);
    hdr.presenter = nullptr;
    hdr.window = nullptr;
    hdr.width = 0;
    hdr.height = 0;
}

bool androidHdrResized(const AndroidHdr& hdr, ANativeWindow* PR_NULLABLE parent) {
    if (hdr.window == nullptr || parent == nullptr)
        return false;
    int32_t width = ANativeWindow_getWidth(parent);
    int32_t height = ANativeWindow_getHeight(parent);
    return width > 0 && height > 0 && (width != hdr.width || height != hdr.height);
}

void androidHdrUpdate(AndroidHdr& hdr, PrClockTime time) {
    if (hdr.window == nullptr || (!prClockTimeIsNone(hdr.readAt) && time - hdr.readAt < kAndroidHdrPollMilliseconds))
        return;
    hdr.readAt = time;
    float ratio = readRatio(hdr);
    if (ratio == hdr.ratio)
        return;
    hdr.ratio = ratio;
    // The ratio moves many times a second as the panel brightens or warms, so the log names only its larger moves.
    float moved = ratio > hdr.logged ? ratio - hdr.logged : hdr.logged - ratio;
    if (moved < 0.25f && (ratio > 1) == (hdr.logged > 1))
        return;
    __android_log_print(ANDROID_LOG_INFO, kTag, "HDR: display ratio %.2f -> %.2f", double(hdr.logged), double(ratio));
    hdr.logged = ratio;
}

void androidHdrDrawing(AndroidHdr& hdr, float headroom) {
    hdr.drawing = headroom > 1 ? headroom : 1;
}

void androidHdrPresent(AndroidHdr& hdr) {
    AndroidHdrPresenter* presenter = hdr.presenter;
    if (presenter == nullptr)
        return;
    AImage* image = nullptr;
    int fence = -1;
    media_status_t status = calls.readerAcquireLatest(presenter->reader, &image, &fence);
    if (status == AMEDIA_IMGREADER_MAX_IMAGES_ACQUIRED)
        presenter->held++;
    if (status != AMEDIA_OK || image == nullptr)
        return;
    AHardwareBuffer* buffer = nullptr;
    int32_t space = 0;
    if (calls.imageBuffer(image, &buffer) != AMEDIA_OK || buffer == nullptr) {
        calls.imageDeleteAsync(image, fence);
        return;
    }
    calls.imageDataSpace(image, &space);
    AndroidHdrSent* sent = allocZeroed<AndroidHdrSent>();
    sent->presenter = presenter;
    sent->image = image;
    pthread_mutex_lock(&presenter->lock);
    presenter->references++;
    presenter->sent++;
    pthread_mutex_unlock(&presenter->lock);
    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    ASurfaceTransaction_setBuffer(transaction, presenter->layer, buffer, fence);
    if (space != 0)
        ASurfaceTransaction_setBufferDataSpace(transaction, presenter->layer, static_cast<ADataSpace>(space));
    calls.extendedRange(transaction, presenter->layer, hdr.drawing, askedFor(hdr));
    ASurfaceTransaction_setOnComplete(transaction, sent, presented);
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
}

void androidHdrFrameRate(AndroidHdr& hdr, float rate) {
    if (hdr.presenter == nullptr)
        return;
    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    ASurfaceTransaction_setFrameRateWithChangeStrategy(transaction, hdr.presenter->layer, rate,
        ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT, ANATIVEWINDOW_CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS);
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
}

void androidHdrColor(const AndroidHdr& hdr, PrColorDisplay& color) {
    if (hdr.window == nullptr) {
        color.headroom = 1;
        color.potentialHeadroom = 1;
        return;
    }
    color.headroom = hdr.ratio;
    color.potentialHeadroom = askedFor(hdr) > hdr.ratio ? askedFor(hdr) : hdr.ratio;
    color.sdrWhite = 0;
}

} // namespace pr_impl
