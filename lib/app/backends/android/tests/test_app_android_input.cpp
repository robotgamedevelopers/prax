// The Android backend's input without the platform: its key table, its modifiers, and its translation of motion events.

#include "pr/array.h"
#include "pr/float.h"
#include "pr/string.h"

#include "app/backends/android/src/android_input.h"

#include "tools/harness/test.h"

#include <android/input.h>
#include <android/keycodes.h>

namespace pr_impl {

namespace {

// A pointer of `tool` at `position`, in the window's pixels, with no pressure, size or tilt.
AndroidMotionPointer pointerAt(int32_t id, int32_t tool, PrVec2 position) {
    AndroidMotionPointer pointer{};
    pointer.id = id;
    pointer.tool = tool;
    pointer.position = position;
    return pointer;
}

// A motion event of `action` at `time` with the pointers given.
template <uint32_t N>
AndroidMotion motionOf(int32_t action, double time, const AndroidMotionPointer (&pointers)[N]) {
    AndroidMotion motion{};
    motion.action = action;
    motion.time = time;
    for (uint32_t i = 0; i < N; ++i)
        motion.pointers[motion.count++] = pointers[i];
    return motion;
}

// The action of the pointer at `index`, as Android packs it.
int32_t actionAt(int32_t action, uint32_t index) {
    return action | int32_t(index << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
}

// The events that a motion makes, each as its kind's name and its pointer's id, as "PointerDown:2".
Array<String> translate(AndroidPointers& pointers, const AndroidMotion& motion, Array<PrAppEvent>* kept = nullptr) {
    PrAppEvent events[kAndroidMotionEvents];
    uint32_t count = androidMotionEvents(pointers, motion, events);
    Array<String> seen;
    for (uint32_t i = 0; i < count; ++i) {
        if (events[i].kind == PrAppEventKind_Scroll)
            seen.push(String(prAppEventKindName(events[i].kind)));
        else
            seen.push(String(format("{}:{}", prAppEventKindName(events[i].kind), events[i].pointer.id)));
        if (kept != nullptr)
            kept->push(events[i]);
    }
    return seen;
}

} // namespace

} // namespace pr_impl

using namespace pr_impl;

TEST_CASE("the key table holds each Android key once, at a position of its own, with its meaning") {
    for (uint32_t i = 0; i < kAndroidKeyCount; ++i) {
        for (uint32_t j = i + 1; j < kAndroidKeyCount; ++j) {
            CHECK(kAndroidKeys[i].keycode != kAndroidKeys[j].keycode);
            // Only the keys that a desktop keyboard lacks share the unidentified position.
            if (kAndroidKeys[i].code != PrAppKeyCode_Unidentified)
                CHECK(kAndroidKeys[i].code != kAndroidKeys[j].code);
        }
    }
    AndroidKey key{};
    REQUIRE(androidKeyOf(AKEYCODE_A, &key));
    CHECK((key.code == PrAppKeyCode_KeyA && key.key == 'A'));
    REQUIRE(androidKeyOf(AKEYCODE_SHIFT_RIGHT, &key));
    CHECK((key.code == PrAppKeyCode_ShiftRight && key.key == PrAppKey_Shift));
    REQUIRE(androidKeyOf(AKEYCODE_DPAD_LEFT, &key));
    CHECK((key.code == PrAppKeyCode_ArrowLeft && key.key == PrAppKey_Left));
    REQUIRE(androidKeyOf(AKEYCODE_DEL, &key));
    CHECK((key.code == PrAppKeyCode_Backspace && key.key == PrAppKey_Backspace));
    REQUIRE(androidKeyOf(AKEYCODE_FORWARD_DEL, &key));
    CHECK((key.code == PrAppKeyCode_Delete && key.key == PrAppKey_Delete));
    REQUIRE(androidKeyOf(AKEYCODE_NUMPAD_ENTER, &key));
    CHECK((key.code == PrAppKeyCode_NumpadEnter && key.key == PrAppKey_Enter));
    REQUIRE(androidKeyOf(AKEYCODE_BACK, &key));
    CHECK((key.code == PrAppKeyCode_Unidentified && key.key == PrAppKey_GoBack));
    // The system keeps the keys that the table lacks, as the volume keys.
    CHECK(!androidKeyOf(AKEYCODE_VOLUME_UP, &key));
}

TEST_CASE("the meta state's modifiers are Prax's, and its other states are none") {
    CHECK(androidModifiersOf(0) == 0);
    CHECK(androidModifiersOf(AMETA_SHIFT_ON | AMETA_SHIFT_LEFT_ON) == PrAppModifierFlag_Shift);
    CHECK(androidModifiersOf(AMETA_CTRL_ON | AMETA_CTRL_RIGHT_ON) == PrAppModifierFlag_Control);
    CHECK(androidModifiersOf(AMETA_ALT_ON) == PrAppModifierFlag_Alt);
    CHECK(androidModifiersOf(AMETA_META_ON) == PrAppModifierFlag_Super);
    CHECK(androidModifiersOf(AMETA_CAPS_LOCK_ON) == PrAppModifierFlag_CapsLock);
    CHECK(androidModifiersOf(AMETA_SHIFT_ON | AMETA_CTRL_ON | AMETA_NUM_LOCK_ON | AMETA_SYM_ON) ==
        (PrAppModifierFlag_Shift | PrAppModifierFlag_Control));
}

TEST_CASE("a finger enters, presses, moves, lifts and leaves, in logical pixels") {
    AndroidPointers pointers = androidPointersStart(2);
    AndroidMotionPointer finger = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_FINGER, PrVec2{20, 40});
    finger.touchMajor = 8;
    finger.touchMinor = 6;
    Array<PrAppEvent> events;
    Array<String> seen = translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 1, {finger}), &events);
    CHECK(seen == Array<String>({"PointerEnter:2", "PointerDown:2"}));
    const PrAppPointerEvent& down = events[1].pointer;
    CHECK(down.position == PrVec2{10, 20});
    CHECK(down.type == PrAppPointerType_Touch);
    CHECK(down.primary);
    CHECK(down.clicks == 1);
    // A finger that reports no pressure presses with half.
    CHECK(down.pressure == 0.5f);
    CHECK(down.contactSize == PrVec2{4, 3});
    finger.position = PrVec2{30, 40};
    finger.pressure = 0.25f;
    events.clear();
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_MOVE, 1.1, {finger}), &events) ==
        Array<String>({"PointerMove:2"}));
    CHECK(events[0].pointer.position == PrVec2{15, 20});
    CHECK(events[0].pointer.pressure == 0.25f);
    events.clear();
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_UP, 1.2, {finger}), &events) ==
        Array<String>({"PointerUp:2", "PointerLeave:2"}));
    CHECK(events[0].pointer.pressure == 0);
    CHECK(pointers.primary == -1);
}

TEST_CASE("the pointer index of an action picks its finger, and only the first finger down is primary") {
    AndroidPointers pointers = androidPointersStart(1);
    AndroidMotionPointer first = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_FINGER, PrVec2{1, 1});
    AndroidMotionPointer second = pointerAt(5, AMOTION_EVENT_TOOL_TYPE_FINGER, PrVec2{50, 50});
    translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 1, {first}));
    Array<PrAppEvent> events;
    CHECK(translate(pointers, motionOf(actionAt(AMOTION_EVENT_ACTION_POINTER_DOWN, 1), 2, {first, second}), &events) ==
        Array<String>({"PointerEnter:7", "PointerDown:7"}));
    CHECK(!events[1].pointer.primary);
    CHECK(events[1].pointer.position == PrVec2{50, 50});
    events.clear();
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_MOVE, 3, {first, second}), &events) ==
        Array<String>({"PointerMove:2", "PointerMove:7"}));
    CHECK(events[0].pointer.primary);
    CHECK(!events[1].pointer.primary);
    CHECK(translate(pointers, motionOf(actionAt(AMOTION_EVENT_ACTION_POINTER_UP, 0), 4, {first, second})) ==
        Array<String>({"PointerUp:2", "PointerLeave:2"}));
    // The finger that stays is still not primary, as Pointer Events has it.
    events.clear();
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_UP, 5, {second}), &events) ==
        Array<String>({"PointerUp:7", "PointerLeave:7"}));
    CHECK(!events[0].pointer.primary);
    // The next touch is primary again.
    events.clear();
    translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 6, {second}), &events);
    CHECK(events[1].pointer.primary);
}

TEST_CASE("a cancel ends every finger, which then leaves") {
    AndroidPointers pointers = androidPointersStart(1);
    AndroidMotionPointer first = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_FINGER, PrVec2{1, 1});
    AndroidMotionPointer second = pointerAt(1, AMOTION_EVENT_TOOL_TYPE_FINGER, PrVec2{2, 2});
    translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 1, {first}));
    translate(pointers, motionOf(actionAt(AMOTION_EVENT_ACTION_POINTER_DOWN, 1), 1, {first, second}));
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_CANCEL, 2, {first, second})) ==
        Array<String>({"PointerCancel:2", "PointerLeave:2", "PointerCancel:3", "PointerLeave:3"}));
    CHECK(pointers.primary == -1);
}

TEST_CASE("the mouse enters once, moves by its movement, and presses its buttons apart from its touch") {
    AndroidPointers pointers = androidPointersStart(1);
    AndroidMotionPointer mouse = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_MOUSE, PrVec2{10, 10});
    Array<PrAppEvent> events;
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_HOVER_MOVE, 1, {mouse}), &events) ==
        Array<String>({"PointerEnter:1", "PointerMove:1"}));
    CHECK(events[1].pointer.movement == PrVec2{0, 0});
    mouse.position = PrVec2{14, 7};
    events.clear();
    translate(pointers, motionOf(AMOTION_EVENT_ACTION_HOVER_MOVE, 2, {mouse}), &events);
    CHECK(events[0].pointer.movement == PrVec2{4, -3});
    CHECK(events[0].pointer.pressure == 0);
    // The window fills the display, so the mouse does not leave it, and the touch of its button reports nothing.
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_HOVER_EXIT, 3, {mouse})).isEmpty());
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 3, {mouse})).isEmpty());
    AndroidMotion press = motionOf(AMOTION_EVENT_ACTION_BUTTON_PRESS, 3, {mouse});
    press.actionButton = AMOTION_EVENT_BUTTON_SECONDARY;
    events.clear();
    CHECK(translate(pointers, press, &events) == Array<String>({"PointerDown:1"}));
    CHECK(events[0].pointer.button == 1);
    CHECK(events[0].pointer.pressure == 0.5f);
    CHECK(events[0].pointer.type == PrAppPointerType_Mouse);
    events.clear();
    translate(pointers, motionOf(AMOTION_EVENT_ACTION_MOVE, 3.1, {mouse}), &events);
    CHECK(events[0].pointer.pressure == 0.5f);
    AndroidMotion release = motionOf(AMOTION_EVENT_ACTION_BUTTON_RELEASE, 3.2, {mouse});
    release.actionButton = AMOTION_EVENT_BUTTON_SECONDARY;
    events.clear();
    CHECK(translate(pointers, release, &events) == Array<String>({"PointerUp:1"}));
    CHECK(events[0].pointer.button == 1);
    CHECK(events[0].pointer.pressure == 0);
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_UP, 3.2, {mouse})).isEmpty());
}

TEST_CASE("a press soon after and near the last continues its multi-click, and a late or far one starts again") {
    AndroidPointers pointers = androidPointersStart(1);
    AndroidMotionPointer mouse = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_MOUSE, PrVec2{10, 10});
    Array<uint32_t> clicks;
    const double times[] = {1.0, 1.3, 1.6, 3.0};
    for (double time : times) {
        AndroidMotion press = motionOf(AMOTION_EVENT_ACTION_BUTTON_PRESS, time, {mouse});
        press.actionButton = AMOTION_EVENT_BUTTON_PRIMARY;
        Array<PrAppEvent> events;
        translate(pointers, press, &events);
        clicks.push(events.last().pointer.clicks);
        AndroidMotion release = motionOf(AMOTION_EVENT_ACTION_BUTTON_RELEASE, time, {mouse});
        release.actionButton = AMOTION_EVENT_BUTTON_PRIMARY;
        translate(pointers, release);
    }
    CHECK(clicks == Array<uint32_t>({1, 2, 3, 1}));
    // A finger is less precise than the mouse, but a tap too far from the last starts again.
    clicks.clear();
    const float places[] = {100.0f, 110.0f, 140.0f};
    for (float x : places) {
        AndroidMotionPointer finger = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_FINGER, PrVec2{x, 100});
        Array<PrAppEvent> events;
        translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 4, {finger}), &events);
        clicks.push(events.last().pointer.clicks);
        translate(pointers, motionOf(AMOTION_EVENT_ACTION_UP, 4, {finger}));
    }
    CHECK(clicks == Array<uint32_t>({1, 2, 1}));
}

TEST_CASE("the mouse wheel scrolls in lines, and turning it up scrolls toward negative y") {
    AndroidPointers pointers = androidPointersStart(2);
    AndroidMotion wheel = motionOf(AMOTION_EVENT_ACTION_SCROLL, 1,
        {pointerAt(0, AMOTION_EVENT_TOOL_TYPE_MOUSE, PrVec2{8, 6})});
    wheel.scroll = PrVec2{-1, 1};
    Array<PrAppEvent> events;
    CHECK(translate(pointers, wheel, &events) == Array<String>({"PointerEnter:1", "Scroll"}));
    const PrAppScrollEvent& scroll = events[1].scroll;
    CHECK(scroll.delta == PrVec2{-1, -1});
    CHECK(scroll.unit == PrAppScrollUnit_Line);
    CHECK(scroll.position == PrVec2{4, 3});
}

TEST_CASE("a pen enters as it hovers or touches, leaves as it goes, and tilts toward its orientation") {
    AndroidPointers pointers = androidPointersStart(1);
    AndroidMotionPointer pen = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_STYLUS, PrVec2{5, 5});
    pen.tilt = kPrF32Pi / 4;
    pen.orientation = kPrF32Pi / 2;
    Array<PrAppEvent> events;
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_HOVER_ENTER, 1, {pen})) ==
        Array<String>({"PointerEnter:2"}));
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_HOVER_MOVE, 1, {pen}), &events) ==
        Array<String>({"PointerMove:2"}));
    // Leaning toward the screen's right is a tilt toward +x.
    CHECK(events[0].pointer.type == PrAppPointerType_Pen);
    CHECK(events[0].pointer.tilt.x == doctest::Approx(45).epsilon(1e-4));
    CHECK(events[0].pointer.tilt.y == doctest::Approx(0).epsilon(1e-4));
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_HOVER_EXIT, 1, {pen})) ==
        Array<String>({"PointerLeave:2"}));
    // Leaning toward the screen's top is a tilt toward -y.
    pen.orientation = 0;
    pen.pressure = 0.75f;
    events.clear();
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 2, {pen}), &events) ==
        Array<String>({"PointerEnter:2", "PointerDown:2"}));
    CHECK(events[1].pointer.tilt.x == doctest::Approx(0).epsilon(1e-4));
    CHECK(events[1].pointer.tilt.y == doctest::Approx(-45).epsilon(1e-4));
    CHECK(events[1].pointer.pressure == 0.75f);
    CHECK(translate(pointers, motionOf(AMOTION_EVENT_ACTION_UP, 2, {pen})) ==
        Array<String>({"PointerUp:2", "PointerLeave:2"}));
    // An eraser presses with the eraser's button.
    AndroidMotionPointer eraser = pointerAt(0, AMOTION_EVENT_TOOL_TYPE_ERASER, PrVec2{5, 5});
    events.clear();
    translate(pointers, motionOf(AMOTION_EVENT_ACTION_DOWN, 3, {eraser}), &events);
    CHECK(events[1].pointer.button == kPrAppPointerButtonEraser);
}
