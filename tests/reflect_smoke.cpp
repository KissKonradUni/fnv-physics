// Build check: reflect-cpp's JSON round trip compiles and links for 32-bit Windows (clang-cl).
#include <rfl.hpp>
#include <rfl/json.hpp>

#include <array>
#include <cstdio>
#include <string>
#include <vector>

struct Ellipsoid {
  std::string name;
  std::string bone;
  std::array<float, 3> radii;
  float falloff;
};
struct Group {
  std::string name;
  std::vector<Ellipsoid> ellipsoids;
};

int main() {
  const Group group{"Breasts", {{"L base", "breast.L", {6, 5, 5}, 1.5f}}};
  const std::string text = rfl::json::write(group);
  const auto back = rfl::json::read<Group>(text);
  std::printf("%s\n%s\n", text.c_str(), back ? "round trip ok" : back.error().what().c_str());
  return back && back->ellipsoids[0].radii[1] == 5.0f ? 0 : 1;
}
