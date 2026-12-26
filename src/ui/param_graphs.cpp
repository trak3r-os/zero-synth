#include "ui/param_graphs.h"

#include "ui/fm_graph.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace zero::ui {

using namespace gfx;

namespace {

int nearest(float v) { return static_cast<int>(v + (v < 0.0f ? -0.5f : 0.5f)); }

// Mark on a curve: a 3x3 block that stays visible on filled areas.
void handle(const Canvas& c, int x, int y) {
    c.fill(x - 2, y - 2, 5, 5, false);
    c.fill(x - 1, y - 1, 3, 3);
}

int option(const ParameterDescriptor& d, float real) {
    const int steps = discreteSteps(d);
    return steps > 1 ? nearest(std::clamp(real, 0.0f, 1.0f) * static_cast<float>(steps - 1)) : 0;
}

WaveShape shapeOf(const ParameterDescriptor& d, float real) {
    if (d.type != ParameterType::Enumerated || d.options.empty()) return WaveShape::Unknown;
    return waveShapeOf(d.options[static_cast<std::size_t>(std::min(option(d, real), static_cast<int>(d.options.size()) - 1))]);
}

void wavePicture(const Canvas& c, Rect r, WaveShape shape, float periods, float width) {
    std::array<int, kWidth> y{};
    const int n = std::min(r.w, kWidth), mid = r.y + r.h / 2;
    const float half = static_cast<float>((r.h - 1) / 2);
    for (int i = 0; i < n; ++i) {
        float phase = periods * static_cast<float>(i) / static_cast<float>(n);
        phase -= std::floor(phase);
        y[static_cast<std::size_t>(i)] = mid - nearest(half * waveShapeAt(shape, phase, width));
    }
    drawTrace(c, r.x, y.data(), n);
}

} // namespace

// ---- envelope ---------------------------------------------------------------------

void drawEnvelope(const Canvas& c, Rect r, const ParamPage& page, unsigned set, const ParamValues& v, ParamRole active) {
    constexpr ParamRole kOrder[] = {ParamRole::Attack, ParamRole::Hold, ParamRole::Decay, ParamRole::Sustain, ParamRole::Release};
    const ParamSlot* stage[5] = {};
    int count = 0;
    for (int i = 0; i < 5; ++i)
        if ((stage[i] = page.find(kOrder[i], set))) ++count;
    if (count == 0) return;
    auto length = [&](int i) { return stage[i] ? stageLength(v.descriptors[stage[i]->index], v.shown[stage[i]->index]) : 0.0f; };

    const bool decays = stage[2] != nullptr;
    float sustain = stage[3] ? std::clamp(v.shown[stage[3]->index], 0.0f, 1.0f) : decays ? (stage[4] ? 0.4f : 0.0f) : 1.0f;
    const float peak = decays ? 1.0f : sustain; // without a decay the attack ends on the sustain level

    const int base = r.y + r.h - 3, top = r.y + 2;
    auto row = [&](float level) { return base - nearest(level * static_cast<float>(base - top)); };
    dottedH(c, r.x, r.x + r.w, base + 2, 2);

    std::array<int, kWidth> y{};
    y.fill(base);
    int slot = 0;
    int marks[5][2] = {};
    int plateau = -1, plateauEnd = 0;
    int from[5] = {}, to[5] = {};
    for (int i = 0; i < 5; ++i) {
        if (!stage[i]) continue;
        const int x0 = slot * (r.w - 1) / count, x1 = (slot + 1) * (r.w - 1) / count;
        ++slot;
        from[i] = x0;
        to[i] = x1;
        const int len = std::max(1, nearest(length(i) * static_cast<float>(x1 - x0 - 3)) + 1);
        for (int x = x0; x <= x1; ++x) {
            const float at = static_cast<float>(x - x0);
            float level = 0.0f;
            switch (kOrder[i]) {
            case ParamRole::Attack: { // ends at the slot's right edge, so the peak keeps its place
                const float q = static_cast<float>(x - (x1 - len)) / static_cast<float>(len);
                level = q <= 0.0f ? 0.0f : peak * q * (1.3f - 0.3f * q);
                break;
            }
            case ParamRole::Hold: level = 1.0f; break;
            case ParamRole::Decay: level = sustain + (1.0f - sustain) * std::exp(-4.0f * at / static_cast<float>(len)); break;
            case ParamRole::Sustain: level = sustain; break;
            default: {
                const float q = at / static_cast<float>(len);
                level = q >= 1.0f ? 0.0f : sustain * (std::exp(-3.2f * q) - 0.04f * q);
                break;
            }
            }
            if (static_cast<std::size_t>(x) < y.size()) y[static_cast<std::size_t>(x)] = row(level);
        }
        switch (kOrder[i]) {
        case ParamRole::Attack: marks[i][0] = x1; marks[i][1] = row(peak); break;
        case ParamRole::Hold: plateau = x0; plateauEnd = x0 + len; marks[i][0] = x0 + len; marks[i][1] = row(1.0f); break;
        case ParamRole::Decay: marks[i][0] = std::min(x1, x0 + len); marks[i][1] = y[static_cast<std::size_t>(std::min(x1, x0 + len))]; break;
        case ParamRole::Sustain: marks[i][0] = (x0 + x1) / 2; marks[i][1] = row(sustain); break;
        default: marks[i][0] = x0 + len; marks[i][1] = base; break;
        }
    }
    for (int i = 0; i < 5; ++i) {
        if (!stage[i]) continue;
        const Tone tone = active == ParamRole::None ? Tone::Half : active == kOrder[i] ? Tone::Solid : Tone::Light;
        for (int x = from[i]; x < to[i]; ++x) c.shade(r.x + x, y[static_cast<std::size_t>(x)] + 1, base + 1, tone);
    }
    drawTrace(c, r.x, y.data(), r.w);
    if (plateau >= 0) c.fill(r.x + plateau, row(1.0f) - 1, plateauEnd - plateau, 3); // the hold time, on the plateau
    for (int i = 0; i < 5; ++i)
        if (stage[i] && (active == ParamRole::None || active == kOrder[i])) handle(c, r.x + marks[i][0], marks[i][1]);
}

// ---- filter -----------------------------------------------------------------------

void drawFilter(const Canvas& c, Rect r, const ParamPage& page, const ParamValues& v) {
    const ParamSlot* cut = page.find(ParamRole::Cutoff);
    const ParamSlot* hp = page.find(ParamRole::HpCutoff);
    if (!cut && !hp) return;
    const ParamSlot* scale = cut ? cut : hp;
    const ParameterDescriptor& sd = v.descriptors[scale->index];

    FilterShape shape;
    auto shapeFrom = [&](ParamRole role, unsigned set, FilterShape fallback) {
        const ParamSlot* s = page.find(role, set);
        if (!s) return fallback;
        const ParameterDescriptor& d = v.descriptors[s->index];
        if (d.options.empty()) return fallback;
        const int at = std::min(option(d, v.real[s->index]), static_cast<int>(d.options.size()) - 1);
        return filterShapeOf(d.options[static_cast<std::size_t>(at)], fallback);
    };
    shape = shapeFrom(ParamRole::FilterType, 0, shape);
    shape.poles = shapeFrom(ParamRole::FilterSlope, 0, shape).poles;
    auto shown = [&](ParamRole role, unsigned set, float fallback) {
        const ParamSlot* s = page.find(role, set);
        return s ? v.shown[s->index] : fallback;
    };

    // The knob's 0..1 covers the picture up to a margin, so the slope stays in sight at both ends.
    const float margin = static_cast<float>(r.w) * 0.09f, span = static_cast<float>(r.w - 1) - 2.0f * margin;
    const float at = std::clamp(v.shown[scale->index], 0.0f, 1.0f);
    const float cutHz = cut ? cutoffAxisHz(sd, at) : 0.0f;
    const float reso = shown(ParamRole::Resonance, 0, 0.1f);
    const float hpHz = hp ? cutoffAxisHz(v.descriptors[hp->index], v.shown[hp->index]) : 0.0f;
    const float hpReso = shown(ParamRole::HpResonance, 0, 0.1f);
    const ParamSlot* offset = page.find(ParamRole::CutoffOffset);
    float secondHz = 0.0f;
    FilterShape second = shape;
    if (offset && cut) {
        const ParameterDescriptor& od = v.descriptors[offset->index];
        const float real = mapNormalizedToReal(od, v.shown[offset->index]);
        const float semis = od.unit == "st" || od.unit == "semi" ? real : real / std::max(1.0f, od.max) * 48.0f;
        secondHz = cutHz * std::exp2(semis / 12.0f);
        second = shapeFrom(ParamRole::FilterType, 1, shape);
    }

    constexpr float kTopDb = 20.0f, kBottomDb = -34.0f;
    const int base = r.y + r.h - 2;
    std::array<int, kWidth> y{};
    const int n = std::min(r.w, kWidth);
    for (int i = 0; i < n; ++i) {
        const float f = cutoffAxisHz(sd, (static_cast<float>(i) - margin) / span);
        float db = cut ? filterResponseDb(shape, f, cutHz, reso) : 0.0f;
        if (hp) db += filterResponseDb({FilterKind::HighPass, 2}, f, hpHz, hpReso);
        if (secondHz > 0.0f) db = std::max(db, filterResponseDb(second, f, secondHz, shown(ParamRole::Resonance, 1, reso)) - 6.0f);
        db = std::clamp(db, kBottomDb, kTopDb);
        y[static_cast<std::size_t>(i)] = r.y + 1 + nearest((kTopDb - db) / (kTopDb - kBottomDb) * static_cast<float>(base - r.y - 1));
    }
    for (int i = 0; i < n; ++i) c.shade(r.x + i, y[static_cast<std::size_t>(i)] + 1, base, Tone::Half);
    dottedH(c, r.x, r.x + n, base + 1, 2);
    const int corner = std::clamp(nearest(margin + at * span), 0, n - 1);
    dottedV(c, r.x + corner, r.y, y[static_cast<std::size_t>(corner)] - 2, 2);
    drawTrace(c, r.x, y.data(), n);
    handle(c, r.x + corner, y[static_cast<std::size_t>(corner)]);
}

// ---- waveform ---------------------------------------------------------------------

bool drawWave(const Canvas& c, Rect r, const ParamPage& page, const ParamValues& v) {
    const ParamSlot* w = page.find(ParamRole::Waveform);
    if (!w) return false;
    const WaveShape shape = shapeOf(v.descriptors[w->index], v.real[w->index]);
    if (shape == WaveShape::Unknown) return false;
    const ParamSlot* pw = page.find(ParamRole::PulseWidth);
    const float width = pw ? 0.5f - 0.45f * v.shown[pw->index] : 0.5f;
    const ParamSlot* rate = page.find(ParamRole::Rate);
    const float periods = rate ? 1.0f + 5.0f * v.shown[rate->index] : 2.0f;
    dottedH(c, r.x, r.x + r.w, r.y + r.h / 2, 3);
    wavePicture(c, r, shape, periods, width);
    return true;
}

// ---- operators --------------------------------------------------------------------

bool drawAlgorithm(const Canvas& c, Rect r, std::string_view engineId, const ParamPage& page, const ParamValues& v) {
    const ParamSlot* slot = page.find(ParamRole::Algorithm);
    if (!slot) return false;
    const ParameterDescriptor& d = v.descriptors[slot->index];
    const int at = option(d, v.real[slot->index]);
    const std::string_view label = static_cast<std::size_t>(at) < d.options.size() ? std::string_view(d.options[static_cast<std::size_t>(at)]) : std::string_view();
    FmGraph g;
    if (!fmGraphFor(engineId, at, label, g)) return false;
    const FmLayout l = layoutFmGraph(g);

    constexpr int box = 9;
    const int height = r.h - 5; // above: a feedback loop, below: the output line
    // Four rows only fit as towers whose boxes share their borders.
    const int pitchY = l.rows > 1 ? std::clamp((height - box) / (l.rows - 1), box - 1, box + 5) : 0;
    const int pitchX = l.columns > 1 ? std::min(10, (r.w - box) / (l.columns - 1)) : 0;
    const int left = r.x + (r.w - (l.columns - 1) * pitchX) / 2;
    const int bottom = r.y + 2 + (height + (l.rows - 1) * pitchY + box) / 2 - box / 2 - 1;
    auto cx = [&](int op) { return left + l.column[static_cast<std::size_t>(op)] * pitchX; };
    auto cy = [&](int op) { return bottom - l.row[static_cast<std::size_t>(op)] * pitchY; };
    const int bus = bottom + box / 2 + 3;

    int first = kWidth, last = 0;
    for (int op = 0; op < g.ops; ++op) {
        const int x = cx(op), y = cy(op);
        if (g.carrier(op)) {
            c.fill(x, y, 1, bus - y);
            first = std::min(first, x);
            last = std::max(last, x);
            continue;
        }
        for (int t = 0; t < g.ops; ++t) {
            if (!((g.into[static_cast<std::size_t>(op)] >> t) & 1u)) continue;
            // Down from the modulator, across just above the target, into it.
            const int tx = cx(t), ty = cy(t), bend = ty - box / 2 - std::max(0, pitchY - box + 1) / 2;
            c.fill(x, y, 1, bend - y + 1);
            c.fill(std::min(x, tx), bend, std::abs(tx - x) + 1, 1);
            c.fill(tx, bend, 1, ty - bend);
        }
    }
    c.fill(std::max(r.x, first - 6), bus, std::min(r.x + r.w - 1, last + 6) - std::max(r.x, first - 6) + 1, 1);
    for (int op = 0; op < g.ops; ++op) {
        const Rect b{cx(op) - box / 2, cy(op) - box / 2, box, box};
        if (g.feedback == op + 1) { // out of the box and back in, over its top
            c.fill(b.x + 1, b.y - 2, box - 2, 1);
            c.fill(b.x + 1, b.y - 1, 1, 1);
            c.fill(b.x + box - 2, b.y - 1, 1, 1);
        }
        if (g.carrier(op)) fillRound(c, b);
        else { c.fill(b.x + 1, b.y + 1, box - 2, box - 2, false); drawRound(c, b); }
        drawText(c, b.x + 3, b.y + 2, number(op + 1), Font::Tiny, !g.carrier(op));
    }
    return true;
}

// ---- dials ------------------------------------------------------------------------

int drawValue(const Canvas& c, int x, int y, int width, const ParameterDescriptor& d, float real, bool on, bool right) {
    const ValueText t = formatValue(d, real);
    const int unit = t.unit.empty() ? 0 : textWidth(Font::Tiny, t.unit) + 3;
    const Str shown = upper(t.number);
    const Font f = headlineFont(shown, width - unit, on ? Font::TextBold : Font::Text);
    const Str fits = fitText(f, shown, width - unit);
    const int w = textWidth(f, fits);
    if (right) x -= w + unit;
    const int high = fontHeight(f);
    const int baseline = y + (fontHeight(Font::Big) + high) / 2; // the row after the digits
    drawText(c, x, baseline - high, fits, f, on);
    if (unit) drawText(c, x + w + 3, baseline - fontHeight(Font::Tiny), t.unit, Font::Tiny, on);
    return right ? x : x + w + unit;
}

void drawValueDial(const Canvas& c, int cx, int cy, int r, int thickness, const ParameterDescriptor& d, float shown, float real) {
    drawDial(c, cx, cy, r, shown, isBipolar(d), thickness, false);
    const ValueText t = formatValue(d, real);
    const Str number = upper(t.number);
    const int inside = 2 * (r - thickness) - 3;
    Font f = Font::Tiny;
    for (Font candidate : {Font::Big, Font::Text})
        if (textWidth(candidate, number) <= inside && (candidate != Font::Big || r >= 17)) { f = candidate; break; }
    const Str fits = fitText(f, number, 2 * r - 2 * thickness + 1);
    drawTextCentered(c, cx + (textWidth(f, fits) & 1 ? 0 : 1), cy - fontHeight(f) / 2, fits, f);
    if (!t.unit.empty() && r >= 13) drawTextCentered(c, cx + 1, cy + r - 5, t.unit, Font::Tiny);
}

void drawParamCell(const Canvas& c, Rect box, const ParameterDescriptor& d, float shown, float real) {
    const int cx = box.x + box.w / 2, cy = box.y + box.h / 2;
    const bool list = d.type == ParameterType::Enumerated || d.type == ParameterType::Toggle;
    if (!list) {
        const int r = std::min({(box.w - 5) / 2, (box.h - 2) / 2, 18});
        if (r >= 13) {
            drawValueDial(c, cx, cy + 1, r, 3, d, shown, real);
            return;
        }
        const int top = box.y + (box.h - 2 * r - 10) / 2;
        drawDial(c, cx, top + r, r, shown, isBipolar(d), 2, true);
        const ValueText t = formatValue(d, real);
        drawTextCentered(c, cx, top + 2 * r + 4, fitText(Font::Tiny, upper(t.number), box.w - 2), Font::Tiny);
        return;
    }
    const int steps = discreteSteps(d), at = option(d, real);
    const int w = std::min(box.w - 2, 40);
    const Rect frame{cx - w / 2, cy - 8, w, 15};
    if (steps == 2 && (d.type == ParameterType::Toggle || (d.options.size() == 2 && upper(d.options[0]) == std::string_view("OFF")))) {
        // A switch: the word sits on the side the lever is not on.
        const int sw = std::min(w, 24);
        const Rect body{cx - sw / 2, cy - 6, sw, 11};
        if (at > 0) fillRound(c, body); else drawRound(c, body);
        const Rect lever{at > 0 ? body.x + sw - 9 : body.x + 2, body.y + 2, 7, 7};
        fillRound(c, lever, at == 0);
        drawTextCentered(c, cx, cy + 9, at > 0 ? "ON" : "OFF", Font::Tiny);
        return;
    }
    drawRound(c, frame);
    const WaveShape wave = shapeOf(d, real);
    const Str text = upper(formatValue(d, real).number);
    if (wave != WaveShape::Unknown) {
        wavePicture(c, {frame.x + 3, frame.y + 3, w - 6, 9}, wave, 1.0f, 0.5f);
    } else {
        const Font f = textWidth(Font::Text, text) <= w - 5 ? Font::Text : Font::Tiny;
        drawTextCentered(c, cx, frame.y + (15 - fontHeight(f)) / 2, headOf(f, text, w - 4), f);
    }
    // Where the choice stands in its list.
    if (steps > 1) {
        const int room = std::min(w - 4, steps * 4), pitch = room / steps;
        if (pitch >= 2) {
            const int x0 = cx - (steps * pitch) / 2;
            for (int i = 0; i < steps; ++i) c.fill(x0 + i * pitch, frame.y + 18, pitch >= 3 ? pitch - 1 : 1, i == at ? 3 : 1);
        } else {
            dottedH(c, frame.x + 2, frame.x + w - 2, frame.y + 18, 2);
            c.fill(frame.x + 2 + (w - 7) * at / (steps - 1), frame.y + 17, 3, 3);
        }
    }
}

} // namespace zero::ui
