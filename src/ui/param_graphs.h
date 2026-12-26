// ZERO-OS — the pictures of the SOUND and MACROS screens: envelope, filter
// response, waveform, FM operator graph, and dials with their value inside.
// Pure drawing from descriptors and normalized values; knows no engine and no
// panel state, so tests can feed it anything.
#pragma once

#include "ui/gfx.h"
#include "ui/param_pages.h"

#include <string_view>
#include <vector>

namespace zero::ui {

// Values by descriptor index, 0..1. They may be on their way to a new setting;
// text and everything that switches is always read from the real value.
struct ParamValues {
    const std::vector<ParameterDescriptor>& descriptors;
    const float* shown; // for curves, arcs and bars
    const float* real;  // for text and selectors
};

// Envelope `set` of the page: one equal slot per stage the engine has, the
// stage's own time on a logarithmic scale inside it. `active` is highlighted.
void drawEnvelope(const gfx::Canvas& c, gfx::Rect r, const ParamPage& page, unsigned set, const ParamValues& v,
                  ParamRole active);
// Magnitude over the cutoff knob's own scale: the corner stands where the knob
// stands. Combines the main filter with the page's high-pass, when it has one.
void drawFilter(const gfx::Canvas& c, gfx::Rect r, const ParamPage& page, const ParamValues& v);
// The selected waveform; an LFO's rate decides how many periods are drawn.
// False when the option's name says nothing about its shape.
bool drawWave(const gfx::Canvas& c, gfx::Rect r, const ParamPage& page, const ParamValues& v);
// Operators as boxes, carriers at the bottom on the output line. False for an
// algorithm without a known graph.
bool drawAlgorithm(const gfx::Canvas& c, gfx::Rect r, std::string_view engineId, const ParamPage& page,
                   const ParamValues& v);

// Dial of radius `r` around (cx, cy) with the value inside and its unit in the
// opening at the bottom.
void drawValueDial(const gfx::Canvas& c, int cx, int cy, int r, int thickness, const ParameterDescriptor& d,
                   float shown, float real);
// One parameter in a cell of `box`: a dial, a switch, or the chosen option.
void drawParamCell(const gfx::Canvas& c, gfx::Rect box, const ParameterDescriptor& d, float shown, float real);
// Value in the largest face that fits `width`, unit small behind it. Returns
// the x after the text; `right` aligns the end with x instead.
int drawValue(const gfx::Canvas& c, int x, int y, int width, const ParameterDescriptor& d, float real, bool on = true,
              bool right = false);

} // namespace zero::ui
