# Audio: outputs, the mixer, the backends that the build enables, and their selector.
pr_library(audio INCLUDE include
    src/audio.cpp
    src/audio_mixer.cpp
)
target_link_libraries(pr_audio PUBLIC prax::clock prax::core PRIVATE prax::core_cpp)

pr_backend(audio memory INCLUDE backends/memory/include SOURCES backends/memory/src/audio_memory.cpp)
if (TARGET pr_audio_memory)
    target_link_libraries(pr_audio_memory PUBLIC prax::clock)
endif()

pr_backend(audio apple INCLUDE backends/apple/include SOURCES backends/apple/src/audio_apple.cpp
    LINK "-framework AudioToolbox" "-framework CoreAudio")
if (TARGET pr_audio_apple)
    target_link_libraries(pr_audio_apple PUBLIC prax::clock)
endif()

pr_backend(audio windows INCLUDE backends/windows/include SOURCES backends/windows/src/audio_windows.cpp LINK avrt ole32)
if (TARGET pr_audio_windows)
    target_link_libraries(pr_audio_windows PUBLIC prax::clock)
endif()

# AAudio, Android's: a sonification's stream, shared, at low latency. Its decisions (aaudio_stream.cpp) need no NDK
# header, so the Linux desktop's tests build them too.
pr_backend(audio aaudio INCLUDE backends/aaudio/include SOURCES
    backends/aaudio/src/audio_aaudio.cpp
    backends/aaudio/src/aaudio_stream.cpp
    LINK aaudio log)
if (TARGET pr_audio_aaudio)
    target_link_libraries(pr_audio_aaudio PUBLIC prax::clock)
endif()

# PulseAudio, the Linux desktop's, whose server PipeWire is too. It loads libpulse as the program runs, so the build
# needs none.
pr_backend(audio pulse INCLUDE backends/pulse/include SOURCES
    backends/pulse/src/audio_pulse.cpp
    backends/pulse/src/pulse_api.cpp
    backends/pulse/src/pulse_output.cpp
    LINK ${CMAKE_DL_LIBS})
if (TARGET pr_audio_pulse)
    target_link_libraries(pr_audio_pulse PUBLIC prax::clock)
endif()

# The audio output selector, which only programs link.
pr_select(audio INCLUDE select/include SOURCES select/src/audio_select.cpp)
target_link_libraries(pr_audio_select PUBLIC prax::clock)

if (PR_DEVELOP)
    pr_module_tests(audio
        tests/test_audio.cpp
        tests/test_audio_c.c
        tests/test_audio_mixer.cpp
    )
    target_link_libraries(audio_tests PRIVATE prax::audio_memory prax::audio_select prax::clock)
    if (TARGET pr_audio_aaudio OR PR_LINUX)
        target_sources(audio_tests PRIVATE backends/aaudio/tests/test_audio_aaudio.cpp)
        if (TARGET pr_audio_aaudio)
            target_link_libraries(audio_tests PRIVATE prax::audio_aaudio)
        else()
            target_sources(audio_tests PRIVATE backends/aaudio/src/aaudio_stream.cpp)
        endif()
    endif()
    # The PulseAudio output runs over a server that its tests stand in for, on every platform.
    target_sources(audio_tests PRIVATE backends/pulse/tests/test_audio_pulse.cpp)
    if (TARGET pr_audio_pulse)
        target_link_libraries(audio_tests PRIVATE prax::audio_pulse)
    else()
        target_sources(audio_tests PRIVATE backends/pulse/src/pulse_output.cpp)
    endif()
endif()
