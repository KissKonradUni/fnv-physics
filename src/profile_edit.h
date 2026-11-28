// Profile edits that do not need the game: left/right names and mirroring a region.
// Platform independent, tested natively (tests/config_test.cpp).
#pragma once
#include <string>

#include "src/world.h"

namespace phys::world {

// The other side's name: ".L" <-> ".R", " L " <-> " R ", "Left" <-> "Right", "_L" <-> "_R"
// (the first pattern found); empty when the name has none.
std::string OtherSide(const std::string& name);

// `source` copied to the other side: the counterpart bone and name, and, when its shape is
// given along the parent's axes (shared by both sides), the centre and rotation mirrored
// across `lateralAxis` (0 x, 1 y, 2 z of that frame). Along a bone's own axes the values are
// copied as they are. A bone without a counterpart gives the source unchanged.
RegionDef Mirrored(const RegionDef& source, int lateralAxis);

}  // namespace phys::world
