// The in-game menu (DESIGN.md §7): Dear ImGui on the game's D3D9 device, drawn at xNVSE's
// OnFramePresent, toggled with Home. Input modes decide what the game still receives:
//   Menu   keyboard and mouse go to the menu
//   Walk   the mouse goes to the menu, the keyboard to the game (walk around while tuning)
//   Watch  the menu is shown but takes no input; Home closes it, and reopening returns to the
//          last interactive mode
// The menu hides and gives input back while a game menu is open, the game is not in the
// foreground, or a loading screen shows. Everything runs on the game's main thread.
#pragma once
#include <cstdint>

namespace phys::overlay {

enum class InputMode : uint8_t { kMenu, kWalk, kWatch };

// Installs the input filter. Call once at plugin load.
void Start();
// kMessage_OnFramePresent: polls Home, updates the input filter, draws when open.
void OnPresent(bool loadingScreen);
// d3d9hook reset listener.
void BeforeReset();
void AfterReset(bool succeeded);
// For the self-test: open in a mode, or close.
void SetOpen(bool open, InputMode mode);
bool IsOpen();
// What Home does, for the self-test (reopening from Watch restores an interactive mode).
void ToggleForTest();
InputMode Mode();
// The interactive mode Home opens the menu in (config file).
InputMode ReopenMode();
void SetReopenMode(InputMode mode);
// kMessage_ExitGame: give everything back.
void Stop();

}  // namespace phys::overlay
