// The PulseAudio output.
//
// The output runs libpulse's loop on a thread of its own, which renders into the memory that the stream shares with the
// server whenever the server wants frames. The server follows the default device and moves the stream when its device
// goes, so the output only has to connect again when the server itself goes, as when it restarts.

#include "audio/backends/pulse/src/pulse_output.h"

#include "pr/alloc.h"
#include "pr/memory.h"
#include "pr/string_view.h"

namespace pr_impl {

namespace {

// The sink that PulseAudio and PipeWire make while the system has no device, which plays to nothing.
constexpr PrStringView kNoDevice = "auto_null";

size_t frameSize(const PulseOutput* output) {
    return output->format.channels * sizeof(float);
}

// Runs the loop once, waiting up to `milliseconds`, or for as long as nothing happens if it is negative. Returns false
// if the loop fails.
bool turn(PulseOutput* output, double milliseconds) {
    int microseconds = milliseconds < 0 ? -1 : int(milliseconds * 1000) + 1;
    return output->api->mainloop_prepare(output->loop, microseconds) >= 0 &&
        output->api->mainloop_poll(output->loop) >= 0 && output->api->mainloop_dispatch(output->loop) >= 0;
}

// Closes the stream and the connection. What the server has not played is dropped.
void close(PulseOutput* output) {
    if (output->stream != nullptr) {
        output->api->stream_disconnect(output->stream);
        output->api->stream_unref(output->stream);
        output->stream = nullptr;
    }
    if (output->connection != nullptr) {
        output->api->context_disconnect(output->connection);
        output->api->context_unref(output->connection);
        output->connection = nullptr;
    }
}

void serverInfo(PulseContext*, const PulseServerInfo* PR_NULLABLE info, void* PR_NULLABLE user) {
    PulseOutput* output = static_cast<PulseOutput*>(user);
    PrStringView device = info != nullptr ? PrStringView(info->defaultSinkName) : PrStringView{};
    output->answered = true;
    // A server that has no default yet names it by the placeholder that a request gives, @DEFAULT_SINK@.
    output->hasDevice = device.size != 0 && device.data[0] != '@' && device != kNoDevice;
}

// Runs the loop until `done` returns true of the output. Returns false if the connection or the stream fails first, the
// server does not answer in time, or the output stops.
bool waitUntil(PulseOutput* output, PrClockTime started, bool (*done)(const PulseOutput* output)) {
    while (!done(output)) {
        double left = kPulseOpenMilliseconds - prClockElapsed(output->clock, started);
        if (left <= 0 || output->stopping.load() || !turn(output, left))
            return false;
        if (output->api->context_get_state(output->connection) > kPulseContextReady)
            return false;
        if (output->stream != nullptr && output->api->stream_get_state(output->stream) > kPulseStreamReady)
            return false;
    }
    return true;
}

// Connects to the server and opens a stream on its default device, stopped if `corked`. Returns false if there is no
// server or no device, or the server refuses the format, and leaves what it opened to `close`.
bool open(PulseOutput* output, bool corked) {
    const PulseApi* api = output->api;
    PrClockTime started = prClockNow(output->clock);
    // Without a name, the server shows the program's.
    output->connection = api->context_new(api->mainloop_get_api(output->loop), nullptr);
    if (output->connection == nullptr || api->context_connect(output->connection, nullptr, 0, nullptr) < 0)
        return false;
    bool connected = waitUntil(output, started, [](const PulseOutput* o) {
        return o->api->context_get_state(o->connection) == kPulseContextReady;
    });
    if (!connected)
        return false;
    output->answered = false;
    output->hasDevice = false;
    PulseOperation* operation = api->context_get_server_info(output->connection, serverInfo, output);
    if (operation == nullptr)
        return false;
    api->operation_unref(operation);
    if (!waitUntil(output, started, [](const PulseOutput* o) { return o->answered; }) || !output->hasDevice)
        return false;
    PulseSampleSpec spec{kPulseSampleFloat32, output->format.sampleRate, uint8_t(output->format.channels)};
    PulseChannelMap map{};
    if (api->channel_map_init_extend(&map, output->format.channels, kPulseChannelMapWaveEx) == nullptr)
        return false;
    output->stream = api->stream_new(output->connection, "audio", &spec, &map);
    if (output->stream == nullptr)
        return false;
    PulseBuffer buffer{
        .maxLength = kPulseServerChooses,
        .targetLength = uint32_t(output->format.sampleRate * kPulseBufferMilliseconds / 1000 * frameSize(output)),
        .prebuffer = kPulseServerChooses,
        .minRequest = kPulseServerChooses,
        .fragmentSize = kPulseServerChooses,
    };
    uint32_t flags = kPulseStreamInterpolateTiming | kPulseStreamAutoTimingUpdate | kPulseStreamAdjustLatency |
        (corked ? kPulseStreamStartCorked : 0);
    if (api->stream_connect_playback(output->stream, nullptr, &buffer, flags, nullptr, nullptr) < 0)
        return false;
    return waitUntil(output, started, [](const PulseOutput* o) {
        return o->api->stream_get_state(o->stream) == kPulseStreamReady;
    });
}

// Renders the frames that the server wants, straight into the stream's memory. Returns false if the stream is lost.
bool renderWanted(PulseOutput* output) {
    const PulseApi* api = output->api;
    for (;;) {
        if (output->stopping.load())
            return true;
        size_t wanted = api->stream_writable_size(output->stream);
        if (wanted == kPulseSizeError)
            return false;
        if (wanted < frameSize(output))
            return true;
        // The stream may give less memory than the server wants, and the next pass renders the rest.
        void* samples = nullptr;
        size_t size = wanted;
        if (api->stream_begin_write(output->stream, &samples, &size) < 0 || samples == nullptr)
            return false;
        size_t frames = size / frameSize(output);
        if (frames == 0) {
            api->stream_cancel_write(output->stream);
            return true;
        }
        // The time until the next sample that is written is heard, once the server has said.
        uint64_t microseconds = 0;
        int negative = 0;
        if (api->stream_get_latency(output->stream, &microseconds, &negative) >= 0)
            output->latency.store(negative != 0 ? 0 : double(microseconds) / 1e6);
        output->render(output->context, static_cast<float*>(samples), uint32_t(frames));
        if (api->stream_write(output->stream, samples, frames * frameSize(output), nullptr, 0, 0) < 0)
            return false;
    }
}

bool isLost(const PulseOutput* output) {
    return output->api->context_get_state(output->connection) != kPulseContextReady ||
        output->api->stream_get_state(output->stream) != kPulseStreamReady;
}

bool start(PrAudioOutput* base, PrAudioRenderFn render, void* PR_NULLABLE context) {
    PulseOutput* output = static_cast<PulseOutput*>(base);
    if (!pulseOutputBegin(output, render, context)) {
        pulseOutputFinish(output);
        return false;
    }
    output->running = true;
    prThreadStart(&output->thread, [](void* PR_NULLABLE user) {
        PulseOutput* running = static_cast<PulseOutput*>(user);
        while (!running->stopping.load())
            pulseOutputStep(running);
    }, output);
    return true;
}

void stop(PrAudioOutput* base) {
    PulseOutput* output = static_cast<PulseOutput*>(base);
    if (!output->running)
        return;
    output->stopping.store(true);
    output->api->mainloop_wakeup(output->loop);
    prThreadJoin(&output->thread);
    pulseOutputFinish(output);
    output->running = false;
}

double latency(PrAudioOutput* base) {
    return static_cast<PulseOutput*>(base)->latency.load();
}

void destroy(PrAudioOutput* base) {
    stop(base);
    prMemoryFree(static_cast<PulseOutput*>(base));
}

PrAudioFormat formatOf(const PrAudioOutput* output) {
    return static_cast<const PulseOutput*>(output)->format;
}

} // namespace

PrAudioOutput* PR_NULLABLE pulseOutputCreate(const PulseApi* api, PrAudioFormat format, const PrClock* clock) {
    PulseOutput* output = allocZeroed<PulseOutput>();
    output->destroyFn = destroy;
    output->formatFn = formatOf;
    output->startFn = start;
    output->stopFn = stop;
    output->latencyFn = latency;
    output->clock = clock;
    output->api = api;
    output->format = format;
    output->latency.store(kPulseBufferMilliseconds / 1e3);
    // A stream that never plays shows whether an output can play here.
    output->loop = api->mainloop_new();
    bool opened = output->loop != nullptr && open(output, true);
    pulseOutputFinish(output);
    if (!opened) {
        destroy(output);
        return nullptr;
    }
    return output;
}

bool pulseOutputBegin(PulseOutput* output, PrAudioRenderFn render, void* PR_NULLABLE context) {
    output->render = render;
    output->context = context;
    output->stopping.store(false);
    output->loop = output->api->mainloop_new();
    return output->loop != nullptr && open(output, false);
}

void pulseOutputStep(PulseOutput* output) {
    if (output->stream != nullptr) {
        if (renderWanted(output) && (output->stopping.load() || turn(output, -1)) && !isLost(output))
            return;
        close(output);
        output->lost = prClockNow(output->clock);
        return;
    }
    double left = kPulseRetryMilliseconds - prClockElapsed(output->clock, output->lost);
    if (left > 0) {
        // A loop that fails returns at once, and the wait is the thread's.
        if (!turn(output, left))
            prThreadSleep(left);
        return;
    }
    if (!open(output, false)) {
        close(output);
        output->lost = prClockNow(output->clock);
    }
}

void pulseOutputFinish(PulseOutput* output) {
    close(output);
    if (output->loop != nullptr)
        output->api->mainloop_free(output->loop);
    output->loop = nullptr;
}

} // namespace pr_impl
