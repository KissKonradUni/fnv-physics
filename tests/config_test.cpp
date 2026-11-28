// Native tests of src/config: the built-in profile survives a JSON round trip, missing fields
// keep their defaults, enums and vectors have their file form, broken text is rejected.
#include "src/config.h"
#include "src/profile_edit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

using namespace phys;

namespace {
int g_failures = 0;
#define CHECK(condition, ...)                                         \
  do {                                                                \
    if (!(condition)) {                                               \
      std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #condition); \
      std::printf(__VA_ARGS__);                                       \
      std::printf("\n");                                              \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)
}  // namespace

int main() {
  config::File file;
  file.profiles.push_back(world::DefaultProfile());
  file.menu.scale = 1.25f;
  file.simulation.maxActors = 9;
  const std::string text = config::Write(file);

  config::File back;
  std::string error;
  CHECK(config::Read(text, back, error), "%s", error.c_str());
  CHECK(config::Write(back) == text, "the second write differs");
  CHECK(back.profiles.size() == 1 && back.profiles[0].groups.size() == 2, "profile shape");
  if (!back.profiles.empty() && !back.profiles[0].groups.empty()) {
    const world::RegionDef& region = back.profiles[0].groups[0].regions[0];
    CHECK(region.bone == "breast.L" && region.shape.radii.y == 8.0f && region.shape.centre.y == 2.0f,
          "region values");
    CHECK(back.profiles[0].groups[0].sex == world::Sex::kFemale, "sex filter");
  }
  CHECK(back.menu.scale == 1.25f && back.simulation.maxActors == 9, "settings");
  CHECK(text.find("\"max_angle_degrees\"") != std::string::npos, "snake_case field names");
  CHECK(text.find("\"sex\": \"female\"") != std::string::npos || text.find("\"sex\":\"female\"") != std::string::npos,
        "sex as a word");
  CHECK(text.find("\"radii\": [") != std::string::npos || text.find("\"radii\":[") != std::string::npos,
        "vectors as arrays");

  config::File partial;
  CHECK(config::Read("{\"menu\": {\"scale\": 1.5}}", partial, error), "%s", error.c_str());
  CHECK(partial.menu.scale == 1.5f && partial.version == config::kVersion &&
            partial.simulation.maxActors == world::Settings{}.maxActors && partial.profiles.empty(),
        "missing fields keep their defaults");

  config::File untouched;
  untouched.menu.scale = 0.75f;
  CHECK(!config::Read("{\"menu\": ", untouched, error) && !error.empty(), "broken JSON is rejected");
  CHECK(untouched.menu.scale == 0.75f, "a failed read leaves the target alone");

  // left/right names and mirroring
  CHECK(world::OtherSide("breast.L") == "breast.R" && world::OtherSide("breast.R") == "breast.L", "dot");
  CHECK(world::OtherSide("Bip01 L Buttock") == "Bip01 R Buttock", "biped");
  CHECK(world::OtherSide("Left") == "Right" && world::OtherSide("Bip01 Spine2").empty(), "names");
  world::RegionDef left;
  left.name = "Left";
  left.bone = "Bip01 L Thigh";
  left.shape.centre = {1, 2, 3};
  left.shape.rotationDegrees = {10, 20, 30};
  left.shape.inflate = 0.25f;
  const world::RegionDef right = world::Mirrored(left, 2);
  CHECK(right.bone == "Bip01 R Thigh" && right.name == "Right", "mirrored names");
  CHECK(right.shape.centre.x == 1 && right.shape.centre.y == 2 && right.shape.centre.z == -3, "centre");
  CHECK(right.shape.rotationDegrees.x == -10 && right.shape.rotationDegrees.y == -20 &&
            right.shape.rotationDegrees.z == 30, "rotation");
  CHECK(right.shape.inflate == 0.25f, "other values copied");
  // the mirrored rotation is the reflection of the original: S R S
  {
    Mat3 reflect;
    reflect.m[2][2] = -1;
    const Mat3 expected = reflect * EulerDegrees(left.shape.rotationDegrees) * reflect;
    const Mat3 actual = EulerDegrees(right.shape.rotationDegrees);
    float worst = 0;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) worst = std::max(worst, std::fabs(expected.m[i][j] - actual.m[i][j]));
    CHECK(worst < 1e-5f, "rotation is the reflection (off by %g)", worst);
  }
  left.parentAxes = false;
  CHECK(world::Mirrored(left, 2).shape.centre.z == 3, "own axes: copied as is");

  if (g_failures) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("config_test: all passed (%zu bytes)\n", text.size());
  return 0;
}
