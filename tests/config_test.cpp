// Native tests of src/config: the built-in profile survives a JSON round trip, missing fields
// keep their defaults, enums and vectors have their file form, broken text is rejected.
#include "src/config.h"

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

  if (g_failures) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("config_test: all passed (%zu bytes)\n", text.size());
  return 0;
}
