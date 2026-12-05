// Keeps keyboard and mouse input away from the game while the menu owns it.
// Origin: the owner's renderer project (plugin/renderer/input_filter.*, GPLv3, decision
// "Inspector input: DirectInput filter", 2026-11-15), extended with a mouse-only mode.
//
// The game reads its keyboard and mouse through DirectInput 8 (non-exclusive, foreground).
// xNVSE replaces the game's import of DirectInput8Create and wraps each device, calling the
// real device's methods. This filter patches the real dinput8 device method table
// (GetDeviceState, GetDeviceData), so it sits under xNVSE's wrapper: while filtering, xNVSE,
// the game and other mods see no keys or mouse (per mode); releases still pass so nothing
// sticks afterwards. Gamepads pass unchanged. Off, each call costs one atomic load.
#pragma once
#include <cstdint>

namespace phys::input_filter {

enum class Mode : uint8_t {
  kOff,    // the game gets everything
  kMouse,  // mouse held back (look, attack), keyboard reaches the game (walk while tuning)
  kAll,    // keyboard and mouse held back
};

// Keyboard changes seen while the keyboard is held back: DirectInput scan code (DIK_*), down
// or up. Mouse wheel in notches and mouse movement in DirectInput's relative counts while the
// mouse is held back. On the thread reading input.
struct Sink {
  void (*key)(uint32_t scanCode, bool down);
  void (*wheel)(float notches);
  void (*move)(long dx, long dy);
};

// Patches the device method table once (idempotent); false when DirectInput is unavailable.
bool Install(const Sink& sink);
void SetMode(Mode mode);
Mode GetMode();

}  // namespace phys::input_filter
