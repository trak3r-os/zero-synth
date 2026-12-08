#include "core/voice_gain.h"
#include "core/voice_manager.h"
#include "test_framework.h"

#include <algorithm>

using namespace zero;

ZERO_TEST(VoiceManager, AllocatesDistinctSlots) {
    VoiceManager vm(4);
    int a = vm.noteOn(60, 1.0f);
    int b = vm.noteOn(64, 1.0f);
    ZERO_CHECK(a >= 0 && b >= 0 && a != b);
    ZERO_CHECK(vm.activeCount() == 2);
}

ZERO_TEST(VoiceManager, StealingWhenFull) {
    VoiceManager vm(2);
    int a = vm.noteOn(60, 1.0f);
    int b = vm.noteOn(62, 1.0f);
    int c = vm.noteOn(64, 1.0f); // must steal oldest
    ZERO_CHECK(c >= 0);
    ZERO_CHECK(vm.activeCount() == 2);
    ZERO_CHECK(vm.slot(static_cast<unsigned>(c)).note == 64);
    (void)a; (void)b;
}

ZERO_TEST(VoiceManager, ReleaseAndStealPrefersReleasing) {
    VoiceManager vm(2);
    int a = vm.noteOn(60, 1.0f);
    vm.noteOn(62, 1.0f);
    vm.noteOff(60); // slot a releasing
    int c = vm.noteOn(64, 1.0f);
    ZERO_CHECK(c == a); // reuses the releasing slot
}

ZERO_TEST(VoiceManager, SustainPedal) {
    VoiceManager vm(2);
    vm.noteOn(60, 1.0f);
    vm.setSustain(true);
    int slot = vm.noteOff(60);
    ZERO_CHECK(slot >= 0);
    ZERO_CHECK(vm.slot(static_cast<unsigned>(slot)).sustaining);
    ZERO_CHECK(!vm.slot(static_cast<unsigned>(slot)).releasing);
    vm.setSustain(false);
    ZERO_CHECK(vm.slot(static_cast<unsigned>(slot)).releasing);
    ZERO_CHECK(!vm.slot(static_cast<unsigned>(slot)).sustaining);
}

ZERO_TEST(VoiceManager, AllNotesOff) {
    VoiceManager vm(4);
    vm.noteOn(60, 1.0f);
    vm.noteOn(64, 1.0f);
    vm.allNotesOff();
    ZERO_CHECK(vm.activeCount() == 0);
}

ZERO_TEST(VoiceManager, SustainingSlotsNotReused) {
    VoiceManager vm(2);
    vm.noteOn(60, 1.0f);
    vm.setSustain(true);
    vm.noteOff(60); // slot now sustaining, not free
    int idx = vm.noteOn(64, 1.0f);
    ZERO_CHECK(idx >= 0);
    ZERO_CHECK(vm.slot(static_cast<unsigned>(idx)).note == 64);
    ZERO_CHECK(vm.slot(0).sustaining); // held voice untouched
    ZERO_CHECK(vm.activeCount() == 2);
}

ZERO_TEST(VoiceManager, AllNotesOffClearsPedal) {
    VoiceManager vm(2);
    vm.setSustain(true);
    vm.allNotesOff();
    ZERO_CHECK(!vm.sustain());
}

ZERO_TEST(VoiceManager, RetriggerSameNote) {
    VoiceManager vm(4);
    int a = vm.noteOn(60, 0.5f);
    int b = vm.noteOn(60, 1.0f);
    ZERO_CHECK(a == b);
    ZERO_CHECK(vm.activeCount() == 1);
    ZERO_CHECK_NEAR(vm.slot(static_cast<unsigned>(a)).velocity, 1.0f, 1e-6f);
}


ZERO_TEST(VoiceManager, AdaptiveVoiceGainDropsInstantlyAndRisesSmoothly) {
    zero::AdaptiveVoiceGain g;
    g.setSampleRate(44100.0);
    // Never above 0.9 / count: more voices => immediate drop (peak bound holds).
    ZERO_CHECK_NEAR(g.next(1), 0.9f, 1e-6f);
    ZERO_CHECK_NEAR(g.next(5), 0.9f / 5.0f, 1e-6f);
    // Voices end (5 -> 1): gain must climb gradually, monotonically, never overshoot.
    float prev = g.next(1), maxStep = 0.0f;
    for (int i = 0; i < 44100; ++i) {
        float v = g.next(1);
        ZERO_CHECK(v >= prev - 1e-9f);
        ZERO_CHECK(v <= 0.9f + 1e-6f);
        maxStep = std::max(maxStep, v - prev);
        prev = v;
    }
    ZERO_CHECK(maxStep < 1e-4f);              // no audible step (was 0.72 in one sample)
    ZERO_CHECK_NEAR(prev, 0.9f, 1e-2f);        // ~5 time constants after 1 s
    // reset() restores the single-voice gain.
    g.next(6);
    g.reset();
    ZERO_CHECK_NEAR(g.next(1), 0.9f, 1e-6f);
}
