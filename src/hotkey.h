// The menu's hotkey (DESIGN.md §7): one keyboard key with an optional modifier, written as text
// in the config ("Home", "Ctrl+F10"). Platform independent: keys are Windows virtual-key codes,
// and the names round trip in the native config test.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace phys::hotkey {

enum class Modifier : uint8_t { kNone, kCtrl, kShift, kAlt };

struct Hotkey {
  uint8_t key = 0;  // virtual-key code
  Modifier modifier = Modifier::kNone;
  bool operator==(const Hotkey&) const = default;
};

// The default: Home, no modifier (owner choice).
Hotkey Default();

// "Ctrl+F10" -> {VK_F10, kCtrl}; case-insensitive. Empty when the text names no allowed key.
std::optional<Hotkey> Parse(std::string_view text);
std::string Format(const Hotkey& hotkey);

// The virtual key of a modifier (VK_CONTROL, VK_SHIFT, VK_MENU), 0 for none.
uint8_t ModifierKey(Modifier modifier);

// Whether a key can be the hotkey, and if not, why (shown in the menu).
enum class Verdict : uint8_t { kAllowed, kUnnamed, kModifier, kReserved };
Verdict Check(uint8_t key);
const char* Describe(Verdict verdict);

// Every named key (allowed or not), for polling while rebinding; `count` entries.
struct NamedKey {
  uint8_t key;
  const char* name;
};
const NamedKey* NamedKeys(int& count);

}  // namespace phys::hotkey
