// ZERO-OS — graphical OLED view of the panel (128x64, monochrome).
// Draws the PanelModel's current screen into an Ssd1306Display framebuffer and
// moves it: pages slide, highlights glide, dials run to their value. All of it
// follows the model's clock, so it is the same on the Pi, in the simulator and
// in tests. The model is always ahead of the picture: an input is acted on at
// once and the picture hurries after it, never the other way round.
//
// The 16x8 text grid stays available through PanelModel::renderLines().
// UI thread only. No hardware, no heap use per frame.
#pragma once

#include "core/param_mirror.h"
#include "ui/motion.h"
#include "ui/panel_model.h"
#include "ui/panel_scenes.h"
#include "ui/param_graphs.h"
#include "ui/ssd1306.h"

#include <array>
#include <cstdint>

namespace zero::ui {

class PanelView {
public:
    // What the picture does until the model changes again.
    enum class Motion : std::uint8_t {
        Still,  // nothing: no need to draw
        Live,   // follows the sound, or scrolls a name: draw at the scope's rate
        Smooth  // on its way somewhere: draw as fast as the bus allows
    };
    Motion draw(const PanelModel& model, Ssd1306Display& display);
    // Off: every frame shows the settled picture (slow I2C bus, stills).
    void setTransitions(bool on) { transitions_ = on; }
    bool transitions() const { return transitions_; }

private:
    enum class Kind : std::uint8_t { Nothing, Splash, Sleep, Saver, Screen };
    struct Scene {
        Kind kind = Kind::Nothing;
        PanelScreen screen = PanelScreen::Home;
        int page = 0;
        bool operator==(const Scene& o) const { return kind == o.kind && screen == o.screen && page == o.page; }
    };
    enum class Way : std::uint8_t { Left, Right, Up, Down }; // where the new picture comes from

    void enter(const PanelModel& m, const Scene& next);
    void compose(Ssd1306Display& d);
    void loadValues(const PanelModel& m, const ParamPage& page);
    void loadValue(const PanelModel& m, unsigned index);

    void home(const PanelModel& m, const gfx::Canvas& c);
    void homeMenu(const PanelModel& m, const gfx::Canvas& c);
    void engines(const PanelModel& m, const gfx::Canvas& c);
    void presets(const PanelModel& m, const gfx::Canvas& c);
    void sound(const PanelModel& m, const gfx::Canvas& c);
    void soundPage(const PanelModel& m, const gfx::Canvas& c, const ParamPage& page);
    void soundParameter(const PanelModel& m, const gfx::Canvas& c, const ParamPage& page, int slot);
    void slotStrip(const PanelModel& m, const gfx::Canvas& c, const ParamPage& page, int selected, bool bars);
    void macros(const PanelModel& m, const gfx::Canvas& c);
    void save(const PanelModel& m, const gfx::Canvas& c);
    void random(const PanelModel& m, const gfx::Canvas& c);
    void performance(const PanelModel& m, const gfx::Canvas& c);
    void settings(const PanelModel& m, const gfx::Canvas& c);
    void saver(const PanelModel& m, const gfx::Canvas& c);
    void engineCard(const PanelModel& m, Ssd1306Display& d);
    void toast(const PanelModel& m, const gfx::Canvas& c);
    void moveDie(const PanelModel& m);

    // A list as a wheel: the chosen row in a fixed bar, its neighbours above and
    // below. `name(i)` gives the text of row i, `mark(i)` a small icon or kCount.
    template <typename Name, typename Mark>
    void wheel(const gfx::Canvas& c, gfx::Rect area, gfx::Rect bar, int cursor, int count, int turn, bool solid,
               unsigned phase, Name name, Mark mark);
    // Text, else Tiny, else scrolling Text in a field `width` pixels wide.
    void field(const PanelModel& m, const gfx::Canvas& c, int x, int y, int width, std::string_view text);
    unsigned scrollPhase(const PanelModel& m) const;

    bool transitions_ = true;
    FrameClock clock_;
    bool live_ = false;
    Scene scene_;
    std::uint64_t changedMs_ = 0;

    // Page moves: the picture before, the new one in the display, a window in between.
    std::array<std::uint8_t, Ssd1306Display::kWidth * Ssd1306Display::kHeight / 8> settled_{}, from_{};
    Slide slide_, intro_;
    Way way_ = Way::Right;
    int slideTop_ = 0, slideBottom_ = gfx::kHeight;

    // Parameter values on their way, by descriptor index.
    std::array<Follow, ParamMirror::kMax> follow_{};
    std::array<float, ParamMirror::kMax> shown_{}, real_{};

    Follow menu_, menuWidth_, marker_, stripX_, stripW_, wheelPos_, bar_, listTop_, toastY_;
    int menuAt_ = -1;
    int wheelAt_ = -1;       // cursor the wheel shows
    int wheelCount_ = 0;
    std::uint64_t wheelMs_ = 0;

    DiePose die_ = kDieRest;
    float dieHop_ = 0.0f;
    bool dieFlying_ = false;
    std::uint64_t dieLanded_ = 0;

    Terrain terrain_;
    StarField stars_;
    std::uint64_t saverMs_ = 0;
};

// One settled frame, for tests and stills. Returns true when the picture moves
// by itself (scope, meter, scrolling name, splash, die).
bool drawPanel(const PanelModel& model, Ssd1306Display& display);

} // namespace zero::ui
