// ZERO-OS — BEATBOX kit data: which sound a key plays and the patch of every
// sound in every kit. Plain data in code form; built on the stack at note-on.
#pragma once

#include "dsp/drum_voice.h"
#include "engines/beatbox_engine.h"

#include <cstdint>

namespace zero::beatbox {

enum class Sound : std::uint8_t {
    Kick, KickB, Bass, Rim, Snare, SnareB, Clap, HatClosed, HatPedal, HatOpen, Crash, China, Splash, Ride, RideBell,
    Tom, Conga, CongaMute, Timbale, Cowbell, Agogo, Tambourine, Cabasa, Maracas, Shaker, Vibraslap, Whistle, Guiro,
    Clave, Block, Cuica, Triangle, Zap, Slap, Scratch, Stick, Tick, Bell, BellTree, Castanet
};

struct KeySlot {
    Sound sound;
    std::int8_t semis;  // transposition of the patch
    std::int8_t pan;    // -100..100
    std::uint8_t choke; // keys of one group cut each other, 0 = none
};

constexpr std::uint8_t kChokeHat = 1, kChokeKick = 2, kChokeWhistle = 3, kChokeGuiro = 4, kChokeCuica = 5, kChokeTriangle = 6,
                       kChokeSurdo = 7;
constexpr int kFirstKitKey = 27, kLastKitKey = 87;

// Keys 27..87.
inline constexpr KeySlot kKeys[kLastKitKey - kFirstKitKey + 1] = {
    {Sound::Zap, 0, 0, 0},                    // 27 high Q
    {Sound::Slap, 0, 15, 0},                  // 28 slap
    {Sound::Scratch, 0, -10, 0},              // 29 scratch push
    {Sound::Scratch, -7, 10, 0},              // 30 scratch pull
    {Sound::Stick, 0, 20, 0},                 // 31 sticks
    {Sound::Tick, 0, 0, 0},                   // 32 square click
    {Sound::Tick, 7, 0, 0},                   // 33 metronome click
    {Sound::Bell, 0, 0, 0},                   // 34 metronome bell
    {Sound::KickB, 0, 0, kChokeKick},         // 35 kick 2
    {Sound::Kick, 0, 0, kChokeKick},          // 36 kick 1
    {Sound::Rim, 0, 18, 0},                   // 37 rim
    {Sound::Snare, 0, 0, 0},                  // 38 snare
    {Sound::Clap, 0, -5, 0},                  // 39 clap
    {Sound::SnareB, 0, 0, 0},                 // 40 snare 2
    {Sound::Tom, -9, -60, 0},                 // 41 toms, low to high
    {Sound::HatClosed, 0, 25, kChokeHat},     // 42 closed hat
    {Sound::Tom, -6, -40, 0},                 // 43
    {Sound::HatPedal, 0, 25, kChokeHat},      // 44 pedal hat
    {Sound::Tom, -3, -20, 0},                 // 45
    {Sound::HatOpen, 0, 25, kChokeHat},       // 46 open hat
    {Sound::Tom, 0, 10, 0},                   // 47
    {Sound::Tom, 4, 35, 0},                   // 48
    {Sound::Crash, 0, -45, 0},                // 49 crash 1
    {Sound::Tom, 8, 60, 0},                   // 50
    {Sound::Ride, 0, 45, 0},                  // 51 ride
    {Sound::China, 0, 55, 0},                 // 52 china
    {Sound::RideBell, 0, 45, 0},              // 53 ride bell
    {Sound::Tambourine, 0, -25, 0},           // 54 tambourine
    {Sound::Splash, 0, -30, 0},               // 55 splash
    {Sound::Cowbell, 0, 15, 0},               // 56 cowbell
    {Sound::Crash, 3, 40, 0},                 // 57 crash 2
    {Sound::Vibraslap, 0, -35, 0},            // 58 vibraslap
    {Sound::Ride, 3, -45, 0},                 // 59 ride 2
    {Sound::Conga, 12, 40, 0},                // 60 high bongo
    {Sound::Conga, 7, 25, 0},                 // 61 low bongo
    {Sound::CongaMute, 3, -40, 0},            // 62 muted conga
    {Sound::Conga, 2, -40, 0},                // 63 open conga
    {Sound::Conga, -4, -20, 0},               // 64 low conga
    {Sound::Timbale, 5, 35, 0},               // 65 timbales
    {Sound::Timbale, 0, 15, 0},               // 66
    {Sound::Agogo, 5, -30, 0},                // 67 agogos
    {Sound::Agogo, 0, -30, 0},                // 68
    {Sound::Cabasa, 0, 40, 0},                // 69 cabasa
    {Sound::Maracas, 0, -45, 0},              // 70 maracas
    {Sound::Whistle, 0, 0, kChokeWhistle},    // 71 short whistle
    {Sound::Whistle, -1, 0, kChokeWhistle},   // 72 long whistle (longer: see the engine)
    {Sound::Guiro, 0, 30, kChokeGuiro},       // 73 short guiro
    {Sound::Guiro, -2, 30, kChokeGuiro},      // 74 long guiro
    {Sound::Clave, 0, 25, 0},                 // 75 claves
    {Sound::Block, 5, -25, 0},                // 76 wood blocks
    {Sound::Block, 0, -25, 0},                // 77
    {Sound::Cuica, 5, 20, kChokeCuica},       // 78 cuica
    {Sound::Cuica, 0, 20, kChokeCuica},       // 79
    {Sound::Triangle, 0, -50, kChokeTriangle},// 80 muted triangle
    {Sound::Triangle, 0, -50, kChokeTriangle},// 81 open triangle
    {Sound::Shaker, 0, 45, 0},                // 82 shaker
    {Sound::BellTree, 5, -40, 0},             // 83 jingle bells
    {Sound::BellTree, 0, 0, 0},               // 84 bell tree
    {Sound::Castanet, 0, 30, 0},              // 85 castanets
    {Sound::Tom, -16, 0, kChokeSurdo},        // 86 muted surdo
    {Sound::Tom, -16, 0, kChokeSurdo},        // 87 open surdo
};

// Sounds shared by all kits (each kit bends them with its own dirt and pitch).
inline dsp::DrumPatch commonPatch(Sound s) {
    using dsp::DrumSource;
    dsp::DrumPatch p;
    switch (s) {
    case Sound::Tom: return p.body(118, 0.95f, 0.42f, 0.006f).second(1.51f, 0.16f, 0.12f).sweep(7, 0.018f, 2.5f, 0.09f)
                          .noise(DrumSource::Noise, 700, 0.1f, 0, 0.16f, 0.22f).beater(0.39f, 3000, 0.008f).out(0.64f, 0, 0.12f);
    case Sound::Conga: return p.body(208, 0.9f, 0.24f, 0.002f).second(1.62f, 0.14f, 0.05f).sweep(4, 0.008f, 0.8f, 0.05f)
                          .beater(0.50f, 3800, 0.0064f).out(0.58f, 0, 0.08f);
    case Sound::CongaMute: return p.body(232, 0.85f, 0.075f).second(1.7f, 0.25f, 0.03f).sweep(5, 0.006f)
                          .beater(0.66f, 4500, 0.0064f).out(0.50f, 0, 0.08f);
    case Sound::Timbale: return p.body(262, 0.65f, 0.26f).second(1.594f, 0.42f, 0.2f).sweep(3, 0.01f)
                          .noise(DrumSource::Metal, 2600, 0.45f, 0.4f, 0, 0.12f).bank(420).lowCut(900)
                          .beater(0.55f, 6000, 0.008f).out(0.51f, 0, 0.15f);
    case Sound::Cowbell: return p.noise(DrumSource::Squares, 1050, 0.42f, 1.05f, 0, 0.09f).tail(0.42f, 0, 0.55f).bank(540, 1.4815f)
                          .lowCut(320).beater(0.22f, 5000, 0.0048f).dirt(0.12f).out(0.43f, 0, 0.05f);
    case Sound::Agogo: return p.body(905, 0.42f, 0.42f).second(2.71f, 0.22f, 0.24f)
                          .noise(DrumSource::Squares, 2600, 0.5f, 0.5f, 0, 0.1f).bank(905, 1.72f).lowCut(600)
                          .beater(0.33f, 7000, 0.0048f).out(0.54f, 0, 0.08f);
    case Sound::Tambourine: return p.noise(DrumSource::Metal, 8200, 0.35f, 0.5f, 0, 0.05f).tail(0.35f, 0.42f, 0.22f).bank(870)
                          .lowCut(5200).burst(1, 0.022f).out(2.60f, 0, 0.25f);
    case Sound::Cabasa: return p.noise(DrumSource::Noise, 7600, 0.4f, 0.7f, 0, 0.09f).tail(0, 0.2f, 0.06f).lowCut(4200).fade(0.012f)
                          .out(2.19f, 0, 0.15f);
    case Sound::Maracas: return p.noise(DrumSource::Noise, 6200, 0.35f, 0.6f, 0, 0.045f).tail(0, 0.3f, 0.05f).lowCut(3500).fade(0.004f)
                          .out(1.57f, 0, 0.1f);
    case Sound::Shaker: return p.noise(DrumSource::Noise, 5400, 0.5f, 0.75f, 0, 0.12f).tail(0, 0.16f, 0.12f).lowCut(3000).fade(0.03f)
                          .out(3.13f, 0, 0.15f);
    case Sound::Vibraslap: return p.noise(DrumSource::Squares, 2500, 0.75f, 0.9f, 0, 0.028f).tail(0.06f, 0, 0.6f).bank(1180, 1.9f)
                          .burst(17, 0.034f).lowCut(900).out(0.45f, 0, 0.2f);
    case Sound::Whistle: return p.body(2350, 0.4f, 0.12f, 0.09f).second(1.006f, 0.35f, 0.3f)
                          .noise(DrumSource::Noise, 2500, 0.6f, 0.25f, 0, 0.2f).out(0.39f, 0, 0.1f);
    case Sound::Guiro: return p.noise(DrumSource::Noise, 3300, 0.72f, 0.75f, 0, 0.025f).burst(7, 0.0125f).lowCut(1300).bright(7, 0.08f)
                          .out(0.85f, 0, 0.1f);
    case Sound::Clave: return p.body(2480, 0.85f, 0.055f).second(0.61f, 0.12f, 0.03f).beater(0.28f, 9000, 0.0032f).out(0.50f, 0, 0.08f);
    case Sound::Block: return p.body(790, 0.85f, 0.06f).second(1.72f, 0.4f, 0.035f).sweep(3, 0.004f).beater(0.39f, 6000, 0.0048f)
                          .out(0.45f, 0, 0.08f);
    case Sound::Cuica: return p.body(330, 0.8f, 0.16f, 0.03f).second(1.0f, 0.12f, 0.2f).shape(0.18f, 0.6f).sweep(-9, 0.05f, 0, 0)
                          .noise(DrumSource::Noise, 1800, 0.6f, 0.18f, 0, 0.08f).out(0.49f, 0, 0.08f);
    case Sound::Triangle: return p.body(4180, 0.3f, 1.5f).second(1.618f, 0.26f, 1.1f)
                          .noise(DrumSource::Metal, 9000, 0.6f, 0.25f, 0, 0.15f).tail(0.09f, 0, 0.9f).bank(1650).lowCut(4000)
                          .out(0.54f, 0, 0.15f);
    case Sound::Zap: return p.body(75, 0.9f, 0.2f, 0.01f).sweep(56, 0.035f).shape(0.12f).dirt(0.15f).out(0.58f, 0, 0.1f);
    case Sound::Slap: return p.body(420, 0.5f, 0.06f).sweep(12, 0.006f).noise(DrumSource::Noise, 1900, 0.35f, 0.9f, 0, 0.05f)
                          .tail(0, 0.2f, 0.08f).lowCut(500).beater(0.77f, 7000, 0.0064f).dirt(0.2f).out(0.57f, 0, 0.2f);
    case Sound::Scratch: return p.noise(DrumSource::Noise, 900, 0.82f, 0.9f, 0, 0.13f).bright(26, 0.05f).fade(0.025f).lowCut(500)
                          .dirt(0.25f).out(1.55f, 0, 0.1f);
    case Sound::Stick: return p.body(1450, 0.6f, 0.035f).second(1.83f, 0.45f, 0.025f).beater(0.66f, 9000, 0.0048f).out(0.47f, 0, 0.1f);
    case Sound::Tick: return p.body(1000, 0.8f, 0.03f, 0.008f).shape(0.3f).out(0.49f);
    case Sound::Bell: return p.body(2100, 0.55f, 0.5f).second(2.76f, 0.3f, 0.25f).beater(0.22f, 8000, 0.0032f).out(0.48f);
    case Sound::BellTree: return p.body(3150, 0.22f, 0.7f).second(1.43f, 0.2f, 0.9f)
                          .noise(DrumSource::Metal, 7800, 0.7f, 0.5f, 0, 0.09f).tail(0.12f, 0.05f, 0.6f).bank(1320).lowCut(3500)
                          .burst(5, 0.045f).bright(-10, 0.12f).out(0.64f, 0, 0.35f);
    case Sound::Castanet: return p.body(1180, 0.6f, 0.03f).second(1.47f, 0.4f, 0.028f)
                          .noise(DrumSource::Noise, 2600, 0.5f, 0.7f, 0, 0.018f).burst(2, 0.024f).lowCut(900)
                          .beater(0.44f, 8000, 0.0032f).out(0.47f, 0, 0.12f);
    default: return p.body(200, 0.8f, 0.1f);
    }
}

// The sounds that make a kit. Anything a kit does not list falls back to
// commonPatch().
inline bool kitPatch(BeatboxEngine::Kit kit, Sound s, dsp::DrumPatch& p) {
    using dsp::DrumSource;
    using Kit = BeatboxEngine::Kit;
    // Long and playable whatever the kit: the chromatic bass.
    if (s == Sound::Bass) {
        p.body(32.7032f, 1.0f, 2.4f, 0.09f).sweep(15, 0.006f, 2, 0.03f).beater(0.50f, 3200, 0.008f).dirt(0.22f, 5000).out(1.0f);
        if (kit == Kit::Hard) p.dirt(0.75f, 3200);
        if (kit == Kit::K909 || kit == Kit::Rhythm) p.t60 = 1.2f;
        if (kit == Kit::Fm) p.second(2.0f, 0.5f, 0.35f).shape(0, 0.5f);
        return true;
    }
    switch (kit) {
    case Kit::K808:
        switch (s) {
        case Sound::Kick: p.body(49.5f, 1.0f, 1.25f, 0.012f).sweep(13, 0.0055f, 1.6f, 0.045f).beater(0.75f, 2600, 0.012f).dirt(0.1f, 7000).out(0.90f); return true;
        case Sound::KickB: p.body(58, 1.0f, 0.5f, 0.01f).sweep(15, 0.006f, 2, 0.04f).beater(0.98f, 3600, 0.012f).dirt(0.15f, 7000).out(0.80f); return true;
        case Sound::Snare: p.body(178, 0.62f, 0.17f).second(1.86f, 0.42f, 0.11f).sweep(3, 0.006f)
                               .noise(DrumSource::Noise, 1785, 0.1f, 1.04f, 0, 0.121f).tail(0.24f, 0.52f, 0.288f).lowCut(900)
                               .beater(0.50f, 5000, 0.0064f).dirt(0.08f, 11000).out(0.69f, 0, 0.12f); return true;
        case Sound::SnareB: p.body(205, 0.55f, 0.11f).second(1.86f, 0.45f, 0.08f).sweep(4, 0.006f)
                               .noise(DrumSource::Noise, 2720, 0.1f, 1.50f, 0, 0.0945f).tail(0.24f, 0.62f, 0.192f).lowCut(1400)
                               .beater(0.55f, 6500, 0.0064f).dirt(0.12f, 11000).out(0.78f, 0, 0.12f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1080, 0.55f, 1.15f, 0, 0.05f).tail(0.32f, 0.07f, 0.34f).lowCut(480).burst(3, 0.0105f)
                               .out(1.54f, 0, 0.35f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Metal, 7600, 0.25f, 0.87f, 0, 0.05f).tail(0, 0.34f, 0.07f).lowCut(6000).out(6.64f, 0, 0.12f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Metal, 7000, 0.25f, 0.80f, 0, 0.08f).tail(0, 0.25f, 0.11f).lowCut(5600).out(5.10f, 0, 0.12f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Metal, 7600, 0.25f, 0.65f, 0, 0.16f).tail(0.28f, 0.28f, 0.52f).lowCut(5800).out(4.11f, 0, 0.16f); return true;
        case Sound::Crash: p.noise(DrumSource::Metal, 4300, 0.35f, 0.69f, 0, 0.5f).tail(0.42f, 0.23f, 2.1f).bank(272).lowCut(2600).bright(5, 0.12f).out(2.60f, 0, 0.5f); return true;
        case Sound::Ride: p.noise(DrumSource::Metal, 6200, 0.45f, 0.50f, 0, 0.12f).tail(0.25f, 0.14f, 1.2f).bank(318).lowCut(4600).out(3.02f, 0, 0.3f); return true;
        case Sound::Rim: p.body(1690, 0.62f, 0.035f).second(0.272f, 0.6f, 0.03f).beater(0.55f, 9000, 0.0032f).dirt(0.25f).out(0.58f); return true;
        case Sound::Tom: p.body(112, 1.0f, 0.5f, 0.004f).sweep(4, 0.012f, 1.5f, 0.09f).noise(DrumSource::Noise, 520, 0.05f, 0, 0.12f, 0.34f)
                               .beater(0.28f, 2200, 0.008f).out(0.64f, 0, 0.1f); return true;
        default: return false;
        }
    case Kit::K909:
        switch (s) {
        case Sound::Kick: p.body(51, 1.0f, 0.42f, 0.045f).sweep(25, 0.0085f, 8, 0.036f).shape(-0.05f).beater(1.27f, 5200, 0.0144f).dirt(0.3f, 7500).out(0.85f); return true;
        case Sound::KickB: p.body(47, 1.0f, 0.7f, 0.05f).sweep(22, 0.012f, 7, 0.05f).beater(0.83f, 3600, 0.0144f).dirt(0.38f, 5500).out(0.82f); return true;
        case Sound::Snare: p.body(172, 0.78f, 0.13f, 0.004f).second(1.63f, 0.42f, 0.075f).sweep(9, 0.009f)
                               .noise(DrumSource::Noise, 2890, 0.08f, 1.66f, 0.1f, 0.135f).tail(0.52f, 0.50f, 0.288f).lowCut(1000)
                               .beater(0.55f, 7500, 0.0064f).dirt(0.2f, 14000).out(0.65f, 0, 0.12f); return true;
        case Sound::SnareB: p.body(208, 0.75f, 0.1f, 0.003f).second(1.63f, 0.42f, 0.06f).sweep(10, 0.008f)
                               .noise(DrumSource::Noise, 3910, 0.08f, 1.80f, 0, 0.108f).tail(0.38f, 0.62f, 0.18f).lowCut(1600)
                               .beater(0.66f, 9000, 0.0064f).dirt(0.24f, 15000).out(0.69f, 0, 0.12f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1250, 0.45f, 1.1f, 0, 0.04f).tail(0.34f, 0.13f, 0.26f).lowCut(620).burst(3, 0.0092f)
                               .dirt(0.12f).out(1.42f, 0, 0.4f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Dense, 9000, 0.22f, 0.80f, 0, 0.045f).tail(0, 0.32f, 0.06f).bank(388).lowCut(6800).out(2.57f, 0, 0.12f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Dense, 8200, 0.22f, 0.72f, 0, 0.07f).tail(0, 0.25f, 0.09f).bank(388).lowCut(6000).out(1.95f, 0, 0.12f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Dense, 8800, 0.25f, 0.58f, 0, 0.14f).tail(0.28f, 0.27f, 0.42f).bank(388).lowCut(6200).out(1.64f, 0, 0.16f); return true;
        case Sound::Crash: p.noise(DrumSource::Dense, 5600, 0.2f, 0.62f, 0, 0.35f).tail(0.42f, 0.19f, 1.9f).bank(431).lowCut(3000).bright(6, 0.1f).out(1.52f, 0, 0.55f); return true;
        case Sound::Ride: p.body(3120, 0.1f, 0.5f).second(1.483f, 0.07f, 0.4f)
                               .noise(DrumSource::Dense, 7400, 0.3f, 0.56f, 0, 0.06f).tail(0.17f, 0.12f, 1.1f).bank(517).lowCut(4800).out(1.26f, 0, 0.3f); return true;
        case Sound::Rim: p.body(1120, 0.7f, 0.03f).second(0.46f, 0.55f, 0.028f).beater(0.66f, 11000, 0.0032f).dirt(0.3f).out(0.54f); return true;
        case Sound::Tom: p.body(118, 1.0f, 0.36f, 0.01f).second(1.5f, 0.2f, 0.12f).sweep(12, 0.012f, 4, 0.06f).noise(DrumSource::Noise, 1400, 0.05f, 0, 0.12f, 0.12f)
                               .beater(0.55f, 4200, 0.008f).dirt(0.15f).out(0.62f, 0, 0.1f); return true;
        default: return false;
        }
    case Kit::Hard:
        switch (s) {
        case Sound::Kick: p.body(48, 1.0f, 0.62f, 0.07f).sweep(30, 0.0095f, 13, 0.042f).shape(0.06f).beater(1.50f, 7000, 0.0168f).dirt(0.85f, 4600).out(0.73f); return true;
        case Sound::KickB: p.body(44, 1.0f, 1.0f, 0.1f).second(1.007f, 0.3f, 0.7f).sweep(34, 0.014f, 15, 0.06f).shape(0.12f).beater(1.50f, 5000, 0.024f).dirt(1.0f, 3000).out(0.71f); return true;
        case Sound::Snare: p.body(192, 0.85f, 0.15f, 0.01f).second(1.41f, 0.8f, 0.08f).shape(0.1f, 0.25f).sweep(13, 0.01f)
                               .noise(DrumSource::Noise, 2295, 0.2f, 2.54f, 0.15f, 0.162f).tail(0.96f, 0.56f, 0.312f).lowCut(700)
                               .beater(0.88f, 9000, 0.008f).dirt(0.55f, 11000).out(0.28f, 0, 0.18f); return true;
        case Sound::SnareB: p.body(260, 0.7f, 0.09f).second(2.31f, 0.7f, 0.06f).shape(0.1f, 0.5f).sweep(18, 0.008f)
                               .noise(DrumSource::Dense, 3315, 0.25f, 2.70f, 0, 0.121f).tail(0.64f, 0.62f, 0.24f).bank(610).lowCut(1200)
                               .beater(0.88f, 9000, 0.008f).dirt(0.6f, 12000).out(0.61f, 0, 0.18f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1500, 0.5f, 1.2f, 0, 0.045f).tail(0.45f, 0.18f, 0.3f).lowCut(700).burst(4, 0.0085f)
                               .dirt(0.6f, 10000).out(0.64f, 0, 0.45f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Dense, 8000, 0.35f, 1.01f, 0, 0.04f).tail(0, 0.32f, 0.055f).bank(520).lowCut(5200).dirt(0.45f).out(0.86f, 0, 0.15f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Dense, 7000, 0.35f, 1.01f, 0, 0.06f).tail(0, 0.27f, 0.08f).bank(520).lowCut(4600).dirt(0.45f).out(0.50f, 0, 0.15f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Dense, 7600, 0.35f, 0.87f, 0, 0.15f).tail(0.42f, 0.27f, 0.38f).bank(520).lowCut(4800).dirt(0.45f).out(0.51f, 0, 0.2f); return true;
        case Sound::Crash: p.noise(DrumSource::Dense, 4600, 0.35f, 1.00f, 0, 0.3f).tail(0.63f, 0.18f, 1.7f).bank(353).lowCut(1900).bright(8, 0.08f).dirt(0.4f).out(0.60f, 0, 0.55f); return true;
        case Sound::Ride: p.body(2210, 0.2f, 0.5f).second(1.79f, 0.5f, 0.3f).shape(0, 0.35f)
                               .noise(DrumSource::Dense, 6400, 0.4f, 0.50f, 0, 0.08f).tail(0.17f, 0.09f, 0.9f).bank(640).lowCut(3800).dirt(0.3f).out(0.62f, 0, 0.3f); return true;
        case Sound::Rim: p.body(940, 0.8f, 0.04f).second(1.73f, 0.8f, 0.03f).shape(0, 0.4f).beater(0.99f, 12000, 0.0048f).dirt(0.6f).out(0.36f); return true;
        case Sound::Tom: p.body(104, 1.0f, 0.4f, 0.02f).second(1.38f, 0.8f, 0.12f).shape(0.05f, 0.3f).sweep(19, 0.014f, 6, 0.07f)
                               .noise(DrumSource::Noise, 1600, 0.1f, 0.12f, 0.15f, 0.14f).beater(0.88f, 5200, 0.0096f).dirt(0.6f, 7000).out(0.57f, 0, 0.12f); return true;
        default: return false;
        }
    case Kit::LoFi:
        switch (s) {
        case Sound::Kick: p.body(61, 1.0f, 0.3f, 0.03f).second(2.1f, 0.18f, 0.06f).sweep(13, 0.008f, 3, 0.05f).beater(1.05f, 3200, 0.0168f).dirt(0.28f, 3800).out(0.81f); return true;
        case Sound::KickB: p.body(72, 1.0f, 0.2f, 0.02f).second(1.8f, 0.25f, 0.05f).sweep(12, 0.008f, 3, 0.04f).beater(1.20f, 4200, 0.0144f).dirt(0.3f, 4500).out(0.78f); return true;
        case Sound::Snare: p.body(196, 0.8f, 0.12f, 0.004f).second(1.47f, 0.4f, 0.09f).sweep(6, 0.008f)
                               .noise(DrumSource::Noise, 2300, 0.15f, 1.67f, 0.2f, 0.176f).tail(0.35f, 0.49f, 0.24f).lowCut(600)
                               .beater(0.66f, 5000, 0.008f).dirt(0.25f, 7000).out(0.65f, 0, 0.1f); return true;
        case Sound::SnareB: p.body(228, 0.8f, 0.08f, 0.003f).second(1.6f, 0.4f, 0.06f).sweep(5, 0.008f)
                               .noise(DrumSource::Noise, 3000, 0.15f, 1.78f, 0.15f, 0.121f).tail(0.28f, 0.58f, 0.156f).lowCut(900)
                               .beater(0.66f, 6000, 0.0064f).dirt(0.25f, 7500).out(0.72f, 0, 0.1f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1350, 0.35f, 1.1f, 0.2f, 0.05f).tail(0.3f, 0.05f, 0.2f).lowCut(600).burst(2, 0.012f).dirt(0.2f, 6500).out(1.44f, 0, 0.25f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Dense, 5800, 0.3f, 0.95f, 0, 0.055f).tail(0, 0.35f, 0.05f).bank(300).lowCut(3800).out(1.87f, 0, 0.08f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Dense, 5200, 0.3f, 0.8f, 0, 0.08f).tail(0, 0.25f, 0.08f).bank(300).lowCut(3400).out(1.52f, 0, 0.08f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Dense, 5600, 0.3f, 0.7f, 0, 0.15f).tail(0.42f, 0.25f, 0.34f).bank(300).lowCut(3600).out(1.31f, 0, 0.1f); return true;
        case Sound::Crash: p.noise(DrumSource::Dense, 4300, 0.2f, 0.7f, 0, 0.3f).tail(0.45f, 0.2f, 1.2f).bank(390).lowCut(2000).out(1.44f, 0, 0.4f); return true;
        case Sound::Ride: p.body(2700, 0.14f, 0.35f).second(1.41f, 0.1f, 0.3f).noise(DrumSource::Dense, 5200, 0.3f, 0.5f, 0, 0.07f)
                               .tail(0.22f, 0.1f, 0.7f).bank(480).lowCut(3200).out(1.05f, 0, 0.2f); return true;
        case Sound::Tom: p.body(126, 1.0f, 0.26f, 0.015f).second(1.5f, 0.3f, 0.1f).sweep(6, 0.014f, 3, 0.07f).noise(DrumSource::Noise, 1500, 0.05f, 0, 0.18f, 0.1f)
                               .beater(0.55f, 3500, 0.008f).dirt(0.2f, 5000).out(0.61f, 0, 0.08f); return true;
        default: return false;
        }
    case Kit::Synth:
        switch (s) {
        case Sound::Kick: p.body(54, 1.0f, 0.36f, 0.02f).sweep(28, 0.02f, 6, 0.06f).shape(-0.1f).beater(0.90f, 6500, 0.012f).dirt(0.18f, 9000).out(0.91f); return true;
        case Sound::KickB: p.body(46, 1.0f, 0.55f, 0.02f).sweep(38, 0.03f, 6, 0.08f).shape(-0.1f).dirt(0.25f, 7000).out(0.96f); return true;
        case Sound::Snare: p.body(168, 0.85f, 0.2f, 0.006f).sweep(17, 0.028f).shape(-0.1f)
                               .noise(DrumSource::Noise, 3600, 0.35f, 0.98f, 0.1f, 0.27f).tail(0.14f, 0.34f, 0.36f).bright(-14, 0.06f).lowCut(500)
                               .beater(0.44f, 8000, 0.0048f).dirt(0.18f).out(0.62f, 0, 0.15f); return true;
        case Sound::SnareB: p.body(240, 0.8f, 0.15f, 0.004f).sweep(20, 0.022f).shape(-0.1f)
                               .noise(DrumSource::Noise, 5200, 0.4f, 1.05f, 0, 0.189f).tail(0, 0.42f, 0.24f).bright(-12, 0.05f).lowCut(900)
                               .beater(0.44f, 9000, 0.0048f).dirt(0.18f).out(0.68f, 0, 0.15f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1700, 0.62f, 1.1f, 0, 0.05f).tail(0.4f, 0.05f, 0.3f).lowCut(700).burst(3, 0.0135f).out(1.14f, 0, 0.45f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Metal, 9200, 0.55f, 1.09f, 0, 0.05f).tail(0, 0.18f, 0.05f).bank(455).lowCut(6000).out(3.74f, 0, 0.12f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Metal, 8000, 0.55f, 1.01f, 0, 0.09f).tail(0, 0.14f, 0.08f).bank(455).lowCut(5400).out(2.18f, 0, 0.12f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Metal, 8800, 0.55f, 0.80f, 0, 0.2f).tail(0.42f, 0.14f, 0.45f).bank(455).lowCut(5600).out(1.95f, 0, 0.16f); return true;
        case Sound::Tom: p.body(98, 1.0f, 0.55f, 0.015f).sweep(15, 0.055f).shape(-0.1f).noise(DrumSource::Noise, 1900, 0.3f, 0.22f, 0, 0.12f).bright(-10, 0.05f)
                               .beater(0.44f, 7000, 0.0064f).dirt(0.12f).out(0.64f, 0, 0.12f); return true;
        case Sound::Conga: p.body(190, 1.0f, 0.3f).sweep(12, 0.03f).shape(-0.1f).beater(0.33f, 6000, 0.0048f).out(0.53f, 0, 0.1f); return true;
        case Sound::Rim: p.body(620, 0.9f, 0.05f).sweep(26, 0.006f).beater(0.44f, 9000, 0.0032f).dirt(0.15f).out(0.57f); return true;
        case Sound::Zap: p.body(48, 0.95f, 0.35f, 0.02f).sweep(72, 0.06f).shape(0.1f).dirt(0.2f).out(0.55f, 0, 0.15f); return true;
        default: return false;
        }
    case Kit::Trap:
        switch (s) {
        case Sound::Kick: p.body(46, 1.0f, 0.55f, 0.03f).sweep(27, 0.0065f, 6, 0.03f).beater(1.50f, 6500, 0.012f).dirt(0.42f, 8000).out(0.79f); return true;
        case Sound::KickB: p.body(41.2f, 1.0f, 2.2f, 0.09f).sweep(20, 0.006f, 3, 0.03f).beater(1.05f, 4500, 0.012f).dirt(0.34f, 5200).out(0.83f); return true;
        case Sound::Snare: p.body(205, 0.72f, 0.09f, 0.003f).second(1.72f, 0.4f, 0.06f).sweep(11, 0.006f)
                               .noise(DrumSource::Noise, 4420, 0.12f, 2.24f, 0, 0.0945f).tail(0.32f, 0.74f, 0.204f).lowCut(1500)
                               .beater(0.88f, 11000, 0.0064f).dirt(0.3f).out(0.61f, 0, 0.18f); return true;
        case Sound::SnareB: p.body(330, 0.6f, 0.05f).second(1.6f, 0.4f, 0.04f).sweep(12, 0.005f)
                               .noise(DrumSource::Noise, 5525, 0.3f, 2.70f, 0, 0.081f).tail(0.24f, 0.74f, 0.144f).lowCut(2600)
                               .beater(0.88f, 12000, 0.0048f).dirt(0.3f).out(0.71f, 0, 0.2f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1900, 0.35f, 1.15f, 0, 0.045f).tail(0.24f, 0.32f, 0.2f).lowCut(900).burst(2, 0.0075f).dirt(0.25f).out(1.01f, 0, 0.5f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Dense, 10500, 0.2f, 0.72f, 0, 0.026f).tail(0, 0.38f, 0.034f).bank(560).lowCut(8200).out(3.20f, 0, 0.1f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Dense, 9000, 0.3f, 0.87f, 0, 0.05f).tail(0, 0.32f, 0.06f).bank(470).lowCut(7000).out(1.62f, 0, 0.1f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Dense, 9800, 0.2f, 0.65f, 0, 0.1f).tail(0.14f, 0.32f, 0.3f).bank(560).lowCut(7400).out(1.85f, 0, 0.18f); return true;
        case Sound::Crash: p.noise(DrumSource::Dense, 6800, 0.15f, 0.56f, 0, 0.3f).tail(0.28f, 0.23f, 1.7f).bank(520).lowCut(3800).bright(4, 0.1f).out(1.88f, 0, 0.6f); return true;
        case Sound::Rim: p.body(1980, 0.7f, 0.028f).second(0.41f, 0.5f, 0.03f).beater(0.66f, 12000, 0.0032f).dirt(0.2f).out(0.59f); return true;
        case Sound::Tom: p.body(92, 1.0f, 0.5f, 0.02f).sweep(16, 0.012f, 5, 0.09f).beater(0.55f, 4500, 0.008f).dirt(0.3f).out(0.63f, 0, 0.1f); return true;
        default: return false;
        }
    case Kit::Rhythm:
        switch (s) {
        case Sound::Kick: p.body(66, 1.0f, 0.24f, 0.004f).sweep(3, 0.012f).beater(0.33f, 1500, 0.0144f).dirt(0.06f, 4000).out(0.96f); return true;
        case Sound::KickB: p.body(82, 1.0f, 0.16f, 0.004f).sweep(3, 0.01f).beater(0.33f, 1800, 0.012f).dirt(0.06f, 4000).out(0.95f); return true;
        case Sound::Snare: p.body(256, 0.4f, 0.07f).noise(DrumSource::Noise, 5000, 0.2f, 0.98f, 0, 0.121f).tail(0.28f, 0.45f, 0.156f).lowCut(2200).out(1.07f, 0, 0.1f); return true;
        case Sound::SnareB: p.body(300, 0.3f, 0.05f).noise(DrumSource::Noise, 6200, 0.3f, 1.12f, 0, 0.081f).tail(0, 0.56f, 0.108f).lowCut(3200).out(1.13f, 0, 0.1f); return true;
        case Sound::Clap: p.noise(DrumSource::Noise, 1700, 0.3f, 1.0f, 0, 0.035f).tail(0.2f, 0.06f, 0.12f).lowCut(800).burst(2, 0.012f).out(1.94f, 0, 0.3f); return true;
        case Sound::HatClosed: p.noise(DrumSource::Metal, 8600, 0.5f, 0.87f, 0, 0.03f).tail(0, 0.19f, 0.03f).bank(620).lowCut(7000).out(4.70f, 0, 0.08f); return true;
        case Sound::HatPedal: p.noise(DrumSource::Metal, 7800, 0.5f, 0.87f, 0, 0.05f).tail(0, 0.18f, 0.05f).bank(620).lowCut(6000).out(2.92f, 0, 0.08f); return true;
        case Sound::HatOpen: p.noise(DrumSource::Metal, 8400, 0.5f, 0.72f, 0, 0.1f).tail(0.22f, 0.19f, 0.24f).bank(620).lowCut(6400).out(2.78f, 0, 0.1f); return true;
        case Sound::Crash: p.noise(DrumSource::Metal, 6600, 0.3f, 0.62f, 0, 0.2f).tail(0.35f, 0.20f, 0.9f).bank(500).lowCut(4200).out(3.40f, 0, 0.4f); return true;
        case Sound::Tom: p.body(140, 1.0f, 0.24f, 0.002f).sweep(2, 0.01f).beater(0.20f, 2000, 0.0064f).out(0.70f, 0, 0.08f); return true;
        case Sound::Conga: p.body(230, 1.0f, 0.2f).sweep(1, 0.01f).beater(0.17f, 2500, 0.0064f).out(0.59f, 0, 0.08f); return true;
        case Sound::Rim: p.body(1820, 0.85f, 0.025f).beater(0.28f, 8000, 0.0032f).out(0.75f); return true;
        default: return false;
        }
    case Kit::Fm:
        switch (s) {
        case Sound::Kick: p.body(50, 1.0f, 0.38f, 0.03f).second(1.41f, 1.0f, 0.045f).shape(0, 0.55f).sweep(24, 0.011f, 5, 0.05f).beater(0.75f, 9000, 0.0096f).dirt(0.2f, 11000).out(0.84f); return true;
        case Sound::KickB: p.body(44, 1.0f, 0.65f, 0.03f).second(0.5f, 1.0f, 0.3f).shape(0, 0.35f).sweep(26, 0.014f, 6, 0.06f).beater(0.75f, 7000, 0.0096f).dirt(0.3f, 8000).out(0.93f); return true;
        case Sound::Snare: p.body(214, 0.85f, 0.12f, 0.004f).second(3.37f, 1.0f, 0.14f).shape(0, 0.75f).sweep(8, 0.01f)
                               .noise(DrumSource::Dense, 5200, 0.3f, 0.55f, 0, 0.06f).tail(0, 0.34f, 0.14f).bank(700).lowCut(1800)
                               .beater(0.66f, 11000, 0.0048f).dirt(0.15f).out(0.71f, 0, 0.15f); return true;
        case Sound::SnareB: p.body(330, 0.8f, 0.14f).second(5.13f, 1.0f, 0.1f).shape(0, 1.1f).sweep(5, 0.01f).beater(0.66f, 11000, 0.0048f).dirt(0.12f).out(0.90f, 0, 0.15f); return true;
        case Sound::Clap: p.noise(DrumSource::Dense, 2300, 0.65f, 1.2f, 0, 0.04f).tail(0.4f, 0.08f, 0.22f).bank(740).lowCut(900).burst(4, 0.0115f).dirt(0.15f).out(0.74f, 0, 0.45f); return true;
        case Sound::HatClosed: p.body(5230, 0.4f, 0.03f).second(1.483f, 1.0f, 0.05f).shape(0, 0.8f).noise(DrumSource::Noise, 9000, 0.4f, 0.58f, 0, 0.03f)
                               .tail(0, 0.18f, 0.035f).lowCut(6500).out(0.99f, 0, 0.12f); return true;
        case Sound::HatPedal: p.body(4310, 0.4f, 0.05f).second(1.483f, 1.0f, 0.08f).shape(0, 0.8f).noise(DrumSource::Noise, 8000, 0.4f, 0.58f, 0, 0.05f)
                               .tail(0, 0.16f, 0.05f).lowCut(5800).out(0.59f, 0, 0.12f); return true;
        case Sound::HatOpen: p.body(5230, 0.36f, 0.26f).second(1.483f, 1.0f, 0.4f).shape(0, 0.8f).noise(DrumSource::Noise, 9000, 0.4f, 0.51f, 0, 0.12f)
                               .tail(0.14f, 0.14f, 0.36f).lowCut(6000).out(0.63f, 0, 0.18f); return true;
        case Sound::Crash: p.body(2890, 0.24f, 1.3f).second(1.71f, 1.0f, 1.8f).shape(0, 1.3f).noise(DrumSource::Noise, 6500, 0.3f, 0.50f, 0, 0.3f)
                               .tail(0.28f, 0.14f, 1.6f).lowCut(3500).out(0.93f, 0, 0.55f); return true;
        case Sound::Tom: p.body(120, 1.0f, 0.42f, 0.006f).second(2.76f, 1.0f, 0.1f).shape(0, 0.45f).sweep(6, 0.02f, 2, 0.08f).beater(0.33f, 8000, 0.0048f).out(0.64f, 0, 0.12f); return true;
        case Sound::Conga: p.body(236, 1.0f, 0.3f).second(3.53f, 1.0f, 0.08f).shape(0, 0.4f).sweep(2, 0.01f).out(0.57f, 0, 0.1f); return true;
        case Sound::Rim: p.body(1310, 0.9f, 0.05f).second(2.414f, 1.0f, 0.04f).shape(0, 0.7f).out(0.73f); return true;
        case Sound::Ride: p.body(1980, 0.3f, 0.9f).second(3.46f, 1.0f, 0.6f).shape(0, 0.5f).noise(DrumSource::Noise, 7000, 0.4f, 0.38f, 0, 0.05f)
                               .tail(0.08f, 0.06f, 0.9f).lowCut(4500).out(0.70f, 0, 0.3f); return true;
        default: return false;
        }
    case Kit::kCount: break;
    }
    return false;
}

// Cymbals and hats not listed by a kit derive from its own crash and open hat.
inline dsp::DrumPatch patchFor(BeatboxEngine::Kit kit, Sound s) {
    dsp::DrumPatch p;
    if (kitPatch(kit, s, p)) return p;
    switch (s) {
    case Sound::Crash:
    case Sound::Ride: kitPatch(BeatboxEngine::Kit::K909, s, p); return p;
    case Sound::China: p = patchFor(kit, Sound::Crash); p.filterHz *= 0.7f; p.cutHz *= 0.7f; p.res = 0.55f; p.tailT60 *= 0.55f; p.sourceHz *= 1.31f; return p;
    case Sound::Splash: p = patchFor(kit, Sound::Crash); p.filterHz *= 1.25f; p.cutHz *= 1.4f; p.nT60 *= 0.6f; p.tailT60 *= 0.32f; p.t60b *= 0.4f; p.t60 *= 0.4f; return p;
    case Sound::RideBell: p = patchFor(kit, Sound::Ride); p.second(1.504f, 0.3f, 0.9f).shape(0, 0).body(1720, 0.4f, 1.1f); p.hp *= 0.4f; p.bpTail *= 0.5f; return p;
    case Sound::Rim: kitPatch(BeatboxEngine::Kit::K808, s, p); return p;
    default: return commonPatch(s);
    }
}

inline BeatboxEngine::Group groupOf(Sound s) {
    using G = BeatboxEngine::Group;
    switch (s) {
    case Sound::Kick: case Sound::KickB: case Sound::Bass: return G::Kick;
    case Sound::Snare: case Sound::SnareB: case Sound::Rim: return G::Snare;
    case Sound::Clap: case Sound::Slap: return G::Clap;
    case Sound::HatClosed: case Sound::HatPedal: return G::Hat;
    case Sound::HatOpen: return G::Open;
    case Sound::Crash: case Sound::China: case Sound::Splash: case Sound::Ride: case Sound::RideBell: return G::Cymbal;
    case Sound::Tom: return G::Tom;
    default: return G::Perc;
    }
}

} // namespace zero::beatbox
