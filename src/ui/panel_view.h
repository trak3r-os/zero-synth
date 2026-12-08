// ZERO-OS — graphical OLED view of the panel (128x64, monochrome).
// Draws the PanelModel's current screen with bars, pips, meters and a
// header band instead of the 16x8 text grid (which stays available through
// PanelModel::renderLines() for the terminal simulator and tests). Pure
// drawing into an Ssd1306Display framebuffer: no hardware, no allocation
// beyond short strings, UI thread only.
#pragma once

#include "ui/panel_model.h"
#include "ui/ssd1306.h"

namespace zero::ui {

void drawPanel(const PanelModel& model, Ssd1306Display& display);

} // namespace zero::ui
