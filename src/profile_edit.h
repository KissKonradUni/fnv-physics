// Profile edits that do not need the game: matching a skeleton to a profile, new profiles,
// left/right names and mirroring a region.
// Platform independent, tested natively (tests/config_test.cpp).
#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "src/world.h"

namespace phys::world {

// A skeleton path as profiles compare it: lower case, backslashes, and the default human
// skeleton for an empty path (NPC base forms, M1 census).
std::string NormalizeSkeleton(std::string_view path);
// The profile for a skeleton path, or -1 (the actor stays vanilla).
int MatchProfile(const std::vector<Profile>& profiles, std::string_view skeletonPath);
// The name a new profile gets: "Human" for the default skeleton, else the skeleton's folder
// ("creatures\dog\skeleton.nif" -> "Dog").
std::string ProfileNameFor(std::string_view skeletonPath);
// An empty profile for a skeleton: no groups, weapon sway off.
Profile NewProfile(std::string_view skeletonPath);
// Puts the built-in profile first when no profile is for the default skeleton (a config file
// without one, or none at all); names profiles saved before profiles had names.
void CompleteProfiles(std::vector<Profile>& profiles);

// --- The editor's Simple mode (DESIGN.md §7): plain controls over the same values ---------

// Bounce in [0, 1] from the damping ratio: 0 is critical damping (no swing), 1 is kMinDamping.
// An overdamped ratio (above 1) reads as 0.
inline constexpr float kCriticalDamping = 1.0f, kMinDamping = 0.05f;
float BounceOf(float damping);
float DampingFor(float bounce);
// The largest component, and scaling all three to make it `size` (keeping the proportions).
float SizeOf(const Vec3& extents);
void SetSize(Vec3& extents, float size);

// Dynamics presets: frequency and damping only, the rest stays.
struct Preset {
  const char* name;
  const char* description;
  float frequency, damping;
};
inline constexpr Preset kPresets[] = {
    {"Firm", "Quick and settles at once", 5.0f, 0.45f},
    {"Natural", "The built-in breast tuning", 3.5f, 0.2f},
    {"Soft", "Slower, a little sway", 2.5f, 0.25f},
    {"Jiggly", "Slow and keeps swinging", 2.0f, 0.1f},
};
void Apply(const Preset& preset, soft::Dynamics& dynamics);
bool Matches(const Preset& preset, const soft::Dynamics& dynamics);  // within slider rounding

// The other side's name: ".L" <-> ".R", " L " <-> " R ", "Left" <-> "Right", "_L" <-> "_R"
// (the first pattern found); empty when the name has none.
std::string OtherSide(const std::string& name);

// `source` copied to the other side: the counterpart bone and name, and, when its shape is
// given along the parent's axes (shared by both sides), the centre and rotation mirrored
// across `lateralAxis` (0 x, 1 y, 2 z of that frame). Along a bone's own axes the values are
// copied as they are. A bone without a counterpart gives the source unchanged.
RegionDef Mirrored(const RegionDef& source, int lateralAxis);

}  // namespace phys::world
