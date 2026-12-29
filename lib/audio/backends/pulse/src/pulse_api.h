// The part of libpulse that the output calls, declared here and loaded as the program runs, so that neither the build
// nor the program needs the library. libpulse's interface is C and has kept its layouts and values since 0.9.16. The
// names are libpulse's without pa_.

#pragma once

#include "pr/base.h"

PR_ASSUME_NONNULL_BEGIN

namespace pr_impl {

// libpulse's objects, which only it looks into.
struct PulseLoop;
struct PulseLoopApi;
struct PulseContext;
struct PulseStream;
struct PulseOperation;

// The layout of samples (pa_sample_spec), of which the output uses one format.
struct PulseSampleSpec {
    int32_t format;
    uint32_t rate;
    uint8_t channels;
};
constexpr int32_t kPulseSampleFloat32 = 5;                          // PA_SAMPLE_FLOAT32LE

// The speaker of each channel (pa_channel_map), which pa_channel_map_init_extend fills.
struct PulseChannelMap {
    uint8_t channels;
    int32_t map[32];
};
constexpr int32_t kPulseChannelMapWaveEx = 3;                       // PA_CHANNEL_MAP_WAVEEX, Windows' order

// The buffer that a stream asks for, in bytes (pa_buffer_attr), where kPulseServerChooses is the server's choice.
struct PulseBuffer {
    uint32_t maxLength;
    uint32_t targetLength;
    uint32_t prebuffer;
    uint32_t minRequest;
    uint32_t fragmentSize;
};
constexpr uint32_t kPulseServerChooses = UINT32_MAX;

// What the server says of itself (pa_server_info).
struct PulseServerInfo {
    const char* PR_NULLABLE userName;
    const char* PR_NULLABLE hostName;
    const char* PR_NULLABLE serverVersion;
    const char* PR_NULLABLE serverName;
    PulseSampleSpec sampleSpec;
    const char* PR_NULLABLE defaultSinkName;
    const char* PR_NULLABLE defaultSourceName;
    uint32_t cookie;
    PulseChannelMap channelMap;
};
typedef void (*PulseServerInfoFn)(PulseContext* context, const PulseServerInfo* PR_NULLABLE info, void* PR_NULLABLE user);

// The states of a context (PA_CONTEXT_READY and after) and of a stream (PA_STREAM_READY and after). A state past Ready
// is a failure or an end.
constexpr int32_t kPulseContextReady = 4;
constexpr int32_t kPulseStreamReady = 2;

// The flags of a stream (pa_stream_flags_t).
constexpr uint32_t kPulseStreamStartCorked = 0x0001;
constexpr uint32_t kPulseStreamInterpolateTiming = 0x0002;
constexpr uint32_t kPulseStreamAutoTimingUpdate = 0x0008;
constexpr uint32_t kPulseStreamAdjustLatency = 0x2000;

// What pa_stream_writable_size returns for an error.
constexpr size_t kPulseSizeError = SIZE_MAX;

// The functions, in the library's names without pa_. The tests stand in for them.
struct PulseApi {
    PulseLoop* PR_NULLABLE (*PR_NONNULL mainloop_new)(void);
    void (*PR_NONNULL mainloop_free)(PulseLoop* loop);
    PulseLoopApi* PR_NONNULL (*PR_NONNULL mainloop_get_api)(PulseLoop* loop);
    int (*PR_NONNULL mainloop_prepare)(PulseLoop* loop, int microseconds);
    int (*PR_NONNULL mainloop_poll)(PulseLoop* loop);
    int (*PR_NONNULL mainloop_dispatch)(PulseLoop* loop);
    void (*PR_NONNULL mainloop_wakeup)(PulseLoop* loop);
    PulseContext* PR_NULLABLE (*PR_NONNULL context_new)(PulseLoopApi* api, const char* PR_NULLABLE name);
    int (*PR_NONNULL context_connect)(PulseContext* context, const char* PR_NULLABLE server, uint32_t flags,
        const void* PR_NULLABLE spawn);
    int32_t (*PR_NONNULL context_get_state)(const PulseContext* context);
    PulseOperation* PR_NULLABLE (*PR_NONNULL context_get_server_info)(PulseContext* context, PulseServerInfoFn fn,
        void* PR_NULLABLE user);
    void (*PR_NONNULL context_disconnect)(PulseContext* context);
    void (*PR_NONNULL context_unref)(PulseContext* context);
    void (*PR_NONNULL operation_unref)(PulseOperation* operation);
    PulseChannelMap* PR_NULLABLE (*PR_NONNULL channel_map_init_extend)(PulseChannelMap* map, unsigned channels, int32_t order);
    PulseStream* PR_NULLABLE (*PR_NONNULL stream_new)(PulseContext* context, const char* name, const PulseSampleSpec* spec,
        const PulseChannelMap* PR_NULLABLE map);
    int (*PR_NONNULL stream_connect_playback)(PulseStream* stream, const char* PR_NULLABLE device,
        const PulseBuffer* PR_NULLABLE buffer, uint32_t flags, const void* PR_NULLABLE volume, PulseStream* PR_NULLABLE sync);
    int32_t (*PR_NONNULL stream_get_state)(const PulseStream* stream);
    size_t (*PR_NONNULL stream_writable_size)(const PulseStream* stream);
    int (*PR_NONNULL stream_begin_write)(PulseStream* stream, void* PR_NULLABLE* PR_NONNULL data, size_t* size);
    int (*PR_NONNULL stream_cancel_write)(PulseStream* stream);
    int (*PR_NONNULL stream_write)(PulseStream* stream, const void* data, size_t size, void (*PR_NULLABLE freeFn)(void* data),
        int64_t offset, int32_t seek);
    int (*PR_NONNULL stream_get_latency)(PulseStream* stream, uint64_t* microseconds, int* negative);
    int (*PR_NONNULL stream_disconnect)(PulseStream* stream);
    void (*PR_NONNULL stream_unref)(PulseStream* stream);
};

// Returns libpulse's functions, loading the library at the first call and keeping it, or null if the system has no
// libpulse or one that lacks a function. Any thread may call it.
const PulseApi* PR_NULLABLE pulseApi();

} // namespace pr_impl

PR_ASSUME_NONNULL_END
