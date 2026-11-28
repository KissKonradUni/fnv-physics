#include "src/profile_edit.h"

#include <cstring>

namespace phys::world {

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
