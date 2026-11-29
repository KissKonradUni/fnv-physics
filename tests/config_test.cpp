// Native tests of src/config: the built-in profile survives a JSON round trip, missing fields
// keep their defaults, enums and vectors have their file form, broken text is rejected.
#include "src/config.h"
#include "src/hotkey.h"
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

  // profiles: matching by skeleton, names, new profiles, completing a file's list
  {
    using world::Profile;
    CHECK(world::NormalizeSkeleton("") == "characters\\_male\\skeleton.nif", "empty is the default");
    CHECK(world::NormalizeSkeleton("Creatures/Dog/Skeleton.NIF") == "creatures\\dog\\skeleton.nif",
          "case and slashes");
    std::vector<Profile> profiles{world::DefaultProfile(), world::NewProfile("Creatures\\Dog\\Skeleton.nif")};
    CHECK(world::MatchProfile(profiles, "") == 0, "NPCs (empty path) get the human profile");
    CHECK(world::MatchProfile(profiles, "CHARACTERS\\_MALE\\SKELETON.NIF") == 0, "case-insensitive");
    CHECK(world::MatchProfile(profiles, "creatures\\dog\\skeleton.nif") == 1, "the dog");
    CHECK(world::MatchProfile(profiles, "creatures\\brahmin\\skeleton.nif") == -1, "no profile: vanilla");
    CHECK(world::MatchProfile({}, "") == -1, "no profiles at all");
    CHECK(profiles[1].name == "Dog" && profiles[1].groups.empty() && !profiles[1].weapon.enabled,
          "a new profile is empty, named after its folder, weapon sway off");
    CHECK(world::ProfileNameFor("") == "Human" && world::ProfileNameFor("creatures\\nvdeathclaw\\skeleton.nif") ==
              "Nvdeathclaw" && world::ProfileNameFor("skeleton.nif") == "skeleton.nif", "names");

    std::vector<Profile> fromFile{world::NewProfile("creatures\\dog\\skeleton.nif")};
    fromFile[0].name.clear();
    world::CompleteProfiles(fromFile);
    CHECK(fromFile.size() == 2 && world::MatchProfile(fromFile, "") == 0 && fromFile[1].name == "Dog",
          "the built-in profile is added first; an unnamed profile gets its name");
    std::vector<Profile> already{world::DefaultProfile()};
    already[0].groups.clear();
    world::CompleteProfiles(already);
    CHECK(already.size() == 1 && already[0].groups.empty(), "a file's own human profile is kept as it is");

    config::File two;
    two.profiles = profiles;
    config::File twoBack;
    CHECK(config::Read(config::Write(two), twoBack, error) && twoBack.profiles.size() == 2 &&
              twoBack.profiles[1].skeleton == "creatures\\dog\\skeleton.nif" && twoBack.profiles[1].name == "Dog",
          "two profiles in the file");
    config::File old;
    CHECK(config::Read("{\"profiles\": [{\"skeleton\": \"x\\\\y\\\\skeleton.nif\"}]}", old, error) &&
              old.profiles.size() == 1 && old.profiles[0].name.empty(),
          "a profile without a name still loads (%s)", error.c_str());
  }

  // the Simple editor's mappings
  {
    CHECK(world::BounceOf(1.0f) == 0 && world::BounceOf(1.4f) == 0 && world::BounceOf(world::kMinDamping) == 1,
          "bounce ends");
    for (float bounce : {0.0f, 0.25f, 0.5f, 0.8f, 1.0f})
      CHECK(std::fabs(world::BounceOf(world::DampingFor(bounce)) - bounce) < 1e-5f, "bounce %g round trip", bounce);
    Vec3 radii{8, 4, 2};
    world::SetSize(radii, 4);
    CHECK(world::SizeOf(radii) == 4 && radii.y == 2 && radii.z == 1, "size keeps proportions");
    soft::Dynamics dynamics;
    dynamics.gravity = 0.3f;
    world::Apply(world::kPresets[1], dynamics);
    CHECK(world::Matches(world::kPresets[1], dynamics) && !world::Matches(world::kPresets[0], dynamics) &&
              dynamics.gravity == 0.3f, "presets set frequency and damping only");
    const world::Profile builtIn = world::DefaultProfile();
    CHECK(world::Matches(world::kPresets[1], builtIn.groups[0].regions[0].dynamics), "Natural is the built-in breast tuning");
  }

  // hotkeys: text form, modifiers, refused keys
  {
    using hotkey::Modifier;
    CHECK(config::File{}.menu.hotkey == "Home" && hotkey::Parse("Home") == hotkey::Default(), "default");
    const auto ctrlF10 = hotkey::Parse("ctrl+f10");
    CHECK(ctrlF10 && ctrlF10->key == 0x79 && ctrlF10->modifier == Modifier::kCtrl, "Ctrl+F10");
    CHECK(ctrlF10 && hotkey::Format(*ctrlF10) == "Ctrl+F10", "formatted back");
    for (const char* text : {"Home", "Alt+K", "Shift+Numpad5", "F1", "Ctrl+0", "PageDown", "Pause"}) {
      const auto parsed = hotkey::Parse(text);
      CHECK(parsed && hotkey::Format(*parsed) == text, "round trip of %s", text);
    }
    for (const char* text : {"", "Esc", "Tab", "~", "Ctrl+Tab", "Shift", "Ctrl+", "Meta+K", "F13",
                             "Hyper", "Ctrl+Alt+K", "CapsLock"})
      CHECK(!hotkey::Parse(text), "%s is refused", text);
    CHECK(hotkey::Check(0x1B) == hotkey::Verdict::kReserved && hotkey::Check(0xA2) == hotkey::Verdict::kModifier &&
              hotkey::Check(0xBA) == hotkey::Verdict::kUnnamed && hotkey::Check(0x24) == hotkey::Verdict::kAllowed,
          "verdicts");
    int count = 0;
    const hotkey::NamedKey* keys = hotkey::NamedKeys(count);
    for (int i = 0; i < count; ++i)
      if (hotkey::Check(keys[i].key) == hotkey::Verdict::kAllowed) {
        const auto parsed = hotkey::Parse(keys[i].name);
        CHECK(parsed && parsed->key == keys[i].key, "every allowed name parses (%s)", keys[i].name);
      }
    config::File withKey;
    withKey.menu.hotkey = "Alt+F5";
    config::File keyBack;
    CHECK(config::Read(config::Write(withKey), keyBack, error) && keyBack.menu.hotkey == "Alt+F5",
          "hotkey in the file");
  }

  if (g_failures) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("config_test: all passed (%zu bytes)\n", text.size());
  return 0;
}
