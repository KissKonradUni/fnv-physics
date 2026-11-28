#include "src/store.h"

#include <cstring>
#include <optional>

#include "src/config.h"
#include "src/hotkey.h"
#include "src/log.h"
#include "src/overlay.h"
#include "src/paths.h"
#include "src/ui.h"
#include "src/world.h"

namespace phys::store {
namespace {

std::string g_path, g_saved, g_error;
bool g_exists = false;

config::File Defaults() {
  config::File file;
  file.profiles.push_back(world::DefaultProfile());
  return file;
}

config::File Gather() {
  config::File file;
  file.simulation = world::ActiveSettings();
  file.menu.scale = ui::UserScale();
  file.menu.inputMode = overlay::ReopenMode() == overlay::InputMode::kMenu ? "menu" : "walk";
  file.menu.hotkey = hotkey::Format(overlay::Hotkey());
  file.profiles.push_back(world::ActiveProfile());
  return file;
}

bool SameSkeleton(const std::string& a, const std::string& b) {
  return a.size() == b.size() && _stricmp(a.c_str(), b.c_str()) == 0;
}

void Apply(const config::File& file) {
  world::Settings settings = file.simulation;
  // self-test bisection (FNV_PHYSICS_SIM=0) wins over the file
  if (!world::ActiveSettings().enabled && EnvValue("FNV_PHYSICS_SIM") == "0") settings.enabled = false;
  world::ActiveSettings() = settings;
  ui::SetUserScale(file.menu.scale);
  overlay::SetReopenMode(file.menu.inputMode == "menu" ? overlay::InputMode::kMenu
                                                       : overlay::InputMode::kWalk);
  const std::optional<hotkey::Hotkey> key = hotkey::Parse(file.menu.hotkey);
  if (!key) PHYS_LOG("store: hotkey \"%s\" is not a key that can be bound; Home instead", file.menu.hotkey.c_str());
  overlay::SetHotkey(key.value_or(hotkey::Default()));
  // the profile for the installed skeleton; others are kept in the file for later
  for (const world::Profile& profile : file.profiles)
    if (SameSkeleton(profile.skeleton, world::kDefaultSkeleton)) {
      world::ActiveProfile() = profile;
      world::ProfileChanged();
      return;
    }
}

}  // namespace

void Load(const std::string& folder) {
  g_path = folder + "\\" + config::kFileName;
  Revert();
}

bool Revert() {
  std::string text;
  g_exists = ReadFile(g_path, text);
  if (!g_exists) {
    g_error.clear();
    Apply(Defaults());
    g_saved = config::Write(Gather());
    PHYS_LOG("store: no %s; built-in defaults", g_path.c_str());
    return false;
  }
  config::File file;
  if (!config::Read(text, file, g_error)) {
    PHYS_LOG("store: %s not loaded: %s", g_path.c_str(), g_error.c_str());
    g_saved.clear();  // everything counts as unsaved
    return false;
  }
  g_error.clear();
  Apply(file);
  g_saved = config::Write(Gather());
  PHYS_LOG("store: loaded %s (version %d, %zu profiles)", g_path.c_str(), file.version,
           file.profiles.size());
  return true;
}

bool Save() {
  const std::string text = config::Write(Gather());
  if (!WriteFileAtomic(g_path, text)) {
    g_error = "cannot write " + g_path;
    PHYS_LOG("store: %s", g_error.c_str());
    return false;
  }
  g_error.clear();
  g_saved = text;
  g_exists = true;
  PHYS_LOG("store: saved %s", g_path.c_str());
  return true;
}

void ResetToDefaults() { Apply(Defaults()); }

bool Dirty() { return config::Write(Gather()) != g_saved; }
bool FileExists() { return g_exists; }
const std::string& Path() { return g_path; }
const std::string& LastError() { return g_error; }

}  // namespace phys::store
