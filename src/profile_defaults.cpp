// The built-in profile for the installed skeleton. Platform independent (also used by the
// native config test).
#include "src/world.h"

namespace phys::world {

// Defaults for the installed skeleton (Robert's NVCS-based), from the owner's tuning in play.
// Breast gravity is off because the meshes are modelled in their resting, already sagging shape.
Profile DefaultProfile() {
  Profile profile;
  profile.name = "Human";
  profile.skeleton = kDefaultSkeleton;

  GroupDef breasts{"Breasts", true, Sex::kFemale, {}};
  for (const char* side : {"breast.L", "breast.R"}) {
    RegionDef region;
    region.name = side[7] == 'L' ? "Left" : "Right";
    region.bone = side;
    // owner's tuning in play (2026-11-28, M4): forward along Spine2's +Y, subtle limits
    region.shape.centre = {0, 2.0f, 0};
    region.shape.radii = {8.0f, 8.0f, 8.0f};
    region.shape.falloff = 1.5f;
    region.dynamics.frequency = 3.5f;
    region.dynamics.damping = 0.2f;
    region.dynamics.gravity = 0;
    region.dynamics.limit = {1.5f, 1.5f, 1.5f};
    breasts.regions.push_back(region);
  }
  GroupDef butt{"Buttocks", true, Sex::kFemale, {}};
  for (const char* side : {"Bip01 L Buttock", "Bip01 R Buttock"}) {
    RegionDef region;
    region.name = side[6] == 'L' ? "Left" : "Right";
    region.bone = side;
    region.shape.radii = {8.0f, 8.0f, 8.0f};
    region.shape.falloff = 1.5f;
    region.dynamics.frequency = 2.8f;
    region.dynamics.damping = 0.3f;
    region.dynamics.gravity = 0.3f;
    region.dynamics.limit = {1.0f, 1.0f, 1.0f};
    butt.regions.push_back(region);
  }
  profile.groups = {breasts, butt};
  // owner, first try: a bit too jiggly at 2.0 Hz, damping 0.15, 10°
  profile.weapon.maxAngleDegrees = 7;
  profile.weapon.dynamics.frequency = 2.8f;
  profile.weapon.dynamics.damping = 0.3f;
  profile.weapon.dynamics.gravity = 0;
  profile.weapon.dynamics.limit = {8, 8, 8};
  return profile;
}

}  // namespace phys::world
