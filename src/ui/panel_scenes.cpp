#include "ui/panel_scenes.h"

#include "ui/motion.h"

#include <algorithm>
#include <cmath>

namespace zero::ui {

using namespace gfx;

namespace {
int nearest(float v) { return static_cast<int>(v + (v < 0.0f ? -0.5f : 0.5f)); }
constexpr float kPi = 3.14159265f;
} // namespace

// ---- logo and splash ----------------------------------------------------------------

// Geometry, not type: 13x17 letters built from 3 px strokes.
void drawLogo(const Canvas& c, int x, int y) {
    constexpr int w = 13, h = kLogoHeight, s = 3;
    auto ring = [&](int bx) {
        fillRound(c, {bx, y, w, h});
        fillRound(c, {bx + s, y + s, w - 2 * s, h - 2 * s}, false);
    };
    // Z
    c.fill(x, y, w, s);
    c.fill(x, y + h - s, w, s);
    for (int i = 0; i < h - 2 * s; ++i) c.fill(x + (h - 2 * s - 1 - i) * (w - 4) / (h - 2 * s - 1), y + s + i, 4, 1);
    x += w + s;
    // E
    c.fill(x, y, s, h);
    for (int by : {y, y + (h - s) / 2, y + h - s}) c.fill(x, by, w - (by == y + (h - s) / 2 ? 3 : 1), s);
    x += w - 1 + s;
    // R
    c.fill(x, y, s, h);
    fillRound(c, {x, y, w, 10});
    fillRound(c, {x + s, y + s, w - 2 * s, 4}, false);
    c.dot(x, y);
    for (int i = 0; i < h - 10; ++i) c.fill(x + 5 + i * 4 / (h - 11), y + 10 + i, 4, 1);
    x += w + s;
    // O, crossed like a zero
    ring(x);
    for (int i = 0; i < 7; ++i) c.dot(x + 8 - i * 4 / 6, y + 5 + i);
    x += w + s;
    c.fill(x, y + (h - s) / 2, 7, s);
    x += 7 + s;
    ring(x);
    x += w + s;
    // S
    fillRound(c, {x, y, w, h});
    c.fill(x + s, y + s, w - s, 4, false);
    c.fill(x, y + h - s - 4, w - s, 4, false);
}

void drawSplash(const Canvas& c, float t, std::uint64_t elapsedMs, std::string_view version, int restY) {
    constexpr float kLeave = 0.78f; // from here on the picture turns into Home
    const float out = t <= kLeave ? 0.0f : easeOut((t - kLeave) / (1.0f - kLeave));
    const int up = nearest(out * 30.0f);
    drawLogo(c, (kWidth - kLogoWidth) / 2, 8 - up);

    const float arrive = std::min(1.0f, t / 0.34f);
    const int reach = std::max(1, nearest(easeOut(arrive) * 126.0f));
    const float mid = 41.0f + (static_cast<float>(restY) - 41.0f) * out;
    const float amplitude = 9.5f * (1.0f - out);
    const float time = static_cast<float>(elapsedMs) * 0.001f;
    std::array<int, kWidth> y{};
    for (int x = 0; x < reach; ++x) {
        const float at = static_cast<float>(x);
        const float window = std::sin(kPi * at / 125.0f);
        y[static_cast<std::size_t>(x)] =
            nearest(mid - amplitude * window * (0.75f * std::sin(at * 0.147f - time * 9.0f) + 0.25f * std::sin(at * 0.31f - time * 13.0f)));
    }
    drawTrace(c, 1, y.data(), reach);
    if (arrive < 1.0f) c.fill(reach - 1, y[static_cast<std::size_t>(reach - 1)] - 1, 3, 3); // the pen
    if (!version.empty() && out == 0.0f && t > 0.2f) drawTextCentered(c, 64, 56, upper(version), Font::Tiny);
}

// ---- screensavers ---------------------------------------------------------------------

void Terrain::step(const ScopeTrace& trace, float level, float dtMs) {
    dtMs = std::min(dtMs, 250.0f);
    time_ += dtMs * 0.001f;
    travel_ += dtMs / 260.0f;
    while (travel_ >= 1.0f) {
        travel_ -= 1.0f;
        head_ = (head_ + kRidges - 1) % kRidges;
        auto& r = ridge_[static_cast<std::size_t>(head_)];
        for (int i = 0; i < kPoints; ++i) {
            const float at = static_cast<float>(i) / static_cast<float>(kPoints - 1);
            const float hill = std::sin(kPi * at);
            const float swell = 0.10f + 0.10f * std::sin(at * 9.0f + time_ * 0.9f) + 0.08f * std::sin(at * 23.0f - time_ * 1.7f);
            float sound = 0.0f;
            if (trace.live) { // the trace covers more points than a ridge: keep its peaks
                const int from = i * ScopeTrace::kPoints / kPoints, to = (i + 1) * ScopeTrace::kPoints / kPoints;
                for (int k = from; k < to; ++k)
                    sound = std::max(sound, static_cast<float>(std::abs(static_cast<int>(trace.y[static_cast<std::size_t>(k)]))) * 0.01f);
                sound *= 0.35f + 0.65f * level;
            }
            const float height = hill * hill * (std::max(0.0f, swell) + sound);
            r[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::clamp(height, 0.0f, 1.0f) * 255.0f);
        }
    }
}

void Terrain::draw(const Canvas& c) const {
    const float drift = 7.0f * std::sin(time_ * 0.11f); // no edge stays on the same column
    constexpr float kFarScale = 1.0f / (1.0f + static_cast<float>(kRidges) * 0.16f);
    const float lift = 7.0f * std::sin(time_ * 0.05f);
    // Far ridges first; each one hides what lies behind it.
    for (int k = kRidges - 1; k >= 0; --k) {
        const float depth = static_cast<float>(k) + travel_;
        const float scale = 1.0f / (1.0f + depth * 0.16f);
        // Flatter than true perspective at the back, or the far ridges would run into one.
        const float near = (scale - kFarScale) / (1.0f - kFarScale), linear = 1.0f - depth / static_cast<float>(kRidges);
        const float y = 17.0f + lift + 39.0f * (0.55f * near + 0.45f * linear);
        const float half = 66.0f * scale + 6.0f, centre = 64.0f + drift * scale;
        const auto& r = ridge_[static_cast<std::size_t>((head_ + k) % kRidges)];
        auto rowAt = [&](int i) { return nearest(y - static_cast<float>(r[static_cast<std::size_t>(i)]) * scale * 0.155f); };
        const float step = 2.0f * half / static_cast<float>(kPoints - 1);
        int x0 = nearest(centre - half), y0 = rowAt(0);
        const int ground = nearest(y) + 1;
        for (int i = 1; i < kPoints; ++i) {
            const int x1 = nearest(centre - half + step * static_cast<float>(i)), y1 = rowAt(i);
            for (int x = x0; x < x1; ++x) {
                const int yy = y0 + (y1 - y0) * (x - x0) / std::max(1, x1 - x0);
                c.fill(x, yy, 1, ground - yy, false);
            }
            c.line(x0, y0, x1, y1);
            x0 = x1;
            y0 = y1;
        }
    }
}

void StarField::place(Star& s, float z) {
    auto next = [&] { return static_cast<float>((seed_ = seed_ * 1664525u + 1013904223u) >> 16) / 65535.0f; };
    s.x = next() * 2.0f - 1.0f;
    s.y = next() * 2.0f - 1.0f;
    s.z = s.before = z;
}

void StarField::step(float level, float dtMs) {
    if (seed_ == 0) {
        seed_ = 0x5eed1u;
        for (std::size_t i = 0; i < stars_.size(); ++i) place(stars_[i], 0.1f + 0.9f * static_cast<float>(i) / static_cast<float>(stars_.size()));
    }
    dtMs = std::min(dtMs, 250.0f);
    const float speed = (0.10f + 0.9f * level * level) * dtMs * 0.001f;
    roll_ += dtMs * 0.00006f * (1.0f + 3.0f * level);
    for (Star& s : stars_) {
        s.before = s.z;
        s.z -= speed;
        if (s.z < 0.05f) place(s, 1.0f);
    }
}

void StarField::draw(const Canvas& c) const {
    const float cs = std::cos(roll_), sn = std::sin(roll_);
    for (const Star& s : stars_) {
        const float x = s.x * cs - s.y * sn, y = s.x * sn + s.y * cs;
        auto at = [&](float z, int& px, int& py) {
            px = nearest(64.0f + x * 26.0f / z);
            py = nearest(32.0f + y * 17.0f / z);
        };
        int x1, y1, x0, y0;
        at(s.z, x1, y1);
        at(std::min(1.0f, s.before + 0.02f), x0, y0);
        if (x1 < -8 || x1 > kWidth + 8 || y1 < -8 || y1 > kHeight + 8) continue;
        c.line(x0, y0, x1, y1);
        if (s.z < 0.3f) c.fill(x1, y1, 2, 2);
    }
}

// ---- die ------------------------------------------------------------------------------

namespace {
struct Vec { float x, y, z; };

// `k`: cosine and sine of yaw, pitch and roll.
Vec rotate(Vec v, const float (&k)[6]) {
    // yaw around y, pitch around x, roll around z; screen y points down
    Vec a{v.x * k[0] + v.z * k[1], v.y, -v.x * k[1] + v.z * k[0]};
    Vec b{a.x, a.y * k[2] - a.z * k[3], a.y * k[3] + a.z * k[2]};
    return {b.x * k[4] - b.y * k[5], b.x * k[5] + b.y * k[4], b.z};
}

// Pips of a face with number `n` around (u, v) in -1..1.
bool pip(int n, float u, float v) {
    constexpr float kAt = 0.52f, kR = 0.24f * 0.24f;
    auto hit = [&](float a, float b) { return (u - a) * (u - a) + (v - b) * (v - b) < kR; };
    if ((n & 1) && hit(0, 0)) return true;
    if (n >= 2 && (hit(-kAt, -kAt) || hit(kAt, kAt))) return true;
    if (n >= 4 && (hit(-kAt, kAt) || hit(kAt, -kAt))) return true;
    return n == 6 && (hit(-kAt, 0) || hit(kAt, 0));
}
} // namespace

void drawDie(const Canvas& c, float cx, float cy, float half, const DiePose& pose, int front) {
    const float k[6] = {std::cos(pose.yaw), std::sin(pose.yaw), std::cos(pose.pitch), std::sin(pose.pitch),
                        std::cos(pose.roll), std::sin(pose.roll)};
    // Six faces: normal and the two directions along the face. Opposite faces add up to seven.
    static constexpr Vec kFace[6][3] = {
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {{0, 0, -1}, {1, 0, 0}, {0, 1, 0}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    const int a = std::clamp(front, 1, 6);
    int b = a % 6 + 1;
    if (a + b == 7) b = b % 6 + 1;
    int d = b % 6 + 1;
    while (d == a || d == 7 - a || d == b || d == 7 - b) d = d % 6 + 1;
    const int number[6] = {a, 7 - a, b, 7 - b, d, 7 - d};

    for (int f = 0; f < 6; ++f) {
        const Vec n = rotate(kFace[f][0], k);
        if (n.z <= 0.04f) continue; // looks away
        const Vec u = rotate(kFace[f][1], k), v = rotate(kFace[f][2], k);
        const float det = u.x * v.y - u.y * v.x;
        if (std::fabs(det) < 0.02f) continue;
        const float ox = cx + n.x * half, oy = cy + n.y * half;
        const float reachX = half * (std::fabs(u.x) + std::fabs(v.x)), reachY = half * (std::fabs(u.y) + std::fabs(v.y));
        // Light from the top left: a face turned to the right or down lies in the shade.
        const float light = -0.6f * n.y + 0.5f * n.z - 0.7f * n.x;
        const Tone tone = light > 0.33f ? Tone::Solid : light > -0.1f ? Tone::Half : Tone::Light;
        const float scale = 1.0f / (det * half);
        for (int x = nearest(ox - reachX); x <= nearest(ox + reachX); ++x) {
            for (int y = nearest(oy - reachY); y <= nearest(oy + reachY); ++y) {
                const float px = static_cast<float>(x) - ox, py = static_cast<float>(y) - oy;
                const float s = (px * v.y - py * v.x) * scale, t = (py * u.x - px * u.y) * scale;
                const float as = std::fabs(s), at = std::fabs(t);
                if (as > 0.95f || at > 0.95f) continue;
                const float qs = as - 0.72f, qt = at - 0.72f; // rounded corners
                if (qs > 0.0f && qt > 0.0f && qs * qs + qt * qt > 0.053f) continue;
                if (pip(number[f], s, t)) {
                    if (tone == Tone::Light) c.dot(x, y);
                } else {
                    c.shade(x, y, y + 1, tone);
                }
            }
        }
    }
}

void drawBurst(const Canvas& c, int cx, int cy, float t) {
    if (t <= 0.0f || t >= 1.0f) return;
    const float out = easeOut(t), in = easeOut(std::max(0.0f, t * 1.5f - 0.5f));
    for (int i = 0; i < 14; ++i) {
        const float a = 2.0f * kPi * (static_cast<float>(i) + 0.35f * static_cast<float>(i % 3)) / 14.0f;
        const float far = (i & 1) ? 21.0f : 15.0f;
        const float x = std::cos(a), y = std::sin(a) * 0.8f;
        const float r1 = 17.0f + far * out, r0 = 17.0f + far * in;
        c.line(cx + nearest(x * r0), cy + nearest(y * r0), cx + nearest(x * r1), cy + nearest(y * r1));
    }
}

} // namespace zero::ui
