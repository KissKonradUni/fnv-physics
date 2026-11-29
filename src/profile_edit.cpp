#include "src/profile_edit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace phys::world {

std::string NormalizeSkeleton(std::string_view path) {
  std::string out(path.empty() ? std::string_view(kDefaultSkeleton) : path);
  for (char& c : out) c = c == '/' ? '\\' : char(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

int MatchProfile(const std::vector<Profile>& profiles, std::string_view skeletonPath) {
  const std::string wanted = NormalizeSkeleton(skeletonPath);
  for (size_t i = 0; i < profiles.size(); ++i)
    if (NormalizeSkeleton(profiles[i].skeleton) == wanted) return int(i);
  return -1;
}

std::string ProfileNameFor(std::string_view skeletonPath) {
  const std::string path = NormalizeSkeleton(skeletonPath);
  if (path == NormalizeSkeleton(kDefaultSkeleton)) return "Human";
  const size_t file = path.rfind('\\');
  if (file == std::string::npos || file == 0) return path;
  const size_t folder = path.rfind('\\', file - 1);
  std::string name = path.substr(folder == std::string::npos ? 0 : folder + 1,
                                 file - (folder == std::string::npos ? 0 : folder + 1));
  if (!name.empty()) name[0] = char(std::toupper(static_cast<unsigned char>(name[0])));
  return name;
}

Profile NewProfile(std::string_view skeletonPath) {
  Profile profile;
  profile.skeleton = NormalizeSkeleton(skeletonPath);
  profile.name = ProfileNameFor(skeletonPath);
  profile.weapon.enabled = false;
  return profile;
}

void CompleteProfiles(std::vector<Profile>& profiles) {
  if (MatchProfile(profiles, kDefaultSkeleton) < 0) profiles.insert(profiles.begin(), DefaultProfile());
  for (Profile& profile : profiles)
    if (profile.name.empty()) profile.name = ProfileNameFor(profile.skeleton);
}

float BounceOf(float damping) {
  return std::clamp((kCriticalDamping - damping) / (kCriticalDamping - kMinDamping), 0.0f, 1.0f);
}

float DampingFor(float bounce) {
  return kCriticalDamping - std::clamp(bounce, 0.0f, 1.0f) * (kCriticalDamping - kMinDamping);
}

float SizeOf(const Vec3& extents) { return std::max({extents.x, extents.y, extents.z}); }

void SetSize(Vec3& extents, float size) {
  const float current = SizeOf(extents);
  if (!(current > 0) || !(size > 0)) return;
  const float factor = size / current;
  extents = {extents.x * factor, extents.y * factor, extents.z * factor};
}

void Apply(const Preset& preset, soft::Dynamics& dynamics) {
  dynamics.frequency = preset.frequency;
  dynamics.damping = preset.damping;
}

bool Matches(const Preset& preset, const soft::Dynamics& dynamics) {
  constexpr float kTolerance = 0.005f;  // the sliders show two decimals
  return std::fabs(dynamics.frequency - preset.frequency) < kTolerance &&
         std::fabs(dynamics.damping - preset.damping) < kTolerance;
}

std::string OtherSide(const std::string& name) {
  static constexpr const char* kPairs[][2] = {{".L", ".R"}, {" L ", " R "}, {"Left", "Right"},
                                              {"left", "right"}, {"_L", "_R"}};
  for (const auto& pair : kPairs)
    for (int side = 0; side < 2; ++side) {
      const size_t at = name.find(pair[side]);
      if (at == std::string::npos) continue;
      std::string other = name;
      other.replace(at, std::strlen(pair[side]), pair[1 - side]);
      return other;
    }
  return {};
}

RegionDef Mirrored(const RegionDef& source, int lateralAxis) {
  RegionDef mirrored = source;
  const std::string bone = OtherSide(source.bone);
  if (bone.empty()) return mirrored;
  mirrored.bone = bone;
  const std::string name = OtherSide(source.name);
  mirrored.name = name.empty() ? source.name + " (other side)" : name;
  if (source.parentAxes && lateralAxis >= 0 && lateralAxis < 3) {
    float* centre[3] = {&mirrored.shape.centre.x, &mirrored.shape.centre.y, &mirrored.shape.centre.z};
    float* rotation[3] = {&mirrored.shape.rotationDegrees.x, &mirrored.shape.rotationDegrees.y,
                          &mirrored.shape.rotationDegrees.z};
    // a reflection S across the lateral axis keeps rotations about that axis and reverses the
    // others: S Rz Ry Rx S = (S Rz S)(S Ry S)(S Rx S)
    *centre[lateralAxis] = -*centre[lateralAxis];
    for (int k = 0; k < 3; ++k)
      if (k != lateralAxis) *rotation[k] = -*rotation[k];
  }
  return mirrored;
}

}  // namespace phys::world
