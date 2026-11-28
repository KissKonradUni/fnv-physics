// The config file in the game (DESIGN.md §8): loaded at start, written by the menu's Save.
// `<plugin folder>\fnv_physics.json`; modlink copies *.json instead of linking it, and the copy
// the game writes ends up in modlink's overwrite tree, never in the repository.
#pragma once
#include <string>

namespace phys::store {

// At plugin load: reads the file in `folder` (the plugin's) and applies it. A missing file
// keeps the built-in defaults; a broken one is logged and left alone (Save would replace it).
void Load(const std::string& folder);
bool Save();             // live settings -> file
bool Revert();           // file -> live settings (no file: the built-in defaults)
void ResetToDefaults();  // built-in defaults -> live settings (not saved)
// The live settings differ from the file (or from the defaults when there is no file).
// Serializes everything: call a few times a second at most.
bool Dirty();
bool FileExists();
const std::string& Path();
const std::string& LastError();  // why the file could not be read or written, or empty

}  // namespace phys::store
