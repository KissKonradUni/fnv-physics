#include "src/hotkey.h"

#include <cctype>

namespace phys::hotkey {
namespace {

// Windows virtual-key codes (WinUser.h, "Virtual-Key Codes"), spelled out so the parser is
// platform independent and testable natively.
constexpr uint8_t kVkBack = 0x08, kVkTab = 0x09, kVkReturn = 0x0D, kVkShift = 0x10,
                  kVkControl = 0x11, kVkMenu = 0x12, kVkPause = 0x13, kVkCapital = 0x14,
                  kVkEscape = 0x1B, kVkSpace = 0x20, kVkPrior = 0x21, kVkNext = 0x22,
                  kVkEnd = 0x23, kVkHome = 0x24, kVkLeft = 0x25, kVkUp = 0x26, kVkRight = 0x27,
                  kVkDown = 0x28, kVkInsert = 0x2D, kVkDelete = 0x2E, kVk0 = 0x30, kVkA = 0x41,
                  kVkLWin = 0x5B, kVkRWin = 0x5C, kVkApps = 0x5D, kVkNumpad0 = 0x60,
                  kVkMultiply = 0x6A, kVkAdd = 0x6B, kVkSubtract = 0x6D, kVkDecimal = 0x6E,
                  kVkDivide = 0x6F, kVkF1 = 0x70, kVkNumLock = 0x90, kVkScroll = 0x91,
                  kVkLShift = 0xA0, kVkRShift = 0xA1, kVkLControl = 0xA2, kVkRControl = 0xA3,
                  kVkLMenu = 0xA4, kVkRMenu = 0xA5, kVkOem3 = 0xC0;  // OEM_3: ` ~ on US layouts
constexpr int kDigits = 10, kLetters = 26, kFunctionKeys = 12;

// Keys a user can bind. Punctuation (OEM keys) is left out: its meaning depends on the layout.
constexpr NamedKey kFixed[] = {
    {kVkHome, "Home"},       {kVkEnd, "End"},           {kVkInsert, "Insert"},
    {kVkDelete, "Delete"},   {kVkPrior, "PageUp"},      {kVkNext, "PageDown"},
    {kVkUp, "Up"},           {kVkDown, "Down"},         {kVkLeft, "Left"},
    {kVkRight, "Right"},     {kVkPause, "Pause"},       {kVkScroll, "ScrollLock"},
    {kVkBack, "Backspace"},  {kVkReturn, "Enter"},      {kVkSpace, "Space"},
    {kVkMultiply, "NumpadMultiply"}, {kVkAdd, "NumpadAdd"}, {kVkSubtract, "NumpadSubtract"},
    {kVkDecimal, "NumpadDecimal"},   {kVkDivide, "NumpadDivide"},
    // reserved or modifiers: named so the menu can say why they are refused
    {kVkEscape, "Esc"},      {kVkTab, "Tab"},           {kVkOem3, "~"},
    {kVkShift, "Shift"},     {kVkControl, "Ctrl"},      {kVkMenu, "Alt"},
    {kVkLShift, "LShift"},   {kVkRShift, "RShift"},     {kVkLControl, "LCtrl"},
    {kVkRControl, "RCtrl"},  {kVkLMenu, "LAlt"},        {kVkRMenu, "RAlt"},
    {kVkLWin, "LWin"},       {kVkRWin, "RWin"},         {kVkApps, "Apps"},
    {kVkCapital, "CapsLock"}, {kVkNumLock, "NumLock"},
};
constexpr int kFixedCount = int(sizeof kFixed / sizeof kFixed[0]);
constexpr int kTableSize = kFixedCount + kDigits + kLetters + kFunctionKeys + kDigits;

struct Table {
  NamedKey keys[kTableSize];
  char names[kTableSize][16];
  int count = 0;
  Table() {
    for (const NamedKey& key : kFixed) keys[count++] = key;
    auto add = [&](uint8_t key, const char* prefix, char suffix, int number) {
      char* name = names[count];
      int at = 0;
      for (const char* p = prefix; *p;) name[at++] = *p++;
      if (suffix) name[at++] = suffix;
      if (number) {
        if (number >= 10) name[at++] = char('0' + number / 10);
        name[at++] = char('0' + number % 10);
      }
      name[at] = 0;
      keys[count++] = {key, name};
    };
    for (int i = 0; i < kDigits; ++i) add(uint8_t(kVk0 + i), "", char('0' + i), 0);
    for (int i = 0; i < kLetters; ++i) add(uint8_t(kVkA + i), "", char('A' + i), 0);
    for (int i = 0; i < kFunctionKeys; ++i) add(uint8_t(kVkF1 + i), "F", 0, i + 1);
    for (int i = 0; i < kDigits; ++i) add(uint8_t(kVkNumpad0 + i), "Numpad", char('0' + i), 0);
  }
};
const Table& TheTable() {
  static const Table table;
  return table;
}

bool SameText(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  return true;
}

const char* NameOf(uint8_t key) {
  const Table& table = TheTable();
  for (int i = 0; i < table.count; ++i)
    if (table.keys[i].key == key) return table.keys[i].name;
  return nullptr;
}

constexpr struct {
  Modifier modifier;
  const char* name;
} kModifierNames[] = {{Modifier::kCtrl, "Ctrl"}, {Modifier::kShift, "Shift"}, {Modifier::kAlt, "Alt"}};

}  // namespace

const NamedKey* NamedKeys(int& count) {
  count = TheTable().count;
  return TheTable().keys;
}

Hotkey Default() { return {kVkHome, Modifier::kNone}; }

uint8_t ModifierKey(Modifier modifier) {
  switch (modifier) {
    case Modifier::kCtrl: return kVkControl;
    case Modifier::kShift: return kVkShift;
    case Modifier::kAlt: return kVkMenu;
    case Modifier::kNone: return 0;
  }
  return 0;
}

Verdict Check(uint8_t key) {
  switch (key) {
    case kVkShift: case kVkControl: case kVkMenu: case kVkLShift: case kVkRShift:
    case kVkLControl: case kVkRControl: case kVkLMenu: case kVkRMenu: case kVkLWin:
    case kVkRWin: case kVkApps: case kVkCapital: case kVkNumLock:
      return Verdict::kModifier;
    case kVkEscape: case kVkTab: case kVkOem3:
      return Verdict::kReserved;  // the game's own menus: pause, Pip-Boy, console
    default:
      return NameOf(key) ? Verdict::kAllowed : Verdict::kUnnamed;
  }
}

const char* Describe(Verdict verdict) {
  switch (verdict) {
    case Verdict::kAllowed: return "allowed";
    case Verdict::kUnnamed: return "this key cannot be bound (punctuation depends on the layout)";
    case Verdict::kModifier: return "a modifier or lock key cannot be the key itself";
    case Verdict::kReserved: return "the game needs this key (Esc, Tab, ~)";
  }
  return "?";
}

std::optional<Hotkey> Parse(std::string_view text) {
  Hotkey hotkey;
  const size_t plus = text.find('+');
  // "~" alone has no '+'; a '+' at the end would be an empty key name
  if (plus != std::string_view::npos && plus + 1 < text.size()) {
    const std::string_view prefix = text.substr(0, plus);
    bool found = false;
    for (const auto& entry : kModifierNames)
      if (SameText(prefix, entry.name)) hotkey.modifier = entry.modifier, found = true;
    if (!found) return std::nullopt;
    text = text.substr(plus + 1);
  }
  const Table& table = TheTable();
  for (int i = 0; i < table.count; ++i)
    if (SameText(text, table.keys[i].name)) {
      hotkey.key = table.keys[i].key;
      if (Check(hotkey.key) != Verdict::kAllowed) return std::nullopt;
      return hotkey;
    }
  return std::nullopt;
}

std::string Format(const Hotkey& hotkey) {
  std::string out;
  for (const auto& entry : kModifierNames)
    if (entry.modifier == hotkey.modifier) out = std::string(entry.name) + "+";
  const char* name = NameOf(hotkey.key);
  return out + (name ? name : "?");
}

}  // namespace phys::hotkey
