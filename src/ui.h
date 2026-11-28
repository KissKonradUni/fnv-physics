// The menu's content (ImGui widgets only; src/overlay.* owns the device, input and frame).
#pragma once
#include <cstdint>

#include "src/overlay.h"

namespace phys::ui {

struct Status {
  bool deviceHooked = false;
  bool inputFilter = false;
  uint32_t displayWidth = 0, displayHeight = 0;
  float frameMs = 0;
};

// Colours, rounding and spacing, scaled for the display height.
void ApplyTheme(float scale);

// Draws the menu window; `mode` may be changed by its buttons. Returns false when the window's
// close button was pressed.
bool Draw(overlay::InputMode& mode, const Status& status);

// The user's UI scale (slider in the Status tab), multiplied with the display scale.
float UserScale();
void SetUserScale(float scale);

// The Physics tab and the in-world debug view (src/ui_physics.cpp).
void PhysicsTab();
void DrawDebugView();
void SetDebugView(bool on);

// Drops cached engine data (actor snapshot); call when the game loads or the menu closes.
void Forget();

}  // namespace phys::ui
