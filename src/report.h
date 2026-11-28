// Read-only reports of the loaded actors (M1): skeleton, the bones the physics will use, and
// which of them each skinned mesh is weighted to.
#pragma once
#include <string>

namespace phys::report {

bool WriteActors(const std::string& path);

}  // namespace phys::report
