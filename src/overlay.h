// The in-game menu (DESIGN.md §7): Dear ImGui on the game's D3D9 device, drawn at xNVSE's
// OnFramePresent, toggled with the hotkey (Home by default). Input modes decide what the
// game still receives:
//   Menu   keyboard and mouse go to the menu
//   Walk   the mouse goes to the menu, the keyboard to the game (walk around while tuning)
//   Watch  the menu is shown but takes no input; the hotkey closes it, and reopening returns to the
//          last interactive mode
// The menu hides and gives input back while a game menu is open, the game is not in the
// foreground, or a loading screen shows. Everything runs on the game's main thread.
#pragma once
#include <cstdint>
#include <string>

#include "src/hotkey.h"

namespace phys::overlay {

enum class InputMode : uint8_t { kMenu, kWalk, kWatch };

// Installs the input filter. Call once at plugin load.
void Start();
// kMessage_OnFramePresent: polls the hotkey, updates the input filter, draws when open.
void OnPresent(bool loadingScreen);
// d3d9hook reset listener.
void BeforeReset();
void AfterReset(bool succeeded);
// For the self-test: open in a mode, or close.
void SetOpen(bool open, InputMode mode);
bool IsOpen();
// What the hotkey does, for the self-test (reopening from Watch restores an interactive mode).
void ToggleForTest();
InputMode Mode();
// The interactive mode the hotkey opens the menu in (config file).
InputMode ReopenMode();
void SetReopenMode(InputMode mode);
// The hotkey that toggles the menu (config `menu.hotkey`).
const hotkey::Hotkey& Hotkey();
void SetHotkey(const hotkey::Hotkey& key);
// Rebinding from the menu: the next allowed key pressed (with a held modifier) becomes the
// hotkey; Esc or closing the menu cancels. While waiting, the keyboard reaches nobody.
void StartHotkeyCapture();
void CancelHotkeyCapture();
bool CapturingHotkey();
const std::string& HotkeyCaptureMessage();  // why the last key was refused, or empty
// Self-test: the next poll sees `pressed` down instead of the real keyboard.
void PressForTest(const hotkey::Hotkey& pressed);
// Self-test: a key change as the input filter reports it (DIK_* scan code), and the modifiers
// the menu holds as down (ImGuiKeyChord bits; 0 when none or no menu yet).
void FilteredKeyForTest(uint32_t scanCode, bool down);
int MenuModifiersForTest();
// kMessage_ExitGame: give everything back.
void Stop();

}  // namespace phys::overlay
