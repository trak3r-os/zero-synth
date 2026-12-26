// ZERO-OS — the panel's typefaces and icons. All artwork is original, drawn as
// ASCII art in gfx_font.cpp and turned into column bitmaps at compile time.
//
//   Tiny     5 px high, capitals only: labels, units, footers
//   Text     5x7 capitals with lowercase and descenders: body text
//   TextBold the same with 2 px stems: emphasis, long headlines
//   Big      7x12, 2 px strokes, capitals only: names and values
//
// Glyphs are proportional; digits share one width per font so numbers do not
// jitter while they change.
#pragma once

#include <cstdint>

namespace zero::ui {

enum class Font : std::uint8_t { Tiny, Text, TextBold, Big };

struct Glyph {
    std::uint8_t width = 0;
    std::uint16_t col[11] = {}; // bit 0 = top row
};

// Never fails: characters a font does not have come back as '?'.
const Glyph& glyph(Font font, char c);
int fontHeight(Font font);   // capital height in pixels
int fontAdvance(Font font);  // space between two glyphs

enum class Icon : std::uint8_t {
    // Home menu, 9x9
    Engine, Preset, Random, Sound, Macros, Save, Performance, Settings,
    // Engine families, 9x9
    Analog, Fm, Wavetable, Chip, Drums, Physical, Sampler, Oscillator, Hybrid, Simulation,
    // Small marks
    User,      // 7x7, a preset saved on this unit
    Factory,   // 7x7
    Check,     // 7x7
    Warning,   // 7x7
    Pencil,    // 7x7, sound edited since it was loaded
    kCount
};

struct IconBitmap {
    std::uint8_t width = 0, height = 0;
    std::uint16_t col[16] = {};
};

const IconBitmap& iconBitmap(Icon icon);

} // namespace zero::ui
