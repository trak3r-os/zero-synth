// ZERO-OS — the ELEMENTS atlas: weather, water, fire and matter as data.
//
// Every element is built from the same parts:
//   bands    up to four resonances fed with noise (or with the stick-slip /
//            spark pulse train), moved by slow physical sources: gusts, the
//            flicker of a flame, one ocean wave after another, a strike;
//   streams  up to three kinds of small events (dsp/nature_grains.h) that
//            arrive as Poisson processes;
//   bursts   what one macro event sets off (a lightning bolt, a footstep, a
//            pane breaking): swarms of stream events whose rate dies away.
#pragma once

#include "dsp/nature_grains.h"

#include <cstdint>

namespace zero::elements {

using dsp::GrainKind;

enum class Mode : std::uint8_t { Low, Band, High };
// What moves a band or a stream. The first three swing around 0, the rest are
// envelopes from 0 to 1.
enum class Mod : std::uint8_t { None, Gust, Gust2, Flutter, Strike, Roll, Build, Crash, Wash };

struct Band {
    Mode mode = Mode::Band;
    float hz = 1000.0f, q = 0.7f;
    float level = 0.0f;       // RMS share, independent of hz and q
    Mod mod = Mod::None;
    float depth = 0.0f;       // loudness follows `mod`
    float semis = 0.0f;       // pitch follows `mod`
    float tuned = 0.0f;       // 1: TUNE turns this band into a whistle on the key
    float pulse = 0.0f;       // share of the pulse train in the excitation
};

struct Stream {
    GrainKind kind = GrainKind::Tick;
    float perSecond = 0.0f;   // at DENSITY 50 %; 0 = only used by bursts
    float note = 84.0f, spread = 12.0f; // centre and typical deviation, semitones
    float ms = 20.0f;         // decay to -60 dB (Bubble: scale of the physical value)
    float level = 0.3f;
    float dyn = 2.0f;         // 1 = all sizes equally likely, higher = mostly small, rarely big
    float shape = 2.0f;       // Tick: resonance; Bubble: rise; Chirp: semitones it falls
    Mod mod = Mod::None;      // the rate follows this source
};

struct Burst {
    int stream = -1;          // -1 = unused
    float delayMs = 0.0f;
    float perSecond = 100.0f, tauMs = 100.0f; // rate at the start, its decay
    float level = 1.0f, shift = 0.0f;         // semitones
    bool lead = false;        // starts with one certain, full-size event
};

struct Element {
    const char* name = "";
    float gain = 1.0f;        // evens out the elements, measured
    float follow = 0.0f;      // 1: tuned events sit at the key, 0: they stay in their own register
    Band bands[4];
    Stream streams[3];
    Burst bursts[4];
    Burst last;               // set off by the key release
    float every = 0.0f;       // seconds between macro events, 0 = none
    float regular = 0.0f;     // 0 = by chance .. 1 = like clockwork
    float gustHz = 0.25f, flutterHz = 9.0f;
    float strikeAttack = 0.003f, strikeDecay = 0.3f; // seconds
    float wave = 0.0f;        // seconds from one ocean wave to the next
    float pulseNote = 0.0f, pulseWander = 0.0f; // stick-slip rate as a note, its wander in semitones
    float pulseMs = 0.5f, pulseJitter = 0.0f;
    float pulseGate = 0.0f;   // how much the train stalls now and then
    float fall = 0.0f;        // semitones the bands sink while the release runs out
};

constexpr Element wind() {
    Element e; e.name = "WIND"; e.gain = 1.50f; e.follow = 1; e.fall = -7; e.gustHz = .22f;
    e.bands[0] = {Mode::Low, 230, .7f, .22f, Mod::Gust, .8f, 6};
    e.bands[1] = {Mode::Band, 430, 15, .55f, Mod::Gust, .9f, 10, 1};
    e.bands[2] = {Mode::Band, 690, 20, .42f, Mod::Gust2, 1.0f, 9, 1};
    e.bands[3] = {Mode::Band, 1220, 14, .22f, Mod::Gust, 1.2f, 11, 1};
    return e;
}
constexpr Element trees() {
    Element e; e.name = "TREES"; e.gain = 1.10f; e.fall = -4; e.gustHz = .3f;
    e.bands[0] = {Mode::Band, 950, .5f, .34f, Mod::Gust, .8f, 5};
    e.bands[1] = {Mode::High, 3300, .6f, .50f, Mod::Gust, 1.0f, 3};
    e.bands[2] = {Mode::Band, 5400, .9f, .40f, Mod::Gust2, .9f, 4, .6f};
    e.bands[3] = {Mode::Low, 190, .7f, .22f, Mod::Gust, .9f, 4};
    e.streams[0] = {GrainKind::Tick, 45, 104, 8, 14, .20f, 2.5f, 1.4f, Mod::Gust};
    return e;
}
constexpr Element leaves() { // rain on foliage
    Element e; e.name = "RAIN"; e.gain = 1.90f; e.gustHz = .15f;
    e.bands[0] = {Mode::Band, 3300, .5f, .30f, Mod::Gust, .25f, 2};
    e.bands[1] = {Mode::High, 6200, .6f, .26f, Mod::Gust, .3f, 0};
    e.bands[2] = {Mode::Band, 620, .6f, .10f, Mod::Gust2, .3f, 2};
    e.streams[0] = {GrainKind::Tick, 110, 91, 9, 11, .42f, 3.2f, 1.6f, Mod::Gust};
    e.streams[1] = {GrainKind::Bubble, 9, 92, 8, .8f, .13f, 2.0f, .16f};
    return e;
}
constexpr Element tinRoof() {
    Element e; e.name = "TIN ROOF"; e.gain = 2.40f; e.gustHz = .15f;
    e.bands[0] = {Mode::Band, 760, 1.4f, .17f, Mod::Gust, .3f, 2};
    e.bands[1] = {Mode::High, 5000, .6f, .12f, Mod::Gust, .3f, 0};
    e.streams[0] = {GrainKind::Ping, 85, 87, 9, 75, .16f, 2.6f, 0, Mod::Gust};
    e.streams[1] = {GrainKind::Tick, 60, 100, 8, 6, .30f, 3.0f, 1.2f, Mod::Gust};
    e.streams[2] = {GrainKind::Ping, 6, 68, 5, 190, .12f, 1.6f, 0, Mod::Gust};
    return e;
}
constexpr Element window() { // rain on glass, heard from inside
    Element e; e.name = "WINDOW"; e.gain = 2.20f; e.gustHz = .25f;
    e.bands[0] = {Mode::Low, 480, .7f, .28f, Mod::Gust, .5f, 3};
    e.bands[1] = {Mode::Band, 2100, .6f, .07f, Mod::Gust, .5f, 2};
    e.streams[0] = {GrainKind::Ping, 42, 97, 6, 20, .20f, 2.4f, 0, Mod::Gust};
    e.streams[1] = {GrainKind::Tick, 40, 88, 5, 9, .34f, 3.0f, 2.2f, Mod::Gust};
    e.streams[2] = {GrainKind::Bubble, 5, 89, 6, .9f, .08f, 1.5f, .14f};
    return e;
}
constexpr Element umbrella() { // drops on stretched cloth
    Element e; e.name = "UMBRELLA"; e.gain = 3.00f; e.gustHz = .15f;
    e.bands[0] = {Mode::Band, 2600, .5f, .15f, Mod::Gust, .3f, 2};
    e.bands[1] = {Mode::High, 7000, .6f, .07f, Mod::Gust, .3f, 0};
    e.streams[0] = {GrainKind::Tick, 40, 66, 5, 28, .62f, 2.2f, 3.0f, Mod::Gust};
    e.streams[1] = {GrainKind::Tick, 48, 98, 7, 5, .26f, 2.8f, 1.2f, Mod::Gust};
    return e;
}
constexpr Element thunder() {
    Element e; e.name = "THUNDER"; e.gain = 2.40f; e.every = 9; e.gustHz = .5f; e.flutterHz = 5;
    e.strikeAttack = .02f; e.strikeDecay = 3.4f;
    e.bands[0] = {Mode::Low, 66, .8f, .80f, Mod::Roll, 1, 3};
    e.bands[1] = {Mode::Band, 135, .9f, .50f, Mod::Roll, 1, 5};
    e.bands[2] = {Mode::Low, 300, .7f, .28f, Mod::Roll, 1, 18};
    e.bands[3] = {Mode::High, 3500, .6f, .005f, Mod::Gust, .3f, 0}; // the rain it comes with
    e.streams[0] = {GrainKind::Tick, 0, 86, 14, 34, .85f, 1.2f, .6f};
    e.streams[1] = {GrainKind::Tick, 0, 47, 8, 170, .80f, 1.4f, 1.8f};
    e.bursts[0] = {0, 0, 230, 90, 1.2f, 4, true};
    e.bursts[1] = {0, 240, 55, 260, .7f, -7};
    e.bursts[2] = {1, 60, 17, 1100, .9f, 0, true};
    e.bursts[3] = {1, 1300, 10, 1700, .7f, -9};
    return e;
}
constexpr Element sea() {
    Element e; e.name = "SEA"; e.gain = 2.00f; e.wave = 8.5f; e.gustHz = .12f; e.fall = -5;
    e.bands[0] = {Mode::Low, 170, .7f, .60f, Mod::Build, .85f, 7};
    e.bands[1] = {Mode::Band, 560, .45f, .62f, Mod::Crash, .92f, 10, .7f};
    e.bands[2] = {Mode::Band, 1700, .5f, .40f, Mod::Crash, .97f, 8, .7f};
    e.bands[3] = {Mode::High, 3000, .6f, .30f, Mod::Wash, .95f, 9};
    e.streams[0] = {GrainKind::Bubble, 45, 97, 8, .8f, .07f, 1.8f, .12f, Mod::Wash};
    e.streams[1] = {GrainKind::Tick, 28, 88, 7, 9, .10f, 2.4f, 2.0f, Mod::Wash}; // pebbles in the undertow
    return e;
}
constexpr Element stream() {
    Element e; e.name = "STREAM"; e.gain = 1.70f; e.gustHz = .5f;
    e.bands[0] = {Mode::Band, 1150, .4f, .10f, Mod::Gust, .4f, 3};
    e.bands[1] = {Mode::High, 4200, .6f, .035f, Mod::Gust2, .5f, 0};
    e.streams[0] = {GrainKind::Bubble, 80, 82, 8, 1, .20f, 2.0f, .14f, Mod::Gust};
    e.streams[1] = {GrainKind::Bubble, 14, 68, 6, .9f, .26f, 1.8f, .20f, Mod::Gust2};
    return e;
}
constexpr Element drips() { // drops into still water: the playable one
    Element e; e.name = "DRIPS"; e.gain = 1.40f; e.follow = 1; e.every = 1.1f; e.regular = .25f;
    e.streams[0] = {GrainKind::Bubble, 0, 84, 5, 1.5f, .62f, .5f, .13f};
    e.streams[1] = {GrainKind::Bubble, 0, 96, 6, 1.2f, .22f, 1.6f, .16f};
    e.streams[2] = {GrainKind::Tick, 0, 106, 5, 4, .22f, 1.0f, 1.0f};
    e.bursts[0] = {0, 7, 0, 1, 1, 0, true};
    e.bursts[1] = {2, 0, 0, 1, 1, 0, true};
    e.bursts[2] = {1, 95, 14, 110, .8f, 0};
    return e;
}
constexpr Element underwater() {
    Element e; e.name = "UNDERWATER"; e.gain = 0.75f; e.every = 3.2f; e.gustHz = .2f; e.fall = -5;
    e.bands[0] = {Mode::Low, 230, .8f, .55f, Mod::Gust, .5f, 5};
    e.bands[1] = {Mode::Band, 390, 5, .34f, Mod::Gust2, .7f, 6, 1};
    e.bands[2] = {Mode::Band, 88, 3, .45f, Mod::Gust, .6f, 3, .8f};
    e.streams[0] = {GrainKind::Bubble, 3, 63, 6, .7f, .22f, 1.6f, .30f, Mod::Gust};
    e.streams[1] = {GrainKind::Bubble, 0, 58, 5, .6f, .40f, 1.0f, .38f};
    e.bursts[0] = {1, 0, 26, 330, 1, 0, true};
    e.bursts[1] = {1, 420, 18, 260, .7f, 7};
    return e;
}
constexpr Element fire() {
    Element e; e.name = "FIRE"; e.gain = 1.50f; e.every = 1.5f; e.gustHz = .5f; e.flutterHz = 10;
    e.bands[0] = {Mode::Low, 135, .8f, .24f, Mod::Flutter, .8f, 6};
    e.bands[1] = {Mode::Band, 460, .6f, .19f, Mod::Flutter, .7f, 6, .6f};
    e.bands[2] = {Mode::High, 3600, .6f, .10f, Mod::Gust, .6f, 4};
    e.streams[0] = {GrainKind::Tick, 34, 98, 10, 4.5f, .85f, 4.5f, 1.2f, Mod::Gust};
    e.streams[1] = {GrainKind::Ping, 3, 84, 8, 16, .30f, 2.2f, 0};
    e.streams[2] = {GrainKind::Tick, 0, 96, 9, 5, .70f, 2.4f, 1.3f};
    e.bursts[0] = {2, 0, 110, 55, 1, 0, true};
    e.bursts[1] = {2, 130, 60, 60, .6f, 4};
    return e;
}
constexpr Element lava() {
    Element e; e.name = "LAVA"; e.gain = 1.20f; e.every = 2.4f; e.gustHz = .3f; e.fall = -4;
    e.bands[0] = {Mode::Low, 72, .8f, .60f, Mod::Gust, .5f, 3};
    e.bands[1] = {Mode::Band, 165, 2, .28f, Mod::Gust2, .7f, 5, .8f};
    e.bands[2] = {Mode::High, 3000, .6f, .035f, Mod::Gust2, 1.2f, 5};
    e.streams[0] = {GrainKind::Bubble, 3.2f, 45, 5, .30f, .50f, 1.3f, .55f};
    e.streams[1] = {GrainKind::Tick, 2.2f, 57, 5, 55, .55f, 1.6f, 2.5f};
    e.streams[2] = {GrainKind::Tick, 0, 98, 8, 30, .20f, 1.5f, .7f};
    e.bursts[0] = {0, 0, 9, 260, 1, -3, true};
    e.bursts[1] = {2, 60, 40, 180, .8f, 0};
    return e;
}
constexpr Element quake() {
    Element e; e.name = "QUAKE"; e.gain = 0.80f; e.every = 4; e.gustHz = .5f; e.flutterHz = 6; e.fall = -5;
    e.strikeAttack = .08f; e.strikeDecay = 1.8f;
    e.bands[0] = {Mode::Low, 42, .9f, .9f, Mod::Flutter, .8f, 6};
    e.bands[1] = {Mode::Band, 88, 1.2f, .55f, Mod::Gust, 1.0f, 6, .7f};
    e.bands[2] = {Mode::Band, 270, .6f, .30f, Mod::Roll, .85f, 6};
    e.streams[0] = {GrainKind::Ping, 20, 82, 12, 26, .22f, 2.4f, 0, Mod::Flutter};
    e.streams[1] = {GrainKind::Tick, 5, 62, 9, 45, .45f, 2.4f, 1.0f, Mod::Gust};
    e.bursts[0] = {1, 0, 30, 380, 1, -4, true};
    e.bursts[1] = {0, 80, 60, 500, 1, 0};
    return e;
}
constexpr Element rockslide() {
    Element e; e.name = "ROCKSLIDE"; e.gain = 2.00f; e.every = 1.3f; e.gustHz = .5f;
    e.bands[0] = {Mode::Band, 310, .5f, .22f, Mod::Gust, .6f, 4};
    e.bands[1] = {Mode::Band, 2300, .5f, .09f, Mod::Gust, .6f, 3};
    e.streams[0] = {GrainKind::Ping, 40, 80, 9, 34, .32f, 2.4f, 0, Mod::Gust};
    e.streams[1] = {GrainKind::Tick, 8, 47, 6, 80, .75f, 1.8f, 1.5f, Mod::Gust};
    e.streams[2] = {GrainKind::Tick, 60, 96, 9, 6, .24f, 2.6f, 1.0f, Mod::Gust};
    e.bursts[0] = {1, 0, 12, 260, 1.2f, 0, true}; // a boulder: thuds that come ever closer together
    e.bursts[1] = {0, 10, 90, 220, 1.2f, -5, true};
    return e;
}
constexpr Element ice() {
    Element e; e.name = "ICE"; e.gain = 1.50f; e.every = 2.2f; e.gustHz = .3f; e.follow = 0;
    e.bands[0] = {Mode::Band, 140, 5, .16f, Mod::Gust, 1.0f, 6, 1};
    e.bands[1] = {Mode::Band, 230, 8, .10f, Mod::Gust2, 1.2f, 8, 1};
    e.streams[0] = {GrainKind::Chirp, .5f, 104, 5, 190, .42f, 1.4f, 40};
    e.streams[1] = {GrainKind::Ping, 7, 100, 9, 14, .24f, 2.6f, 0};
    e.streams[2] = {GrainKind::Tick, 0, 95, 11, 7, .60f, 2.0f, 1.0f};
    e.bursts[0] = {0, 0, 7, 160, 1.2f, 4, true};
    e.bursts[1] = {2, 0, 220, 45, 1, 0, true};
    e.bursts[2] = {1, 60, 60, 160, 1, 0};
    return e;
}
constexpr Element avalanche() {
    Element e; e.name = "AVALANCHE"; e.gain = 1.30f; e.every = 8; e.gustHz = .5f; e.flutterHz = 5; e.fall = -4;
    e.strikeAttack = 2.4f; e.strikeDecay = 2.8f;
    e.bands[0] = {Mode::Low, 82, .8f, 1.0f, Mod::Roll, .95f, 7};
    e.bands[1] = {Mode::Band, 340, .5f, .60f, Mod::Roll, .97f, 10};
    e.bands[2] = {Mode::High, 2700, .6f, .40f, Mod::Strike, .985f, 9};
    e.streams[0] = {GrainKind::Tick, 14, 48, 6, 90, .60f, 1.8f, 1.2f, Mod::Strike};
    e.streams[1] = {GrainKind::Tick, 50, 88, 10, 9, .25f, 2.4f, .8f, Mod::Strike};
    e.bursts[0] = {0, 200, 14, 2200, 1, 0};
    e.bursts[1] = {1, 0, 160, 60, 1.6f, -8, true}; // the slab lets go
    return e;
}
constexpr Element glass() {
    Element e; e.name = "GLASS"; e.gain = 1.40f; e.every = 3.4f; e.follow = 0;
    e.streams[0] = {GrainKind::Ping, 4, 108, 8, 280, .24f, 1.8f, 0};
    e.streams[1] = {GrainKind::Ping, 0, 100, 9, 210, .34f, 1.3f, 0};
    e.streams[2] = {GrainKind::Tick, 0, 104, 9, 5, .75f, 1.6f, .9f};
    e.bursts[0] = {2, 0, 420, 32, 1, 0, true};
    e.bursts[1] = {1, 0, 620, 65, 1, 0, true};
    e.bursts[2] = {0, 60, 130, 330, 1.2f, 0};
    e.bursts[3] = {1, 330, 60, 170, .7f, 5, true}; // shards reach the floor
    e.last = {0, 0, 40, 120, .8f, 0, true};
    return e;
}
constexpr Element snow() { // steps on cold snow: the crunch has a squeak in it
    Element e; e.name = "SNOW STEPS"; e.gain = 2.80f; e.every = .62f; e.regular = .93f; e.flutterHz = 60;
    e.strikeAttack = .035f; e.strikeDecay = .16f;
    e.bands[0] = {Mode::Band, 1500, .7f, .34f, Mod::Strike, 1, 5};
    e.bands[1] = {Mode::Band, 640, 2.5f, .26f, Mod::Strike, 1, 7, .8f};
    e.bands[2] = {Mode::High, 4500, .6f, .10f, Mod::Strike, 1, 0};
    e.streams[0] = {GrainKind::Tick, 0, 92, 7, 7, .50f, 2.0f, 1.4f};
    e.bursts[0] = {0, 0, 190, 60, 1, -3};
    e.bursts[1] = {0, 130, 230, 70, .8f, 3};
    return e;
}
constexpr Element gravel() {
    Element e; e.name = "GRAVEL"; e.gain = 2.60f; e.every = .55f; e.regular = .93f;
    e.strikeAttack = .012f; e.strikeDecay = .12f;
    e.bands[0] = {Mode::Band, 2700, .6f, .16f, Mod::Strike, 1, 4};
    e.bands[1] = {Mode::Low, 170, .8f, .20f, Mod::Strike, 1, 0};
    e.streams[0] = {GrainKind::Ping, 0, 94, 8, 11, .32f, 1.8f, 0};
    e.streams[1] = {GrainKind::Tick, 0, 97, 7, 6, .50f, 2.0f, 1.2f};
    e.bursts[0] = {0, 0, 170, 45, 1, -2, true};
    e.bursts[1] = {1, 5, 190, 50, 1, 0};
    e.bursts[2] = {0, 150, 180, 55, .8f, 2};
    e.bursts[3] = {1, 155, 170, 60, .7f, 0};
    return e;
}
constexpr Element door() { // stick-slip friction in a hinge, a wooden panel as the soundboard
    Element e; e.name = "DOOR"; e.gain = 0.45f; e.follow = 1; e.gustHz = .8f;
    e.pulseNote = 46; e.pulseWander = 24; e.pulseMs = .35f; e.pulseJitter = .10f; e.pulseGate = 1;
    e.bands[0] = {Mode::Band, 330, 7, .42f, Mod::Gust, .5f, 0, 0, 1};
    e.bands[1] = {Mode::Band, 760, 10, .55f, Mod::Gust2, .5f, 1, 0, 1};
    e.bands[2] = {Mode::Band, 1480, 12, .45f, Mod::Gust, .6f, 1, 0, 1};
    e.bands[3] = {Mode::Band, 2850, 10, .30f, Mod::Gust2, .7f, 1, 0, 1};
    e.streams[0] = {GrainKind::Tick, 0, 45, 3, 90, .9f, .5f, 3.0f};
    e.streams[1] = {GrainKind::Tick, 0, 90, 5, 10, .5f, 1.0f, 3.0f};
    e.last = {0, 0, 14, 60, 1, 0, true}; // it falls shut
    e.fall = -9;
    return e;
}
constexpr Element vinyl() {
    Element e; e.name = "VINYL"; e.gain = 2.80f; e.every = 1.8f; e.regular = .97f; e.gustHz = .5f; // one turn at 33 1/3
    e.bands[0] = {Mode::High, 5200, .6f, .070f, Mod::Gust, .2f, 0};
    e.bands[1] = {Mode::Low, 48, .9f, .035f, Mod::Gust, .4f, 2};
    e.bands[2] = {Mode::Band, 1900, .5f, .035f, Mod::Gust2, .3f, 0};
    e.streams[0] = {GrainKind::Tick, 34, 106, 8, 1.5f, .42f, 4.5f, .8f, Mod::Gust};
    e.streams[1] = {GrainKind::Tick, 1.6f, 86, 7, 6, .75f, 1.8f, 1.0f};
    e.bursts[0] = {1, 0, 0, 1, .7f, 0, true};
    return e;
}
constexpr Element sparks() {
    Element e; e.name = "SPARKS"; e.gain = 2.30f; e.every = .55f; e.gustHz = 1.2f;
    e.pulseNote = 43.35f; e.pulseWander = .2f; e.pulseMs = .25f; e.pulseJitter = .02f; // 100 Hz: twice the mains
    e.strikeAttack = .002f; e.strikeDecay = .12f;
    e.bands[0] = {Mode::Band, 3100, .7f, .42f, Mod::Strike, .97f, 5, 0, .8f};
    e.bands[1] = {Mode::High, 5500, .6f, .30f, Mod::Strike, .98f, 0, 0, .6f};
    e.bands[2] = {Mode::Band, 200, 6, .003f, Mod::Gust, .3f, 0, 0, 1};
    e.streams[0] = {GrainKind::Tick, 26, 106, 8, 2.5f, .60f, 3.0f, .9f, Mod::Gust};
    e.streams[1] = {GrainKind::Chirp, 0, 112, 6, 40, .30f, 1.4f, 30};
    e.bursts[0] = {0, 0, 260, 60, 1, 0, true};
    e.bursts[1] = {1, 0, 30, 60, 1, 0};
    return e;
}
constexpr Element tesla() { // a coil that plays the key: the spark repeats at the note
    Element e; e.name = "TESLA COIL"; e.gain = 1.20f; e.follow = 1; e.gustHz = 2.5f;
    e.pulseNote = 45; e.pulseWander = 5; e.pulseMs = .9f; e.pulseJitter = .012f;
    e.bands[0] = {Mode::Band, 1300, .6f, .45f, Mod::Gust, .25f, 3, 0, 1};
    e.bands[1] = {Mode::Band, 3600, .8f, .50f, Mod::Gust, .30f, 5, 0, .85f};
    e.bands[2] = {Mode::High, 6000, .6f, .26f, Mod::Gust2, .40f, 0, 0, .7f};
    e.streams[0] = {GrainKind::Tick, 45, 110, 7, 3, .30f, 2.6f, .8f, Mod::Gust};
    e.streams[1] = {GrainKind::Chirp, 0, 114, 5, 60, .4f, 1.0f, 36};
    e.last = {0, 0, 300, 25, 1.2f, 0, true};
    return e;
}

constexpr Element kAtlas[] = {wind(), trees(), leaves(), tinRoof(), window(), umbrella(), thunder(), sea(),
                              stream(), drips(), underwater(), fire(), lava(), quake(), rockslide(), ice(),
                              avalanche(), glass(), snow(), gravel(), door(), vinyl(), sparks(), tesla()};
constexpr unsigned kElementCount = sizeof(kAtlas) / sizeof(kAtlas[0]);

enum ElementId : unsigned {
    Wind, Trees, Rain, TinRoof, Window, Umbrella, Thunder, Sea, Stream_, Drips, Underwater, Fire,
    Lava, Quake, Rockslide, Ice, Avalanche, Glass, SnowSteps, Gravel, Door, Vinyl, Sparks, TeslaCoil
};

struct Chord { const char* name; unsigned count; std::uint8_t semis[7]; };
constexpr Chord kChords[] = {
    {"NOTE", 1, {0}},          {"FIFTH", 2, {0, 7}},          {"MAJOR", 3, {0, 4, 7}},      {"MINOR", 3, {0, 3, 7}},
    {"SUS", 3, {0, 5, 7}},     {"MAJ 7", 4, {0, 4, 7, 11}},   {"MIN 7", 4, {0, 3, 7, 10}},  {"MIN 9", 5, {0, 2, 3, 7, 10}},
    {"PENTA", 5, {0, 2, 4, 7, 9}}, {"MIN PENTA", 5, {0, 3, 5, 7, 10}}, {"WHOLE", 6, {0, 2, 4, 6, 8, 10}},
    {"MAJOR SC", 7, {0, 2, 4, 5, 7, 9, 11}}};
constexpr unsigned kChordCount = sizeof(kChords) / sizeof(kChords[0]);

} // namespace zero::elements
