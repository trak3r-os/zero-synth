// ZERO-OS — how the panel presents an engine's parameters: values in real
// units, edit steps, and the pages of the SOUND screen with the graphic that
// fits each one. Pure functions of the descriptors, unit-tested on the host.
#pragma once

#include "core/parameter.h"

#include <cstdint>
#include <string>
#include <vector>

namespace zero::ui {

// A value split for typesetting: large number, small unit ("1.24" + "kHz").
struct ValueText {
    std::string number;
    std::string unit;
    std::string joined() const { return unit.empty() ? number : number + " " + unit; }
};

ValueText formatValue(const ParameterDescriptor& d, float normalized);

// Number of distinct positions for parameters that select one (enumerated,
// toggle, whole numbers); 0 for continuous ones.
int discreteSteps(const ParameterDescriptor& d);
// Zero sits in the middle of the range (detune, pan, +-).
bool isBipolar(const ParameterDescriptor& d);
// `normalized` moved by `detents` encoder steps. `speed` >= 1 multiplies the
// step of continuous parameters while the knob is spun fast.
float stepValue(const ParameterDescriptor& d, float normalized, int detents, float speed);
// Smallest step of a continuous parameter, as a fraction of its range.
constexpr float kFineStep = 0.005f;

// Encoder speed -> step multiplier. Feed every detent with its time; reports
// 1 for a slow turn up to kMax for a fast spin. Several detents delivered with
// the same timestamp count as fast, a change of direction starts over.
class KnobSpeed {
public:
    static constexpr float kMax = 10.0f;
    float detent(int direction, std::uint64_t nowMs);
    void reset() { level_ = 0.0f; lastDirection_ = 0; }

private:
    float level_ = 0.0f;
    int lastDirection_ = 0;
    std::uint64_t lastMs_ = 0;
};

// Graphic of a SOUND page. Dials is the answer to everything without a
// picture of its own.
enum class PageGraph : std::uint8_t { Dials, Envelope, Filter, Wave, Algorithm };

// What a parameter contributes to its page's graphic.
enum class ParamRole : std::uint8_t {
    None,
    Attack, Hold, Decay, Sustain, Release,
    Cutoff, Resonance, FilterType, FilterSlope, HpCutoff, HpResonance, CutoffOffset,
    Waveform, PulseWidth, Rate,
    Algorithm
};
constexpr bool isEnvelopeRole(ParamRole r) { return r >= ParamRole::Attack && r <= ParamRole::Release; }
constexpr bool isFilterRole(ParamRole r) { return r >= ParamRole::Cutoff && r <= ParamRole::CutoffOffset; }

struct ParamSlot {
    unsigned index = 0;    // position in the engine's descriptor list
    std::string label;     // name without what the page title already says
    std::string shortName; // at most 3 characters, for the strip under the graphic
    ParamRole role = ParamRole::None;
    std::uint8_t set = 0;  // which envelope or filter of the group, for pages with two of them
};

struct ParamPage {
    std::string title;
    PageGraph graph = PageGraph::Dials;
    std::vector<ParamSlot> slots;
    std::vector<ParamSlot> related; // everything of the group that has a role, also from its other pages
    // The parameter that plays `role`, on this page or else on another one of the group.
    const ParamSlot* find(ParamRole role, unsigned set = 0) const {
        for (const std::vector<ParamSlot>* list : {&slots, &related})
            for (const ParamSlot& s : *list)
                if (s.role == role && s.set == set) return &s;
        return nullptr;
    }
};

constexpr unsigned kMaxSlotsPerPage = 6;

// Pages by ParameterDescriptor::group in order of first appearance; parameters
// without a group are sorted by name into TONE / OP n / FILTER / ENV / LFO /
// VOICE / MACRO. Every parameter appears on exactly one page, with one
// exception: an envelope whose only release is a macro shows it as well. Long
// groups continue on a second page, never in the middle of an envelope or a
// filter. MACRO and FX close the list.
std::vector<ParamPage> buildParamPages(const std::vector<ParameterDescriptor>& descriptors);

// Shapes the waveform thumbnails know, from an option label ("SAW", "PLS"...).
enum class WaveShape : std::uint8_t { Unknown, Sine, Triangle, Saw, Square, Noise, SampleHold };
WaveShape waveShapeOf(const std::string& label);
// One period, phase 0..1 -> -1..1. `width` is the pulse width of Square.
float waveShapeAt(WaveShape shape, float phase, float width);

// Length of an envelope stage as 0..1 on a logarithmic scale of its own range,
// so that every turn of the knob moves the drawing. Rates (0..99, higher is
// faster) count backwards.
float stageLength(const ParameterDescriptor& d, float normalized);

// Idealised filter magnitude in dB for the response curve. An illustration of
// the settings, not a measurement of the engine's filter.
enum class FilterKind : std::uint8_t { LowPass, BandPass, HighPass, Notch };
struct FilterShape {
    FilterKind kind = FilterKind::LowPass;
    int poles = 2; // 1..4 = 6..24 dB per octave
};
// From an option label: "HP12", "LADDER", "BP24", "18 DB"...
FilterShape filterShapeOf(const std::string& label, FilterShape fallback = {});
float filterResponseDb(FilterShape shape, float freqHz, float cutoffHz, float resonance);
// Frequency at position `x` of a cutoff parameter's range, continued beyond
// both ends. A cutoff without a unit counts as 20 Hz to 18 kHz.
float cutoffAxisHz(const ParameterDescriptor& d, float x);

} // namespace zero::ui
