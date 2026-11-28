// The config file (DESIGN.md §8): plain structs written and read as JSON through reflect-cpp.
// Platform independent; the round trip is tested natively (tests/config_test.cpp). Field names
// are the structs' own, in snake_case in the file; missing fields keep their defaults, so a
// file written by an older version still loads.
#pragma once
#include <string>
#include <vector>

#include "src/world.h"

namespace phys::config {

inline constexpr int kVersion = 1;
inline constexpr char kFileName[] = "fnv_physics.json";

struct Menu {
  float scale = 1;                  // UI scale slider
  std::string inputMode = "walk";   // what the hotkey opens in: "menu" or "walk"
  std::string hotkey = "Home";      // src/hotkey.h text form; an unknown key falls back to Home
};

struct File {
  int version = kVersion;
  world::Settings simulation;
  Menu menu;
  std::vector<world::Profile> profiles;  // one per skeleton (today: the installed one)
};

std::string Write(const File& file);
// False with `error` set when the text is not a valid config; `out` is then unchanged.
bool Read(const std::string& text, File& out, std::string& error);

}  // namespace phys::config
