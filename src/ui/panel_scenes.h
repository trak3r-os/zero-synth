// ZERO-OS — the panel's full-picture moments: logo and boot splash, the two
// screensavers, and the die of the RANDOM screen. Pure drawing plus a few
// numbers of state; the caller brings the time and the sound.
#pragma once

#include "ui/gfx.h"
#include "ui/scope_view.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace zero::ui {

// The ZERO-OS logo, 101x17 pixels.
constexpr int kLogoWidth = 101, kLogoHeight = 17;
void drawLogo(const gfx::Canvas& c, int x, int y);

// Boot splash at `t` = 0..1 of its length: a wave draws itself in under the
// logo; at the end the logo leaves upwards and the wave comes to rest on row
// `restY`, where the Home scope takes over.
void drawSplash(const gfx::Canvas& c, float t, std::uint64_t elapsedMs, std::string_view version, int restY);

// Ridge lines receding to a horizon. The front line is the sound that plays
// now; in silence a slow swell keeps every pixel moving.
class Terrain {
public:
    void step(const ScopeTrace& trace, float level, float dtMs);
    void draw(const gfx::Canvas& c) const;

private:
    static constexpr int kRidges = 11, kPoints = 43;
    std::array<std::array<std::uint8_t, kPoints>, kRidges> ridge_{}; // ring, newest at head_
    int head_ = 0;
    float travel_ = 0.0f;  // 0..1 on the way to the next ridge
    float time_ = 0.0f;    // seconds, for the swell and the sideways drift
};

// Flying through stars; the sound's level sets the speed.
class StarField {
public:
    void step(float level, float dtMs);
    void draw(const gfx::Canvas& c) const;

private:
    struct Star { float x, y, z, before; };
    void place(Star& s, float z);
    std::array<Star, 64> stars_{};
    std::uint32_t seed_ = 0;
    float roll_ = 0.0f;
};

// A die in three dimensions. Angles in radians; `front` is the number on the
// face that looks at the viewer in the resting pose.
struct DiePose { float yaw = 0.0f, pitch = 0.0f, roll = 0.0f; };
constexpr DiePose kDieRest{-0.5f, -0.5f, 0.0f};
void drawDie(const gfx::Canvas& c, float cx, float cy, float half, const DiePose& pose, int front);
// Sparks flying off (cx, cy), t = 0..1.
void drawBurst(const gfx::Canvas& c, int cx, int cy, float t);

} // namespace zero::ui
