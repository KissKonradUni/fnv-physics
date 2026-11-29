// The menu's content (ImGui widgets only; src/overlay.* owns the device, input and frame).
// Layout (DESIGN.md §7): a header (title, input mode, save, close), a sidebar of pages and the
// page itself. src/ui.cpp has the window, Actors, Debug and Settings; src/ui_physics.cpp the
// Body and Weapons pages and the in-world debug view; src/ui_widgets.* the look.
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

// The user's UI scale (Settings), multiplied with the display scale.
float UserScale();
void SetUserScale(float scale);

// Self-test: show a page by name (body, weapons, actors, debug, settings); false if unknown.
bool SetPage(const char* name);

// Pages and parts from src/ui_physics.cpp.
void BodyPage();
void WeaponsPage();
void DebugPhysics();  // the Debug page's physics part: view, kick, freeze, live numbers
void DrawDebugView();
void SetDebugView(bool on);
// Self-test: Simple or Advanced ("simple", "advanced") for the selected ellipsoid and the
// weapon of the edited profile; false if unknown.
bool SetEditorMode(const char* mode);

// Drops cached engine data (actor snapshot); call when the game loads or the menu closes.
void Forget();

}  // namespace phys::ui
