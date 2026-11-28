// The menu's Physics tab and the in-world debug view (see ui.h).
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "src/engine.h"
#include "src/profile_edit.h"
#include "src/scene.h"
#include "src/ui.h"
#include "src/world.h"

namespace phys::ui {
namespace {

constexpr ImU32 kEllipsoidColour = IM_COL32(255, 182, 66, 200);
constexpr ImU32 kDimColour = IM_COL32(255, 182, 66, 90);        // not the selected ellipsoid
constexpr ImU32 kShapeOnlyColour = IM_COL32(140, 210, 255, 200);  // inflate only, not simulated
constexpr ImU32 kRestColour = IM_COL32(170, 170, 170, 220);
constexpr ImU32 kOffsetColour = IM_COL32(255, 230, 120, 255);
constexpr ImU32 kWeaponColour = IM_COL32(110, 190, 255, 230);
constexpr int kCircleSegments = 28;
// Editor ranges (owner, 2026-11-28: inflate ±1 and radii up to 40 were too small). Ctrl+click
// on a slider still accepts any typed value.
constexpr float kMinRadius = 0.2f, kMaxRadius = 80.0f;
constexpr float kMaxInflate = 5.0f;
constexpr float kPi = 3.14159265f;

bool g_debugView = false;
float g_kickSpeed = 120;

// The profile being edited (index into world::Profiles()) and the region being edited in it
// (highlighted in the debug view); -1: none.
int g_editedProfile = 0;
int g_selectedGroup = -1, g_selectedRegion = -1;
bool g_armedProfile = false;  // "delete profile" pressed once
// A delete button pressed once (it asks again); identifies group and region (-1: the group).
int g_armedGroup = -1, g_armedRegion = -2;

// Changes to the lists are applied after the widgets, so no index moves while they draw.
enum class Edit { kNone, kAddGroup, kDuplicateGroup, kDeleteGroup, kAddRegion, kDuplicateRegion,
                  kMirrorRegion, kDeleteRegion };
struct PendingEdit {
  Edit edit = Edit::kNone;
  int group = -1, region = -1;
} g_pending;

// Bone names of an actor's skeleton, for the bone picker (cached per root).
uintptr_t g_bonesRoot = 0;
std::vector<std::string> g_bones;
constexpr int kMaxSkeletonNodes = 1024;
constexpr float kMirrorTolerance = 0.05f;  // units: L and R translations mirror within this
// Biped bones (Bip01 Spine2, Pelvis) have their local Z axis to the side: the mirror axis
// when the skeleton cannot tell (no actor with both bones loaded).
constexpr int kDefaultLateralAxis = 2;

const world::ActorState* ReferenceActor() {
  const std::vector<world::ActorState>& actors = world::Actors();
  for (const world::ActorState& actor : actors)
    if (actor.player && actor.profile == g_editedProfile) return &actor;
  for (const world::ActorState& actor : actors)
    if (actor.profile == g_editedProfile) return &actor;
  return nullptr;
}

const std::vector<std::string>& SkeletonBones() {
  const world::ActorState* actor = ReferenceActor();
  const uintptr_t root = actor ? actor->root : 0;
  if (root == g_bonesRoot) return g_bones;
  g_bonesRoot = root;
  g_bones.clear();
  std::vector<uintptr_t> stack;
  if (root) stack.push_back(root);
  for (int visited = 0; !stack.empty() && visited < kMaxSkeletonNodes; ++visited) {
    const uintptr_t node = stack.back();
    stack.pop_back();
    if (!scene::IsNode(node)) continue;  // geometry is not a bone
    const std::string name = scene::Name(node);
    if (!name.empty()) g_bones.push_back(name);
    for (uintptr_t child : scene::Children(node)) stack.push_back(child);
  }
  std::sort(g_bones.begin(), g_bones.end());
  g_bones.erase(std::unique(g_bones.begin(), g_bones.end()), g_bones.end());
  return g_bones;
}

// A combo of the reference actor's bones with a filter; true when `bone` changed.
bool BonePicker(std::string& bone) {
  static char filter[64] = {};
  bool changed = false;
  if (ImGui::BeginCombo("Bone", bone.c_str(), ImGuiComboFlags_HeightLarge)) {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "filter", filter, sizeof filter);
    const std::vector<std::string>& bones = SkeletonBones();
    if (bones.empty()) ImGui::TextDisabled("No actor with this skeleton nearby: no bones to list.");
    for (const std::string& name : bones) {
      if (filter[0]) {
        std::string lower = name, needle = filter;
        for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : needle) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (lower.find(needle) == std::string::npos) continue;
      }
      if (ImGui::Selectable(name.c_str(), name == bone)) {
        bone = name;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  return changed;
}

// The axis (in the bones' parent frame) along which two mirrored bones' translations differ in
// sign, from the reference actor's skeleton.
int LateralAxis(const std::string& boneA, const std::string& boneB) {
  const world::ActorState* actor = ReferenceActor();
  if (!actor) return kDefaultLateralAxis;
  const uintptr_t a = scene::Find(actor->root, boneA.c_str());
  const uintptr_t b = scene::Find(actor->root, boneB.c_str());
  if (!a || !b || scene::Get<uintptr_t>(a + engine::av::kParent) != scene::Get<uintptr_t>(b + engine::av::kParent))
    return kDefaultLateralAxis;
  const Vec3 ta = scene::LocalTranslate(a), tb = scene::LocalTranslate(b);
  const float da[3] = {ta.x, ta.y, ta.z}, db[3] = {tb.x, tb.y, tb.z};
  int axis = kDefaultLateralAxis;
  float best = 0;
  for (int k = 0; k < 3; ++k) {
    const bool mirrored = std::fabs(da[k] + db[k]) < kMirrorTolerance;
    if (mirrored && std::fabs(da[k] - db[k]) > best) best = std::fabs(da[k] - db[k]), axis = k;
  }
  return axis;
}

// Copies a region to the other side, mirrored across the axis the skeleton shows; an existing
// region on the counterpart bone is overwritten (its name kept).
void MirrorRegion(world::GroupDef& group, int index) {
  const world::RegionDef& source = group.regions[size_t(index)];
  if (world::OtherSide(source.bone).empty()) return;
  const world::RegionDef mirrored =
      world::Mirrored(source, LateralAxis(source.bone, world::OtherSide(source.bone)));
  for (world::RegionDef& existing : group.regions)
    if (existing.bone == mirrored.bone) {
      const std::string keep = existing.name;
      existing = mirrored;
      existing.name = keep;
      return;
    }
  group.regions.insert(group.regions.begin() + index + 1, mirrored);
}

void ApplyPending(world::Profile& profile) {
  const PendingEdit edit = g_pending;
  g_pending = {};
  if (edit.edit == Edit::kNone) return;
  std::vector<world::GroupDef>& groups = profile.groups;
  const bool groupOk = edit.group >= 0 && edit.group < int(groups.size());
  const bool regionOk = groupOk && edit.region >= 0 &&
                        edit.region < int(groups[size_t(edit.group)].regions.size());
  switch (edit.edit) {
    case Edit::kAddGroup: {
      world::GroupDef group;
      group.name = "Group " + std::to_string(groups.size() + 1);
      groups.push_back(group);
      break;
    }
    case Edit::kDuplicateGroup:
      if (groupOk) {
        world::GroupDef copy = groups[size_t(edit.group)];
        copy.name += " copy";
        groups.insert(groups.begin() + edit.group + 1, copy);
      }
      break;
    case Edit::kDeleteGroup:
      if (groupOk) groups.erase(groups.begin() + edit.group);
      g_selectedGroup = g_selectedRegion = -1;
      break;
    case Edit::kAddRegion:
      if (groupOk) {
        world::RegionDef region;
        region.name = "Ellipsoid " + std::to_string(groups[size_t(edit.group)].regions.size() + 1);
        region.bone = "Bip01 Spine2";
        groups[size_t(edit.group)].regions.push_back(region);
        g_selectedGroup = edit.group;
        g_selectedRegion = int(groups[size_t(edit.group)].regions.size()) - 1;
      }
      break;
    case Edit::kDuplicateRegion:
      if (regionOk) {
        auto& regions = groups[size_t(edit.group)].regions;
        world::RegionDef copy = regions[size_t(edit.region)];
        copy.name += " copy";
        regions.insert(regions.begin() + edit.region + 1, copy);
      }
      break;
    case Edit::kMirrorRegion:
      if (regionOk) MirrorRegion(groups[size_t(edit.group)], edit.region);
      break;
    case Edit::kDeleteRegion:
      if (regionOk) {
        auto& regions = groups[size_t(edit.group)].regions;
        regions.erase(regions.begin() + edit.region);
      }
      g_selectedGroup = g_selectedRegion = -1;
      break;
    case Edit::kNone: break;
  }
  world::ProfileChanged();
}

// A delete button that asks once more; true on the second press.
bool DeleteButton(int group, int region) {
  const bool armed = g_armedGroup == group && g_armedRegion == region;
  if (ImGui::SmallButton(armed ? "Really delete?" : "Delete")) {
    if (armed) {
      g_armedGroup = -1, g_armedRegion = -2;
      return true;
    }
    g_armedGroup = group, g_armedRegion = region;
  }
  return false;
}

bool InputName(const char* label, std::string& name) {
  char buffer[64];
  std::snprintf(buffer, sizeof buffer, "%s", name.c_str());
  if (!ImGui::InputText(label, buffer, sizeof buffer)) return false;
  name = buffer;
  return true;
}

// World position to back-buffer pixels through the main camera; false when behind it.
bool Project(const float rows[3][4], const Vec3& p, ImVec2& out) {
  const float x = rows[0][0] * p.x + rows[0][1] * p.y + rows[0][2] * p.z + rows[0][3];
  const float y = rows[1][0] * p.x + rows[1][1] * p.y + rows[1][2] * p.z + rows[1][3];
  const float w = rows[2][0] * p.x + rows[2][1] * p.y + rows[2][2] * p.z + rows[2][3];
  if (w < 1e-3f) return false;
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  out = ImVec2((x / w * 0.5f + 0.5f) * size.x, (0.5f - y / w * 0.5f) * size.y);
  return true;
}

void DrawRegion(ImDrawList* list, const float rows[3][4], const world::RegionState& region,
                const world::RegionDef& def, ImU32 colour) {
  const Transform& bone = region.boneWorld;
  // shape axes in the bone's frame (region.axes maps parent axes into it)
  const Mat3 axes = region.axes * EulerDegrees(def.shape.rotationDegrees);
  const Vec3 centre = region.axes * def.shape.centre + region.localOffset;
  // three great circles of the displaced ellipsoid
  for (int plane = 0; plane < 3; ++plane) {
    ImVec2 previous{};
    bool hasPrevious = false;
    for (int i = 0; i <= kCircleSegments; ++i) {
      const float a = 2 * kPi * float(i) / kCircleSegments, c = std::cos(a), s = std::sin(a);
      Vec3 unit = plane == 0 ? Vec3{c, s, 0} : plane == 1 ? Vec3{c, 0, s} : Vec3{0, c, s};
      const Vec3 local = centre + axes * Mul(unit, def.shape.radii);
      ImVec2 point;
      const bool visible = Project(rows, bone.Apply(local), point);
      if (visible && hasPrevious) list->AddLine(previous, point, colour, 1.2f);
      previous = point;
      hasPrevious = visible;
    }
  }
  ImVec2 rest, moved;
  if (Project(rows, region.restWorld, rest) && Project(rows, bone.Apply(centre), moved)) {
    list->AddLine(rest, moved, kOffsetColour, 2.0f);
    list->AddCircleFilled(rest, 3.0f, kRestColour);
    list->AddCircleFilled(moved, 4.0f, kOffsetColour);
  }
}

template <typename T>
bool Drag3(const char* label, T& v, float speed, float min, float max, const char* format) {
  return ImGui::DragFloat3(label, &v.x, speed, min, max, format);
}

void DynamicsEditor(soft::Dynamics& d) {
  ImGui::SliderFloat("Frequency (Hz)", &d.frequency, 0.3f, 12.0f, "%.2f");
  ImGui::SetItemTooltip("How fast it springs back. Higher is firmer.");
  ImGui::SliderFloat("Damping ratio", &d.damping, 0.0f, 1.5f, "%.2f");
  ImGui::SetItemTooltip("1 stops without swinging; lower swings longer.");
  ImGui::SliderFloat("Inertia", &d.inertia, 0.0f, 2.0f, "%.2f");
  ImGui::SetItemTooltip("How much of the body's acceleration the region feels.");
  ImGui::SliderFloat("Rotation", &d.rotation, 0.0f, 2.0f, "%.2f");
  Drag3("Lever (units)", d.lever, 0.05f, -20, 20, "%.1f");
  ImGui::SetItemTooltip("Where the mass reaches from the bone: turning swings it out.");
  ImGui::SliderFloat("Gravity", &d.gravity, 0.0f, 2.0f, "%.2f");
  ImGui::SetItemTooltip("Extra sag under gravity (the meshes already rest in their sagging shape).");
  Drag3("Limit (units)", d.limit, 0.05f, 0.1f, 30, "%.1f");
  ImGui::SliderFloat("Smoothing (s)", &d.smoothing, 0.0f, 0.1f, "%.3f");
}

void ShapeEditor(soft::Shape& s) {
  Drag3("Centre", s.centre, 0.05f, -30, 30, "%.2f");
  Drag3("Rotation (deg)", s.rotationDegrees, 0.5f, -180, 180, "%.0f");
  Drag3("Radii", s.radii, 0.05f, kMinRadius, kMaxRadius, "%.2f");
  ImGui::SliderFloat("Strength", &s.strength, 0.0f, 2.0f, "%.2f");
  ImGui::SliderFloat("Falloff", &s.falloff, 0.2f, 6.0f, "%.2f");
  ImGui::SetItemTooltip("1 is soft, higher keeps the movement near the centre.");
  ImGui::SliderFloat("Inflate", &s.inflate, -kMaxInflate, kMaxInflate, "%.2f");
  ImGui::SetItemTooltip("Above 0 pushes the surface out from the centre, below 0 pulls it in; "
                        "the push peaks at about 0.4 x inflate x radius, part-way out. Static: "
                        "the movement adds on top. Ctrl+click to type any value.");
}

}  // namespace

// The profile picker: which skeleton's profile the editor shows, new profiles for skeletons
// nearby that have none, and deleting one (the human one stays). Returns the edited profile.
world::Profile& ProfilePicker() {
  std::vector<world::Profile>& profiles = world::Profiles();
  g_editedProfile = std::clamp(g_editedProfile, 0, int(profiles.size()) - 1);
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
  if (ImGui::BeginCombo("Profile", profiles[size_t(g_editedProfile)].name.c_str())) {
    for (int i = 0; i < int(profiles.size()); ++i)
      if (ImGui::Selectable(profiles[size_t(i)].name.c_str(), i == g_editedProfile)) {
        g_editedProfile = i;
        g_selectedGroup = g_selectedRegion = -1;
      }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("%s", profiles[size_t(g_editedProfile)].skeleton.c_str());
  ImGui::SameLine();
  const std::vector<world::UnmatchedSkeleton>& unmatched = world::Unmatched();
  ImGui::BeginDisabled(unmatched.empty());
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
  if (ImGui::BeginCombo("##new", "New profile for...")) {
    for (const world::UnmatchedSkeleton& skeleton : unmatched) {
      char label[256];
      std::snprintf(label, sizeof label, "%s: %s, %.0f units away (%d nearby)",
                    world::ProfileNameFor(skeleton.skeleton).c_str(),
                    skeleton.example.empty() ? "(no name)" : skeleton.example.c_str(),
                    skeleton.distance, skeleton.actors);
      if (ImGui::Selectable(label)) {
        profiles.push_back(world::NewProfile(skeleton.skeleton));
        g_editedProfile = int(profiles.size()) - 1;
        g_selectedGroup = g_selectedRegion = -1;
        world::ProfileChanged();
      }
      ImGui::SetItemTooltip("%s", skeleton.skeleton.c_str());
    }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  ImGui::SetItemTooltip(unmatched.empty() ? "Every skeleton nearby already has a profile."
                                          : "Skeletons of actors nearby that have no profile.");
  const bool builtIn = world::NormalizeSkeleton(profiles[size_t(g_editedProfile)].skeleton) ==
                       world::NormalizeSkeleton(world::kDefaultSkeleton);
  if (!builtIn) {
    ImGui::SameLine();
    if (ImGui::SmallButton(g_armedProfile ? "Really delete profile?" : "Delete profile")) {
      if (g_armedProfile) {
        profiles.erase(profiles.begin() + g_editedProfile);
        g_editedProfile = 0;
        g_selectedGroup = g_selectedRegion = -1;
        world::ProfileChanged();
      }
      g_armedProfile = !g_armedProfile;
    }
  }
  return profiles[size_t(g_editedProfile)];
}

void PhysicsTab() {
  world::Settings& settings = world::ActiveSettings();
  const world::Stats& stats = world::LastStats();

  ImGui::Checkbox("Simulation", &settings.enabled);
  ImGui::SameLine();
  ImGui::Checkbox("Debug view", &g_debugView);
  ImGui::SetItemTooltip("Draws each region's ellipsoid, its rest centre and how far it moved.");
  ImGui::TextDisabled("%d actors, %d regions, %d substeps, %.0f µs, frame %.1f ms", stats.actors,
                      stats.regions, stats.substeps, stats.cpuMicroseconds, stats.seconds * 1000);
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
  ImGui::SliderInt("Max actors", &settings.maxActors, 0, 64);
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
  ImGui::SliderFloat("Distance", &settings.maxDistance, 256, 16384, "%.0f");
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
  ImGui::SliderFloat("Time scale", &settings.timeScale, 0.0f, 2.0f, "%.2f");

  ImGui::SeparatorText("Try it");
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
  ImGui::SliderFloat("Kick speed", &g_kickSpeed, 10, 600, "%.0f u/s");
  if (ImGui::Button("Kick up")) world::Kick(0, {0, 0, g_kickSpeed});
  ImGui::SameLine();
  if (ImGui::Button("Kick sideways")) world::Kick(0, {g_kickSpeed, 0, 0});
  ImGui::SameLine();
  if (ImGui::Button("Kick forward")) world::Kick(0, {0, g_kickSpeed, 0});

  ImGui::SeparatorText("Regions");
  world::Profile& profile = ProfilePicker();
  if (ImGui::SmallButton("Add group")) g_pending = {Edit::kAddGroup};
  ImGui::SetItemTooltip("Groups switch together and can be limited to women or men.");
  for (int g = 0; g < int(profile.groups.size()); ++g) {
    world::GroupDef& group = profile.groups[size_t(g)];
    ImGui::PushID(g);
    char header[96];
    std::snprintf(header, sizeof header, "%s (%zu)###group", group.name.c_str(), group.regions.size());
    if (ImGui::CollapsingHeader(header)) {
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
      InputName("Name##group", group.name);
      ImGui::SameLine();
      if (ImGui::Checkbox("Enabled", &group.enabled)) world::ProfileChanged();
      ImGui::SameLine();
      int sex = int(group.sex);
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
      if (ImGui::Combo("Who", &sex, "everyone\0women\0men\0")) {
        group.sex = world::Sex(sex);
        world::ProfileChanged();
      }
      if (ImGui::SmallButton("Add ellipsoid")) g_pending = {Edit::kAddRegion, g};
      ImGui::SameLine();
      if (ImGui::SmallButton("Duplicate group")) g_pending = {Edit::kDuplicateGroup, g};
      ImGui::SameLine();
      if (DeleteButton(g, -1)) g_pending = {Edit::kDeleteGroup, g};
      for (int r = 0; r < int(group.regions.size()); ++r) {
        world::RegionDef& region = group.regions[size_t(r)];
        ImGui::PushID(r);
        const bool open = ImGui::TreeNode("region", "%s (%s)%s", region.name.c_str(),
                                          region.bone.c_str(), region.simulate ? "" : ", shape only");
        if (ImGui::IsItemToggledOpen() || ImGui::IsItemHovered()) g_selectedGroup = g, g_selectedRegion = r;
        if (open) {
          ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
          InputName("Name", region.name);
          ImGui::SameLine();
          ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
          if (BonePicker(region.bone)) world::ProfileChanged();
          if (ImGui::Checkbox("Simulate", &region.simulate)) world::ProfileChanged();
          ImGui::SetItemTooltip("Off: shape only (inflate / deflate), it does not move.");
          ImGui::SameLine();
          if (ImGui::Checkbox("Parent bone's axes", &region.parentAxes)) world::ProfileChanged();
          ImGui::SetItemTooltip(
              "Centre and rotation along the parent bone's axes, so mirrored bones share "
              "forward. Off: along this bone's own axes.");
          ShapeEditor(region.shape);
          if (region.simulate) {
            ImGui::Spacing();
            DynamicsEditor(region.dynamics);
          }
          if (ImGui::SmallButton("Duplicate")) g_pending = {Edit::kDuplicateRegion, g, r};
          ImGui::SameLine();
          const bool hasOtherSide = !world::OtherSide(region.bone).empty();
          ImGui::BeginDisabled(!hasOtherSide);
          if (ImGui::SmallButton("Copy to other side")) g_pending = {Edit::kMirrorRegion, g, r};
          ImGui::EndDisabled();
          ImGui::SetItemTooltip(hasOtherSide
                                    ? "Mirrors this ellipsoid onto %s (replaces it if present)."
                                    : "The bone's name has no left/right counterpart.",
                                world::OtherSide(region.bone).c_str());
          ImGui::SameLine();
          if (DeleteButton(g, r)) g_pending = {Edit::kDeleteRegion, g, r};
          if (ImGui::IsWindowFocused() && ImGui::IsAnyItemActive()) g_selectedGroup = g, g_selectedRegion = r;
          ImGui::TreePop();
        }
        ImGui::PopID();
      }
    }
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader("Holstered weapon")) {
    world::WeaponDef& weapon = profile.weapon;
    ImGui::Checkbox("Enabled##weapon", &weapon.enabled);
    ImGui::SameLine();
    ImGui::Checkbox("Melee", &weapon.melee);
    ImGui::SameLine();
    ImGui::Checkbox("Unarmed", &weapon.unarmed);
    ImGui::SetItemTooltip("Fist weapons spin about their grip: off by default.");
    ImGui::SameLine();
    ImGui::Checkbox("Thrown", &weapon.thrown);
    Drag3("Tip (model units)", weapon.tip, 0.1f, -60, 60, "%.1f");
    ImGui::SetItemTooltip("The end that swings, in the weapon model's own frame.");
    ImGui::SliderFloat("Max angle", &weapon.maxAngleDegrees, 0, 45, "%.0f°");
    ImGui::PushID("weapon");
    DynamicsEditor(weapon.dynamics);
    ImGui::PopID();
  }

  ApplyPending(profile);

  ImGui::SeparatorText("Live");
  for (const world::ActorState& actor : world::Actors()) {
    ImGui::Text("%s%s", actor.player ? "> " : "", actor.name.empty() ? "(no name)" : actor.name.c_str());
    for (const world::RegionState& region : actor.regions) {
      const world::RegionDef* def = world::FindDef(actor, region);
      if (!def) continue;  // edited this frame: rebound at the next update
      ImGui::SameLine();
      if (!region.bone) {
        ImGui::TextDisabled("[%s: no bone]", def->bone.c_str());
        continue;
      }
      // offset (units) and the target's acceleration (units/s²): what drives the region
      ImGui::TextDisabled("[%s %.2f, %.0f/s²]", def->name.c_str(), Length(region.localOffset),
                          Length(region.lastStep.targetAcceleration));
    }
    if (actor.weapon.swinging) {
      ImGui::SameLine();
      ImGui::TextDisabled("[weapon %.1f°]", actor.weapon.angleDegrees);
    }
    if (!actor.weapon.label.empty())
      ImGui::TextDisabled("   %s, holster %s%s", actor.weapon.label.c_str(),
                          actor.weapon.holsterName.c_str(),
                          actor.weapon.armHolster ? " (arm: not swung)" : "");
  }
}

void DrawDebugView() {
  if (!g_debugView) return;
  float rows[3][4];
  // the world camera as the frame started: at present, in first person, the engine has already
  // set it up for the first-person model's own field of view
  if (!world::FrameCamera(rows)) return;
  ImDrawList* list = ImGui::GetBackgroundDrawList();
  const bool anySelected = world::FindDef(g_editedProfile, g_selectedGroup, g_selectedRegion) != nullptr;
  for (const world::ActorState& actor : world::Actors()) {
    for (const world::RegionState& region : actor.regions) {
      const world::RegionDef* def = world::FindDef(actor, region);
      if (!region.bone || !def) continue;
      const bool selected = actor.profile == g_editedProfile && region.group == g_selectedGroup &&
                            region.region == g_selectedRegion;
      const ImU32 colour = !def->simulate                ? kShapeOnlyColour
                           : (!anySelected || selected) ? kEllipsoidColour
                                                        : kDimColour;
      DrawRegion(list, rows, region, *def, colour);
    }
    if (actor.weapon.swinging) {
      ImVec2 pivot, tip;
      if (Project(rows, actor.weapon.pivotWorld, pivot) && Project(rows, actor.weapon.tipWorld, tip)) {
        list->AddLine(pivot, tip, kWeaponColour, 2.0f);
        list->AddCircleFilled(tip, 4.0f, kWeaponColour);
      }
    }
  }
}

void SetDebugView(bool on) { g_debugView = on; }

}  // namespace phys::ui
