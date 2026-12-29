// The loading of libpulse.

#include "audio/backends/pulse/src/pulse_api.h"

#include <dlfcn.h>

namespace pr_impl {

namespace {

// Sets `fn` to the library's function `name`, and returns false if the library lacks it.
template <typename Fn>
bool find(void* library, const char* name, Fn* fn) {
    *fn = reinterpret_cast<Fn>(dlsym(library, name));
    return *fn != nullptr;
}

bool findAll(void* library, PulseApi* api) {
    return find(library, "pa_mainloop_new", &api->mainloop_new) &&
        find(library, "pa_mainloop_free", &api->mainloop_free) &&
        find(library, "pa_mainloop_get_api", &api->mainloop_get_api) &&
        find(library, "pa_mainloop_prepare", &api->mainloop_prepare) &&
        find(library, "pa_mainloop_poll", &api->mainloop_poll) &&
        find(library, "pa_mainloop_dispatch", &api->mainloop_dispatch) &&
        find(library, "pa_mainloop_wakeup", &api->mainloop_wakeup) && find(library, "pa_context_new", &api->context_new) &&
        find(library, "pa_context_connect", &api->context_connect) &&
        find(library, "pa_context_get_state", &api->context_get_state) &&
        find(library, "pa_context_get_server_info", &api->context_get_server_info) &&
        find(library, "pa_context_disconnect", &api->context_disconnect) &&
        find(library, "pa_context_unref", &api->context_unref) &&
        find(library, "pa_operation_unref", &api->operation_unref) &&
        find(library, "pa_channel_map_init_extend", &api->channel_map_init_extend) &&
        find(library, "pa_stream_new", &api->stream_new) &&
        find(library, "pa_stream_connect_playback", &api->stream_connect_playback) &&
        find(library, "pa_stream_get_state", &api->stream_get_state) &&
        find(library, "pa_stream_writable_size", &api->stream_writable_size) &&
        find(library, "pa_stream_begin_write", &api->stream_begin_write) &&
        find(library, "pa_stream_cancel_write", &api->stream_cancel_write) &&
        find(library, "pa_stream_write", &api->stream_write) &&
        find(library, "pa_stream_get_latency", &api->stream_get_latency) &&
        find(library, "pa_stream_disconnect", &api->stream_disconnect) &&
        find(library, "pa_stream_unref", &api->stream_unref);
}

// The library's functions, and whether it has them all.
struct Loaded {
    PulseApi api;
    bool found;
};

Loaded load() {
    Loaded loaded{};
    void* library = dlopen("libpulse.so.0", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr)
        return loaded;
    loaded.found = findAll(library, &loaded.api);
    if (!loaded.found)
        dlclose(library);
    return loaded;
}

} // namespace

const PulseApi* PR_NULLABLE pulseApi() {
    static const Loaded loaded = load();
    return loaded.found ? &loaded.api : nullptr;
}

} // namespace pr_impl
