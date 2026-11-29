// Lucide icon codepoints (external/fonts/lucide/codepoints.json, Lucide 1.83.0) as UTF-8 strings,
// for the menu (DESIGN.md §7). The icon font is merged into the text fonts; when it is missing
// (src/overlay.cpp falls back to system fonts) ui::IconsLoaded() is false and labels go without.
#pragma once

namespace phys::icon {

inline constexpr char kBody[] = "\xEE\x88\x9E";  // person-standing (U+E21E): Body page
inline constexpr char kWeapon[] = "\xEE\x8A\xB3";  // sword (U+E2B3): Weapons page
inline constexpr char kActors[] = "\xEE\x86\xA4";  // users (U+E1A4): Actors page
inline constexpr char kDebug[] = "\xEE\x88\x8C";  // bug (U+E20C): Debug page
inline constexpr char kSettings[] = "\xEE\x85\x94";  // settings (U+E154): Settings page
inline constexpr char kApp[] = "\xEE\x8F\xA7";  // orbit (U+E3E7): window title
inline constexpr char kModeMenu[] = "\xEE\x87\x83";  // mouse-pointer-2 (U+E1C3): input mode Menu
inline constexpr char kModeWalk[] = "\xEE\x8E\xB9";  // footprints (U+E3B9): input mode Walk
inline constexpr char kModeWatch[] = "\xEE\x82\xBA";  // eye (U+E0BA): input mode Watch
inline constexpr char kEye[] = "\xEE\x82\xBA";  // eye (U+E0BA): show
inline constexpr char kEyeOff[] = "\xEE\x82\xBB";  // eye-off (U+E0BB): hide
inline constexpr char kSave[] = "\xEE\x85\x8D";  // save (U+E14D): save
inline constexpr char kRevert[] = "\xEE\x8A\xA1";  // undo-2 (U+E2A1): revert
inline constexpr char kClose[] = "\xEE\x86\xB2";  // x (U+E1B2): close
inline constexpr char kAdd[] = "\xEE\x84\xBD";  // plus (U+E13D): add
inline constexpr char kDuplicate[] = "\xEE\x82\x9E";  // copy (U+E09E): duplicate
inline constexpr char kDelete[] = "\xEE\x86\x8E";  // trash-2 (U+E18E): delete
inline constexpr char kMirror[] = "\xEE\x8D\x9E";  // flip-horizontal-2 (U+E35E): copy to the other side
inline constexpr char kGroup[] = "\xEE\x94\xA9";  // layers (U+E529): group
inline constexpr char kEllipsoid[] = "\xEE\x8D\x85";  // circle-dot (U+E345): ellipsoid
inline constexpr char kBone[] = "\xEE\x8D\x98";  // bone (U+E358): bone
inline constexpr char kKick[] = "\xEE\x86\xB4";  // zap (U+E1B4): kick
inline constexpr char kFreeze[] = "\xEE\x85\xA5";  // snowflake (U+E165): freeze
inline constexpr char kKeyboard[] = "\xEE\x8A\x84";  // keyboard (U+E284): hotkey
inline constexpr char kGauge[] = "\xEE\x86\xBF";  // gauge (U+E1BF): timings
inline constexpr char kPreset[] = "\xEE\x8D\x97";  // wand-sparkles (U+E357): presets
inline constexpr char kAdvanced[] = "\xEE\x8A\x9A";  // sliders-horizontal (U+E29A): advanced
inline constexpr char kHelp[] = "\xEE\x82\x82";  // circle-help (U+E082): help
inline constexpr char kWarning[] = "\xEE\x86\x93";  // triangle-alert (U+E193): warning
inline constexpr char kCheck[] = "\xEE\x81\xAC";  // check (U+E06C): ok
inline constexpr char kDefaults[] = "\xEE\x85\x88";  // rotate-ccw (U+E148): reset to defaults
inline constexpr char kDisplay[] = "\xEE\x84\x9D";  // monitor (U+E11D): display
inline constexpr char kCreature[] = "\xEE\x93\xB5";  // paw-print (U+E4F5): creature profile
inline constexpr char kHuman[] = "\xEE\x86\x9F";  // user (U+E19F): human profile
inline constexpr char kShader[] = "\xEE\x82\xA9";  // cpu (U+E0A9): shaders

// The font's private-use range, for merging it into the text fonts.
inline constexpr unsigned kFirst = 0xE038, kLast = 0xE8AB;

}  // namespace phys::icon
