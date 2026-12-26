// ZERO-OS — OLED screenshot tool (simulator).
//
// Drives the hardware-independent PanelModel through its screens and lets the
// panel's own view draw them into the same Ssd1306Display framebuffer the panel
// worker flushes to the real SSD1306 (128x64), written as PNG files or as one
// labelled contact sheet, so documentation shows exactly what the firmware
// draws. The scope and the meter show real output of the engine named on the
// screen, rendered here.
// This is a SIMULATOR render: it is not a photograph of a physical OLED.
//
// Usage: zero-oled-shot [--presets DIR] [--engine ID] [--out DIR] [--scale N]
//                       [--sheet FILE] [--sheet-scale N] [--only NAME] [--raw FILE]
//                       [--cards FILE] [--movie DIR]
//   --engine  use this engine on every screen instead of the built-in choice
//   --out     one PNG per screen (default: the current directory)
//   --sheet   write the contact sheet to FILE; separate PNGs only with --out
//   --only    just the screens whose name contains NAME
//   --raw     append the plain 1 KB framebuffers to FILE, for pixel-exact review
//   --cards   write a sheet with the card of every engine to FILE
//   --movie   write a guided tour as numbered PNG frames (25 per second) into
//             DIR; docs/PANEL.md has the ffmpeg line that makes the GIF of them
// RANDOM rolls differ from run to run, as they do on the unit.
#include "audio/scope_tap.h"
#include "core/engine_registry.h"
#include "ui/gfx.h"
#include "ui/panel_model.h"
#include "ui/panel_view.h"
#include "ui/panel_telemetry.h"
#include "ui/ssd1306.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

using namespace zero;
using namespace zero::ui;

namespace {

std::uint32_t crc32(const std::uint8_t* data, std::size_t n, std::uint32_t crc = 0) {
    static std::uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    crc = ~crc;
    for (std::size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 24));
    v.push_back(static_cast<std::uint8_t>(x >> 16));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
    v.push_back(static_cast<std::uint8_t>(x));
}

void chunk(std::vector<std::uint8_t>& png, const char* type, const std::vector<std::uint8_t>& body) {
    put32(png, static_cast<std::uint32_t>(body.size()));
    std::vector<std::uint8_t> td(type, type + 4);
    td.insert(td.end(), body.begin(), body.end());
    png.insert(png.end(), td.begin(), td.end());
    put32(png, crc32(td.data(), td.size()));
}

// Deflate with fixed codes: long runs and repeated rows, which is all these
// pictures consist of, shrink to almost nothing.
class Deflate {
public:
    explicit Deflate(std::vector<std::uint8_t>& out) : out_(out) {}
    void compress(const std::vector<std::uint8_t>& in) {
        bits(1, 1);
        bits(1, 2);
        constexpr std::size_t kHash = 1u << 15, kWindow = 32768;
        std::vector<std::int32_t> head(kHash, -1), before(in.size(), -1);
        auto key = [&](std::size_t i) { return (in[i] * 2654435761u ^ in[i + 1] * 40503u ^ in[i + 2] * 2246822519u) >> 7 & (kHash - 1); };
        std::size_t i = 0;
        while (i < in.size()) {
            std::size_t best = 0, from = 0;
            if (i + 3 < in.size()) {
                int tries = 64;
                for (std::int32_t c = head[key(i)]; c >= 0 && i - static_cast<std::size_t>(c) <= kWindow && tries-- > 0; c = before[static_cast<std::size_t>(c)]) {
                    std::size_t n = 0;
                    while (n < 258 && i + n < in.size() && in[static_cast<std::size_t>(c) + n] == in[i + n]) ++n;
                    if (n > best) { best = n; from = static_cast<std::size_t>(c); }
                    if (n == 258) break;
                }
            }
            const std::size_t step = best >= 4 ? best : 1;
            if (best >= 4) match(best, i - from);
            else symbol(in[i]);
            for (std::size_t k = 0; k < step; ++k, ++i)
                if (i + 3 < in.size()) { before[i] = head[key(i)]; head[key(i)] = static_cast<std::int32_t>(i); }
        }
        symbol(256);
        if (used_) out_.push_back(static_cast<std::uint8_t>(hold_));
    }

private:
    void bits(std::uint32_t v, int n) {
        hold_ |= v << used_;
        for (used_ += n; used_ >= 8; used_ -= 8, hold_ >>= 8) out_.push_back(static_cast<std::uint8_t>(hold_));
    }
    void code(std::uint32_t v, int n) { // Huffman codes go in with their top bit first
        std::uint32_t r = 0;
        for (int k = 0; k < n; ++k) r |= (v >> k & 1u) << (n - 1 - k);
        bits(r, n);
    }
    void symbol(unsigned s) {
        if (s < 144) code(0x30 + s, 8);
        else if (s < 256) code(0x190 + s - 144, 9);
        else if (s < 280) code(s - 256, 7);
        else code(0xC0 + s - 280, 8);
    }
    void match(std::size_t length, std::size_t distance) {
        static constexpr unsigned kLen[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
        static constexpr int kLenBits[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
        static constexpr unsigned kDist[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
        int l = 28, d = 29;
        while (kLen[l] > length) --l;
        while (kDist[d] > distance) --d;
        symbol(257u + static_cast<unsigned>(l));
        bits(static_cast<std::uint32_t>(length - kLen[l]), kLenBits[l]);
        code(static_cast<std::uint32_t>(d), 5);
        bits(static_cast<std::uint32_t>(distance - kDist[d]), d < 4 ? 0 : d / 2 - 1);
    }
    std::vector<std::uint8_t>& out_;
    std::uint32_t hold_ = 0;
    int used_ = 0;
};

// The few colours a dot-matrix picture needs.
enum Ink : std::uint8_t { kPaper, kBezel, kDark, kLit, kJoin, kEdge, kInkCount };
constexpr std::uint8_t kPalette[kInkCount][3] = {
    {11, 14, 22}, {4, 6, 9}, {9, 13, 18}, {150, 214, 255}, {112, 164, 198}, {24, 36, 46}};

struct Image {
    unsigned w = 0, h = 0;
    std::vector<std::uint8_t> ink;
    Image(unsigned width, unsigned height, Ink fill) : w(width), h(height), ink(static_cast<std::size_t>(width) * height, fill) {}
    void put(unsigned x, unsigned y, Ink i) {
        if (x < w && y < h) ink[static_cast<std::size_t>(y) * w + x] = i;
    }
};

// PNG with a palette and four bits per pixel.
bool writePng(const std::string& path, const Image& img) {
    std::vector<std::uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(img.w / 2 + 2) * img.h);
    for (unsigned y = 0; y < img.h; ++y) {
        raw.push_back(0); // filter: none
        const std::uint8_t* row = img.ink.data() + static_cast<std::size_t>(y) * img.w;
        for (unsigned x = 0; x < img.w; x += 2)
            raw.push_back(static_cast<std::uint8_t>(row[x] << 4 | (x + 1 < img.w ? row[x + 1] : 0)));
    }
    std::vector<std::uint8_t> z = {0x78, 0x01};
    Deflate(z).compress(raw);
    std::uint32_t a = 1, b = 0;
    for (std::uint8_t c : raw) {
        a = (a + c) % 65521u;
        b = (b + a) % 65521u;
    }
    put32(z, (b << 16) | a);

    std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}, ihdr, plte;
    put32(ihdr, img.w);
    put32(ihdr, img.h);
    ihdr.insert(ihdr.end(), {4, 3, 0, 0, 0});
    for (const auto& c : kPalette) plte.insert(plte.end(), c, c + 3);
    chunk(png, "IHDR", ihdr);
    chunk(png, "PLTE", plte);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", {});
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

// Framebuffer -> scaled picture with a dot-matrix look: a thin seam between
// the pixels, as on the glass, and a bezel of two display pixels around it.
void blit(Image& img, unsigned x0, unsigned y0, const Ssd1306Display& d, unsigned scale) {
    const unsigned pad = 2 * scale;
    const int W = static_cast<int>(Ssd1306Display::kWidth), H = static_cast<int>(Ssd1306Display::kHeight);
    for (unsigned y = 0; y < static_cast<unsigned>(H) * scale + 2 * pad; ++y)
        for (unsigned x = 0; x < static_cast<unsigned>(W) * scale + 2 * pad; ++x) img.put(x0 + x, y0 + y, kBezel);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (unsigned sy = 0; sy < scale; ++sy)
                for (unsigned sx = 0; sx < scale; ++sx) {
                    const bool right = scale >= 4 && sx == scale - 1, below = scale >= 4 && sy == scale - 1;
                    Ink ink = kDark;
                    if (d.pixel(x, y)) {
                        const bool joined = d.pixel(x + right, y) && d.pixel(x, y + below) && d.pixel(x + right, y + below);
                        ink = !right && !below ? kLit : joined ? kJoin : kEdge;
                    }
                    img.put(x0 + pad + static_cast<unsigned>(x) * scale + sx, y0 + pad + static_cast<unsigned>(y) * scale + sy, ink);
                }
}

// Caption under a sheet cell, in the panel's own face at 2x.
void caption(Image& img, unsigned x0, unsigned y0, const std::string& text) {
    unsigned x = x0;
    for (char c : text) {
        const Glyph& g = glyph(Font::Text, c);
        for (unsigned i = 0; i < g.width; ++i)
            for (unsigned row = 0; row < 12; ++row)
                if ((g.col[i] >> row) & 1u)
                    for (unsigned k = 0; k < 4; ++k) img.put(x + i * 2 + k % 2, y0 + row * 2 + k / 2, kLit);
        x += (g.width + 1u) * 2;
    }
}

struct Step {
    const char* file;
    const char* label;
    const char* engine; // "a|b" = the first one this build has
    const char* preset; // file name without .json, "" = the engine's own start patch
    int menu;           // Home entry to open, -1 = stay on Home
    const char* keys;   // n/p = turn clockwise/back, s = push, b = long push (0.4 s apart);
                        // S = a push right after the last key; @NAME; = turn to the SOUND page of that
                        // name, #NAME; = to that parameter of the page; '.' = one frame of 40 ms, which
                        // also means: take the picture right there, not when everything has settled
    unsigned telemetry; // scriptedTelemetry() step
    const char* extra;  // u = a user preset exists, c = CC moves macro 1, m = MIDI lamp off, q = no notes,
                        // z = asleep, 0 = boot splash, t/r = screensaver, 1..5 = scope picture
};

constexpr int kE = static_cast<int>(HomeItem::Engine), kP = static_cast<int>(HomeItem::Preset),
              kR = static_cast<int>(HomeItem::Random), kO = static_cast<int>(HomeItem::Sound),
              kM = static_cast<int>(HomeItem::Macros), kS = static_cast<int>(HomeItem::Save),
              kF = static_cast<int>(HomeItem::Performance), kT = static_cast<int>(HomeItem::Settings);

const Step kSteps[] = {
    {"oled-splash", "BOOT", "chorus_poly", "", -1, "............", 0, "0qm"},
    {"oled-home", "HOME", "chorus_poly", "", -1, "", 2, "2"},
    {"oled-home-menu", "HOME - TURN TO CHOOSE", "ladder_mono", "", -1, "nnn", 2, "1"},
    {"oled-home-spectrum", "SCOPE - SPECTRUM", "hypersaw|fm6", "", -1, "", 2, "4"},
    {"oled-home-mirror", "SCOPE - MIRROR", "drum", "", -1, "n", 2, "3"},
    {"oled-home-xy", "SCOPE - XY", "phase", "", -1, "nn", 2, "5"},
    {"oled-home-idle", "HOME - SILENT", "westcoast", "", -1, "nnnn", 1, "qm"},
    {"oled-home-cc", "HOME - A CC MOVES A MACRO", "chorus_poly", "", -1, "", 2, "c"},
    {"oled-xrun-home", "HOME - SOMETHING IS WRONG", "westcoast", "", -1, "nnnnnn", 5, ""},
    {"oled-engine", "ENGINE", "chorus_poly", "", kE, "", 2, ""},
    {"oled-engine-turn", "ENGINE - TURN", "chorus_poly", "", kE, "nnn", 2, ""},
    {"oled-engine-slide", "ENGINE - ON THE MOVE", "chorus_poly", "", kE, "nn..", 2, ""},
    {"oled-engine-card", "ENGINE - CHOSEN", "chorus_poly", "", kE, "nns........", 2, ""},
    {"oled-engine-wipe", "ENGINE - CARD LEAVES", "chorus_poly", "", kE, "ppps............", 2, ""},
    {"oled-preset", "PRESET", "westcoast", "", kP, "nnn", 2, ""},
    {"oled-preset-user", "PRESET - YOUR OWN", "analog", "", kP, "", 2, "u"},
    {"oled-random", "RANDOM", "chorus_poly", "", kR, "", 2, ""},
    {"oled-random-roll", "RANDOM - ROLLING", "chorus_poly", "", kR, "s.....", 2, ""},
    {"oled-random-landed", "RANDOM - LANDED", "chorus_poly", "", kR, "sL........", 2, ""},
    {"oled-random-section", "RANDOM - ONE SECTION", "chorus_poly", "", kR, "snnnnn", 2, ""},
    {"oled-sound-wave", "SOUND - OSCILLATOR", "analog", "", kO, "", 2, ""},
    {"oled-sound-filter", "SOUND - FILTER", "chorus_poly", "", kO, "@FILTER;", 2, ""},
    {"oled-sound-cutoff", "SOUND - CUTOFF", "chorus_poly", "", kO, "@FILTER;s#CUTOFF;", 2, ""},
    {"oled-sound-env", "SOUND - ENVELOPE", "chorus_poly", "", kO, "@ENV;", 2, ""},
    {"oled-sound-env-edit", "SOUND - EDIT", "chorus_poly", "", kO, "@ENV;s#DECAY;snn", 2, ""},
    {"oled-sound-algorithm", "SOUND - FM ALGORITHM", "fm6", "", kO, "", 2, ""},
    {"oled-sound-algorithm-edit", "SOUND - CHOOSE AN ALGORITHM", "fm6", "", kO, "ssnnnn", 2, ""},
    {"oled-sound-dials", "SOUND - DIALS", "chorus_poly", "", kO, "@FX 2;", 2, ""},
    {"oled-sound-dial-edit", "SOUND - ONE DIAL", "chorus_poly", "", kO, "@FX;snsnnn", 2, ""},
    {"oled-sound-list", "SOUND - A LIST", "lofi", "", kO, "ss", 2, ""},
    {"oled-sound-roll", "SOUND - DOUBLE PUSH ROLLS A PAGE", "chorus_poly", "", kO, "@FILTER;sS...", 2, ""},
    {"oled-macros", "MACROS", "chorus_poly", "", kM, "", 2, ""},
    {"oled-macro-edit", "MACROS - EDIT", "chorus_poly", "", kM, "nsnnnn", 2, ""},
    {"oled-save", "SAVE", "chorus_poly", "", kS, "", 2, ""},
    {"oled-save-user", "SAVE - YOUR OWN PRESET", "chorus_poly", "", kS, "n", 2, "u"},
    {"oled-save-confirm", "SAVE - CONFIRM", "chorus_poly", "", kS, "nnsn", 2, "u"},
    {"oled-saved", "SAVED", "chorus_poly", "", kS, "s", 2, "2"},
    {"oled-performance", "PERFORMANCE", "chorus_poly", "", kF, "", 2, ""},
    {"oled-xrun", "PERFORMANCE - ALERT", "chorus_poly", "", kF, "", 5, ""},
    {"oled-performance-details", "PERFORMANCE - DETAILS", "chorus_poly", "", kF, "s", 2, ""},
    {"oled-voice-cap", "PERFORMANCE - ALL VOICES", "chorus_poly", "", kF, "", 3, ""},
    {"oled-settings", "SETTINGS", "chorus_poly", "", kT, "", 2, ""},
    {"oled-settings-edit", "SETTINGS - EDIT", "chorus_poly", "", kT, "s", 2, ""},
    {"oled-settings-more", "SETTINGS - PERIOD", "chorus_poly", "", kT, "nnnnnnsp", 2, ""},
    {"oled-saver", "IDLE - TERRAIN", "chorus_poly", "", -1, "", 2, "t"},
    {"oled-saver-stars", "IDLE - STARS", "chorus_poly", "", -1, "", 2, "r"},
    {"oled-sleep", "SLEEP", "chorus_poly", "", -1, "", 1, "qmz"},
};

// Plays a phrase on the panel's engine and leaves the scope and meter as the
// panel worker would have them.
void playInto(PanelModel& panel, std::uint64_t& now, PanelView& saver, Ssd1306Display& display) {
    SynthEngine* e = panel.engine();
    if (!e) return;
    ScopeTap tap;
    tap.configure(44100);
    tap.enable(true);
    ScopeView view;
    const ScopeMode mode = panel.saverActive() ? ScopeMode::Line : panel.settings().scope;
    constexpr unsigned kBlock = 256;
    std::vector<float> l(kBlock), r(kBlock), left(ScopeView::kSamples), right(ScopeView::kSamples);
    std::vector<std::int16_t> pcm(kBlock * 2);
    constexpr int kChord[] = {45, 57};
    constexpr int kBeat[] = {36, 42, 38, 42}; // bass drum, hat, snare, hat
    const bool drums = mode == ScopeMode::Mirror && !panel.saverActive();
    const int every = drums ? 24 : 30;
    const int blocks = mode == ScopeMode::Mirror || panel.saverActive() ? 480 : 260;
    for (int b = 0; b < blocks; ++b) {
        // Struck again now and then, so plucked engines are still sounding at the end.
        if (b % every == 0) {
            const float velocity = b / every % 2 ? 0.5f : 0.9f;
            if (drums) {
                e->noteOn(kBeat[b / every % 4], velocity);
            } else {
                for (int note : kChord) e->noteOff(note);
                for (int note : kChord) e->noteOn(note, velocity);
            }
        }
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        e->process(l.data(), r.data(), kBlock);
        float peak = 0.0f;
        for (unsigned i = 0; i < kBlock; ++i) {
            const float a = std::clamp(l[i], -1.0f, 1.0f), c = std::clamp(r[i], -1.0f, 1.0f);
            peak = std::max({peak, std::fabs(a), std::fabs(c)});
            pcm[2 * i] = static_cast<std::int16_t>(a * 32767.0f);
            pcm[2 * i + 1] = static_cast<std::int16_t>(c * 32767.0f);
        }
        tap.push(pcm.data(), kBlock, peak);
        if (b % 10 != 9) continue;
        now += 58;
        panel.tick(now);
        panel.feedOutput(tap.takePeak());
        if (tap.read(left.data(), right.data(), ScopeView::kSamples))
            panel.setScope(view.update(mode, left.data(), right.data(), 58.0f));
        if (panel.saverActive()) saver.draw(panel, display);
    }
}

std::string firstAvailable(const std::string& ids) {
    for (std::size_t from = 0; from < ids.size();) {
        const std::size_t to = std::min(ids.find('|', from), ids.size());
        const std::string id = ids.substr(from, to - from);
        for (const std::string& have : EngineRegistry::instance().engineIds())
            if (have == id) return id;
        from = to + 1;
    }
    return ids;
}

// The card every engine shows when it is chosen, six in a row, in the order of
// the browser.
bool writeCards(const std::string& path, const std::string& presets, unsigned scale) {
    PanelModel panel(EngineRegistry::instance(), presets);
    const auto cards = panel.engineCards();
    constexpr unsigned kCols = 6, kGap = 12;
    const unsigned cellW = 132 * scale, cellH = 68 * scale;
    const unsigned rows = static_cast<unsigned>((cards.size() + kCols - 1) / kCols);
    Image page(kGap + kCols * (cellW + kGap), kGap + rows * (cellH + kGap), kPaper);
    std::uint64_t now = 1000;
    for (std::size_t i = 0; i < cards.size(); ++i) {
        // Come from the engine before it: choosing the one that plays shows no card.
        PanelView view;
        Ssd1306Display display;
        auto frame = [&](unsigned ms) { now += ms; panel.tick(now); view.draw(panel, display); };
        auto press = [&](PanelAction a) { frame(400); panel.handleAction(a); };
        if (!panel.selectEngine(cards[(i + cards.size() - 1) % cards.size()].id)) return false;
        while (panel.screen() != PanelScreen::Home) press(PanelAction::Back);
        while (panel.menuIndex() != kE) press(PanelAction::Next);
        press(PanelAction::Select);
        frame(1000);
        press(PanelAction::Next);
        press(PanelAction::Select);
        if (panel.engineInfo().id != cards[i].id) return false;
        for (int k = 0; k < 9; ++k) frame(40);
        blit(page, kGap + static_cast<unsigned>(i) % kCols * (cellW + kGap), kGap + static_cast<unsigned>(i) / kCols * (cellH + kGap), display, scale);
        frame(5000);
    }
    return writePng(path, page);
}

// A tour of the panel at 25 frames per second, with the engine really playing:
// the scope, the meter, the lamp and the rolled sound are its own.
struct Cue {
    char key;  // n/p/s/b/L as in Step, '-' = nothing, others: see the switch in writeMovie()
    int after; // frames until the next cue
};
// clang-format off
const Cue kTour[] = {
    {'-', 34}, {'-', 34},                                             // splash, Home with the scope
    {'s', 20},                                                        // ENGINE
    {'n', 8}, {'n', 8}, {'n', 8}, {'p', 14}, {'s', 56},               // three cards on, one back, choose it
    {'n', 6}, {'n', 9}, {'s', 14}, {'s', 1}, {'L', 34},               // RANDOM: roll until it lands
    {'b', 12}, {'n', 8}, {'s', 14},                                   // SOUND
    {'@', 12}, {'s', 7}, {'#', 7}, {'s', 7},                          // the filter page, its cutoff
    {'+', 5}, {'*', 14}, {'s', 9}, {'b', 7}, {'b', 16},               // sweep it down and up
    {'h', 32}, {'h', 38},                                             // Home, two more scope pictures
    {'p', 5}, {'p', 5}, {'p', 8}, {'s', 14}, {'<', 14}, {'s', 74},    // ENGINE again, backwards into the simulators
};
// clang-format on

bool writeMovie(const std::string& dir, const std::string& presets, unsigned scale) {
    PanelModel panel(EngineRegistry::instance(), presets);
    if (!panel.selectEngine("chorus_poly")) return false;
    PanelSettings settings = panel.settings();
    settings.scope = ScopeMode::Fill;
    panel.setSettings(settings);
    PanelView view;
    Ssd1306Display display;
    ScopeTap tap;
    tap.configure(44100);
    tap.enable(true);
    ScopeView scope;
    constexpr unsigned kBlock = 256;
    std::vector<float> l(kBlock), r(kBlock), left(ScopeView::kSamples), right(ScopeView::kSamples);
    std::vector<std::int16_t> pcm(kBlock * 2);
    static constexpr int kBass[] = {45, 45, 48, 43}, kUpper[] = {60, 64, 67, 59};
    std::uint64_t now = 1000;
    unsigned count = 0, owed = 0;
    bool ok = true;

    auto frame = [&] {
        now += 40;
        panel.tick(now);
        panel.pollPreview();
        if (panel.working()) panel.work(panel.rolling() ? 0.8f : 20.0f); // a roll takes about a second on the unit
        if (SynthEngine* e = panel.engine()) {
            const unsigned beat = count / 13, at = count % 13;
            const int bass = kBass[beat % 4], upper = kUpper[beat % 4];
            if (at == 0) { e->noteOn(bass, 0.9f); e->noteOn(upper, 0.7f); panel.noteMidiActivity(); }
            if (at == 10) { e->noteOff(bass); e->noteOff(upper); }
            for (owed += 1764; owed >= kBlock; owed -= kBlock) { // 40 ms at 44.1 kHz
                std::fill(l.begin(), l.end(), 0.0f);
                std::fill(r.begin(), r.end(), 0.0f);
                e->process(l.data(), r.data(), kBlock);
                float peak = 0.0f;
                for (unsigned i = 0; i < kBlock; ++i) {
                    const float a = std::clamp(l[i], -1.0f, 1.0f), c = std::clamp(r[i], -1.0f, 1.0f);
                    peak = std::max({peak, std::fabs(a), std::fabs(c)});
                    pcm[2 * i] = static_cast<std::int16_t>(a * 32767.0f);
                    pcm[2 * i + 1] = static_cast<std::int16_t>(c * 32767.0f);
                }
                tap.push(pcm.data(), kBlock, peak);
            }
            panel.feedOutput(tap.takePeak());
            if (tap.read(left.data(), right.data(), ScopeView::kSamples))
                panel.setScope(scope.update(panel.settings().scope, left.data(), right.data(), 40.0f));
            if (count % 5 == 0) {
                PanelTelemetry t = scriptedTelemetry(2);
                t.generation = 1000 + count;
                panel.setTelemetry(t);
                panel.sampleLoad();
            }
        }
        view.draw(panel, display);
        Image single(132 * scale, 68 * scale, kBezel);
        blit(single, 0, 0, display, scale);
        char name[32];
        std::snprintf(name, sizeof(name), "/frame-%04u.png", count++);
        ok = writePng(dir + name, single) && ok;
    };
    auto turnTo = [&](bool page, const std::string& name) {
        for (int guard = 0; guard < 60; ++guard) {
            const ParamPage& at = panel.pages()[static_cast<std::size_t>(panel.soundPage())];
            const std::string& have = page ? at.title : at.slots[static_cast<std::size_t>(std::max(0, panel.soundSlot()))].label;
            if (have.compare(0, name.size(), name) == 0) break;
            panel.handleAction(PanelAction::Next);
            for (int k = 0; k < 5; ++k) frame();
        }
    };

    panel.tick(now);
    panel.startSplash("version " ZERO_OS_VERSION, 1300);
    for (const Cue& cue : kTour) {
        switch (cue.key) {
        case 'n': panel.handleAction(PanelAction::Next); break;
        case 'p': panel.handleAction(PanelAction::Prev); break;
        case 's': panel.handleAction(PanelAction::Select); break;
        case 'b':
        case 'h': panel.handleAction(PanelAction::Back); break;
        case 'L':
            for (int guard = 0; panel.rolling() && guard < 60; ++guard) frame();
            break;
        case '@': turnTo(true, "FILTER"); break;
        case '#': turnTo(false, "CUTOFF"); break;
        case '+':
        case '*':
            for (int k = 0; k < (cue.key == '+' ? 14 : 20); ++k) { panel.handleAction(cue.key == '+' ? PanelAction::Prev : PanelAction::Next); frame(); }
            break;
        case '<': // back past the first card to the last one
            for (int guard = 0; panel.engineCards()[static_cast<std::size_t>(panel.cursor())].id != "brown" && guard < 60; ++guard) {
                panel.handleAction(PanelAction::Prev);
                for (int k = 0; k < 7; ++k) frame();
            }
            break;
        default: break;
        }
        for (int k = 0; k < cue.after; ++k) frame();
    }
    std::printf("wrote %u frames to %s\n", count, dir.c_str());
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    std::string presets = "presets", engine, out, sheet, only, raw, cards, movie;
    unsigned int scale = 6, sheetScale = 3;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--presets" && i + 1 < argc) presets = argv[++i];
        else if (a == "--engine" && i + 1 < argc) engine = argv[++i];
        else if (a == "--out" && i + 1 < argc) out = argv[++i];
        else if (a == "--scale" && i + 1 < argc) scale = static_cast<unsigned int>(std::atoi(argv[++i]));
        else if (a == "--sheet" && i + 1 < argc) sheet = argv[++i];
        else if (a == "--sheet-scale" && i + 1 < argc) sheetScale = static_cast<unsigned int>(std::atoi(argv[++i]));
        else if (a == "--only" && i + 1 < argc) only = argv[++i];
        else if (a == "--raw" && i + 1 < argc) raw = argv[++i];
        else if (a == "--cards" && i + 1 < argc) cards = argv[++i];
        else if (a == "--movie" && i + 1 < argc) movie = argv[++i];
        else { std::fprintf(stderr, "unknown or incomplete option %s (see the top of tools/oled_shot.cpp)\n", a.c_str()); return 2; }
    }
    if (scale < 1 || scale > 16) scale = 6;
    if (sheetScale < 1 || sheetScale > 8) sheetScale = 3;
    if (out.empty() && sheet.empty() && raw.empty() && cards.empty() && movie.empty()) out = ".";

    EngineRegistry::instance().registerBuiltinEngines();
    if (!cards.empty() || !movie.empty()) {
        if (!cards.empty() && !writeCards(cards, presets, sheetScale)) { std::fprintf(stderr, "cannot write %s\n", cards.c_str()); return 1; }
        if (!movie.empty() && !writeMovie(movie, presets, scale)) { std::fprintf(stderr, "cannot write %s\n", movie.c_str()); return 1; }
        if (out.empty() && sheet.empty() && raw.empty()) return 0;
    }
    std::vector<const Step*> chosen;
    for (const Step& st : kSteps)
        if (std::string(st.file).find(only) != std::string::npos) chosen.push_back(&st);

    constexpr unsigned kCols = 4, kGapX = 20;
    const unsigned cellW = 132 * sheetScale, cellH = 68 * sheetScale, pitchY = cellH + 46;
    const unsigned rows = static_cast<unsigned>((chosen.size() + kCols - 1) / kCols);
    Image page(kGapX + kCols * (cellW + kGapX), kGapX + rows * pitchY, kPaper);
    std::FILE* frames = raw.empty() ? nullptr : std::fopen(raw.c_str(), "wb");

    int failures = 0;
    for (std::size_t index = 0; index < chosen.size(); ++index) {
        const Step& st = *chosen[index];
        const std::string id = engine.empty() ? firstAvailable(st.engine) : engine;
        const std::string extra = st.extra;
        auto has = [&](char c) { return extra.find(c) != std::string::npos; };
        PanelModel panel(EngineRegistry::instance(), presets);
        char userRoot[] = "/tmp/zero-oled-shot-XXXXXX";
        if (!mkdtemp(userRoot)) { std::perror("mkdtemp"); return 1; }
        if (!panel.selectEngine(id)) { std::fprintf(stderr, "unknown engine %s\n", id.c_str()); return 2; }
        panel.setUserPresetRoot(userRoot);
        PanelSettings settings = panel.settings();
        for (int k = 0; k < kScopeModeCount; ++k)
            if (has(static_cast<char>('1' + k))) settings.scope = static_cast<ScopeMode>(k);
        settings.saver = has('r') ? SaverMode::Stars : SaverMode::Terrain;
        panel.setSettings(settings);

        PanelView view;
        Ssd1306Display display;
        std::uint64_t now = 1000;
        panel.tick(now);
        auto frame = [&](unsigned ms) {
            now += ms;
            panel.tick(now);
            view.draw(panel, display);
        };
        auto finishWork = [&] {
            for (int guard = 0; panel.working() && guard < 4000; ++guard) {
                frame(40);
                panel.work(20.0f);
            }
        };
        const auto names = panel.presetNames();
        for (unsigned i = 0; i < names.size(); ++i)
            if (names[i] == st.preset) panel.loadPreset(i);
        auto press = [&](PanelAction a, unsigned after = 400) {
            now += after;
            panel.tick(now);
            panel.handleAction(a);
            view.draw(panel, display);
        };
        auto open = [&](int item) {
            while (panel.menuIndex() != item) press(PanelAction::Next);
            press(PanelAction::Select);
            frame(1000);
            finishWork();
        };
        if (has('u')) { // store the sound twice, so there is something to list, replace and delete
            for (int i = 0; i < 2; ++i) { open(kS); press(PanelAction::Select); }
        }
        // A machine that has been playing for a while: the load graph has a past.
        PanelTelemetry t = scriptedTelemetry(st.telemetry);
        for (unsigned i = 0; i < PanelModel::kLoadHistory; ++i) {
            PanelTelemetry past = t;
            const float wave = 0.5f + 0.5f * std::sin(static_cast<float>(i) * 0.31f) * std::sin(static_cast<float>(i) * 0.097f + 1.0f);
            past.generation = 1000 + i;
            past.xruns = past.lateBlocks = 0;
            past.renderLoadPercent = static_cast<unsigned>(static_cast<float>(t.renderLoadPercent) * (0.45f + 0.5f * wave));
            panel.setTelemetry(past);
            panel.sampleLoad();
        }
        now += 2000;
        panel.tick(now);
        t.generation = 2000;
        panel.setTelemetry(t);
        panel.sampleLoad();
        if (has('t') || has('r')) panel.setScreenState(ScreenState::Dimmed);
        if (!has('q')) playInto(panel, now, view, display);
        frame(5000);
        if (st.menu >= 0) open(st.menu);
        if (has('0')) panel.startSplash("version " ZERO_OS_VERSION, 1300);
        bool settled = true;
        for (const char* k = st.keys; *k; ++k) {
            settled = *k != '.';
            switch (*k) {
            case 's': press(PanelAction::Select); break;
            case 'S': press(PanelAction::Select, 100); break;
            case 'b': press(PanelAction::Back); break;
            case 'n': press(PanelAction::Next); break;
            case 'p': press(PanelAction::Prev); break;
            case '@':
            case '#': {
                const char* end = std::find(k, k + std::string(k).size(), ';');
                const std::string name(k + 1, end);
                const auto& pages = panel.pages();
                auto here = [&] {
                    const ParamPage& at = pages[static_cast<std::size_t>(panel.soundPage())];
                    const std::string& have = *k == '@' ? at.title : at.slots[static_cast<std::size_t>(std::max(0, panel.soundSlot()))].label;
                    return have.compare(0, name.size(), name) == 0;
                };
                for (int guard = 0; !here() && guard < 100; ++guard) press(PanelAction::Next);
                k = end;
                break;
            }
            case 'L': // finish a roll at once and look at the first frames after it
                for (int guard = 0; panel.rolling() && guard < 4000; ++guard) { frame(1); panel.work(20.0f); }
                break;
            case '.': frame(40); break;
            }
            panel.settlePreview();
        }
        if (settled) finishWork();
        if (st.telemetry == 5) panel.tick(now += 100);
        ParamMirror mirror;
        if (has('c')) { // a controller turns macro 1 while Home is showing
            mirror.publishAll(*panel.engine());
            panel.setParamMirror(&mirror);
            for (int i = 0; i < 40; ++i) { mirror.publishAll(*panel.engine()); panel.pollMirror(); }
            panel.engine()->setParameter(panel.macroId(0), 0.62f);
            mirror.publishAll(*panel.engine());
            panel.pollMirror();
        }
        if (has('z')) panel.setScreenState(ScreenState::Sleep);
        for (int i = 0; i < 20 && settled; ++i) frame(40);
        if (!has('m')) panel.noteMidiActivity();
        if (settled) frame(1);

        if (frames) std::fwrite(display.frame(), 1, 1024, frames);
        if (!out.empty()) {
            Image single(132 * scale, 68 * scale, kBezel);
            blit(single, 0, 0, display, scale);
            const std::string path = out + "/" + st.file + ".png";
            if (!writePng(path, single)) {
                std::fprintf(stderr, "cannot write %s\n", path.c_str());
                ++failures;
            } else {
                std::printf("wrote %s (engine=%s telemetry=%s)\n", path.c_str(), id.c_str(), scriptedTelemetryName(st.telemetry));
            }
        }
        const unsigned col = static_cast<unsigned>(index) % kCols, row = static_cast<unsigned>(index) / kCols;
        const unsigned x0 = kGapX + col * (cellW + kGapX), y0 = kGapX + row * pitchY;
        blit(page, x0, y0, display, sheetScale);
        caption(page, x0 + 4, y0 + cellH + 8, st.label);

        // The scratch user presets: only what this run created.
        for (const PresetEntry& e : panel.presets())
            if (e.group == PresetList::kUser) ::unlink(e.path.c_str());
        ::rmdir((std::string(userRoot) + "/" + id).c_str());
        ::rmdir(userRoot);
    }
    if (frames) std::fclose(frames);
    if (!sheet.empty()) {
        if (!writePng(sheet, page)) {
            std::fprintf(stderr, "cannot write %s\n", sheet.c_str());
            ++failures;
        } else {
            std::printf("wrote %s (%zu screens)\n", sheet.c_str(), chosen.size());
        }
    }
    return failures == 0 ? 0 : 1;
}
