// ZERO-OS — OLED screenshot tool (simulator).
//
// Drives the hardware-independent PanelModel through its screens and draws
// each one into the same Ssd1306Display framebuffer the panel worker flushes
// to the real SSD1306 (128x64, 8 px text rows). The framebuffer is written as
// a PNG so documentation shows exactly what the firmware draws. This is a
// SIMULATOR render: it is not a photograph of a physical OLED.
//
// Usage: zero-oled-shot [--presets DIR] [--engine ID] [--out DIR] [--scale N]
#include "core/engine_registry.h"
#include "ui/panel_model.h"
#include "ui/panel_view.h"
#include "ui/panel_telemetry.h"
#include "ui/ssd1306.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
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

// Minimal PNG writer: 8-bit RGB, zlib "stored" blocks (no compression).
bool writePng(const std::string& path, unsigned int w, unsigned int h,
              const std::vector<std::uint8_t>& rgb) {
    std::vector<std::uint8_t> raw;
    raw.reserve((static_cast<std::size_t>(w) * 3 + 1) * h);
    for (unsigned int y = 0; y < h; ++y) {
        raw.push_back(0); // filter: none
        raw.insert(raw.end(), rgb.begin() + static_cast<std::ptrdiff_t>(y) * w * 3,
                   rgb.begin() + static_cast<std::ptrdiff_t>(y + 1) * w * 3);
    }
    std::vector<std::uint8_t> z = {0x78, 0x01};
    std::size_t pos = 0;
    while (pos < raw.size()) {
        std::size_t n = std::min<std::size_t>(65535, raw.size() - pos);
        bool last = pos + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(n & 0xFF));
        z.push_back(static_cast<std::uint8_t>(n >> 8));
        z.push_back(static_cast<std::uint8_t>(~n & 0xFF));
        z.push_back(static_cast<std::uint8_t>((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                 raw.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
    }
    std::uint32_t a = 1, b = 0;
    for (std::uint8_t c : raw) {
        a = (a + c) % 65521u;
        b = (b + a) % 65521u;
    }
    put32(z, (b << 16) | a);

    std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<std::uint8_t> ihdr;
    put32(ihdr, w);
    put32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", {});
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

// SSD1306 page-major framebuffer -> scaled RGB with a dot-matrix look.
bool shot(const std::string& path, const Ssd1306Display& d, unsigned int scale) {
    const unsigned int W = Ssd1306Display::kWidth, H = Ssd1306Display::kHeight;
    const unsigned int pad = 2 * scale;
    const unsigned int outW = W * scale + 2 * pad, outH = H * scale + 2 * pad;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(outW) * outH * 3);
    for (std::size_t i = 0; i < rgb.size(); i += 3) { rgb[i] = 4; rgb[i + 1] = 6; rgb[i + 2] = 9; }
    const std::uint8_t* fb = d.frame();
    for (unsigned int y = 0; y < H; ++y) {
        for (unsigned int x = 0; x < W; ++x) {
            bool on = (fb[(y / 8) * W + x] >> (y % 8)) & 1u;
            for (unsigned int sy = 0; sy < scale; ++sy) {
                for (unsigned int sx = 0; sx < scale; ++sx) {
                    bool gap = scale >= 4 && (sx == scale - 1 || sy == scale - 1);
                    std::uint8_t r, g, b;
                    if (on && !gap) { r = 150; g = 214; b = 255; }
                    else if (on) { r = 36; g = 56; b = 70; }
                    else { r = 9; g = 13; b = 18; }
                    std::size_t o = (static_cast<std::size_t>(pad + y * scale + sy) * outW +
                                     (pad + x * scale + sx)) * 3;
                    rgb[o] = r; rgb[o + 1] = g; rgb[o + 2] = b;
                }
            }
        }
    }
    return writePng(path, outW, outH, rgb);
}

void draw(Ssd1306Display& d, const PanelModel& m) { drawPanel(m, d); }

struct Step { const char* file; const char* keys; unsigned int telemetry; bool midi; };

} // namespace

int main(int argc, char** argv) {
    std::string presets = "presets", engine = "chorus_poly", out = ".";
    unsigned int scale = 6;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--presets" && i + 1 < argc) presets = argv[++i];
        else if (a == "--engine" && i + 1 < argc) engine = argv[++i];
        else if (a == "--out" && i + 1 < argc) out = argv[++i];
        else if (a == "--scale" && i + 1 < argc) scale = static_cast<unsigned int>(std::atoi(argv[++i]));
    }
    if (scale < 1 || scale > 16) scale = 6;

    EngineRegistry::instance().registerBuiltinEngines();
    // keys (from Home): n/p = encoder Next/Prev (clockwise/counter), s = push
    // (Select), b = long push (Back); u d l r = five-button layout actions.
    // Home menu order: ENGINE PRESET MACROS PERF SETTINGS.
    const Step steps[] = {
        {"oled-home", "", 2, true},
        {"oled-home-menu", "nnn", 2, true},
        {"oled-engine", "s", 2, true},
        {"oled-preset", "ns", 2, true},
        {"oled-macros", "nns", 2, true},
        {"oled-macro-edit", "nnss", 2, true},
        {"oled-performance", "nnns", 2, true},
        {"oled-performance-details", "nnnss", 2, true},
        {"oled-voice-cap", "nnns", 3, true},
        {"oled-xrun", "nnns", 5, true},
        {"oled-settings", "nnnns", 2, true},
        {"oled-settings-edit", "nnnnss", 2, true},
        {"oled-settings-more", "nnnnsnnnnn", 2, true},
        {"oled-settings-period", "nnnnsnnnnnnsp", 2, true}, // PERIOD row, editing, one step down (128)
    };
    int failures = 0;
    for (const Step& st : steps) {
        PanelModel panel(EngineRegistry::instance(), presets);
        if (!panel.selectEngine(engine)) { std::fprintf(stderr, "unknown engine %s\n", engine.c_str()); return 2; }
        panel.setTelemetry(scriptedTelemetry(st.telemetry));
        if (st.midi) panel.noteMidiActivity();
        for (const char* k = st.keys; *k; ++k) {
            switch (*k) {
            case 'u': panel.handleAction(PanelAction::Up); break;
            case 'd': panel.handleAction(PanelAction::Down); break;
            case 'l': panel.handleAction(PanelAction::Left); break;
            case 'r': panel.handleAction(PanelAction::Right); break;
            case 's': panel.handleAction(PanelAction::Select); break;
            case 'b': panel.handleAction(PanelAction::Back); break;
            case 'n': panel.handleAction(PanelAction::Next); break;
            case 'p': panel.handleAction(PanelAction::Prev); break;
            }
        }
        Ssd1306Display display;
        draw(display, panel);
        std::string path = out + "/" + st.file + ".png";
        if (!shot(path, display, scale)) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); ++failures; continue; }
        std::printf("wrote %s (engine=%s screen=%d telemetry=%s)\n", path.c_str(), engine.c_str(),
                    static_cast<int>(panel.screen()), scriptedTelemetryName(st.telemetry));
    }
    return failures == 0 ? 0 : 1;
}
