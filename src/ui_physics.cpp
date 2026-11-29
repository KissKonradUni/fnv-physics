// The menu's Body and Weapons pages, the Debug page's physics part and the in-world debug view
// (see ui.h; layout in DESIGN.md §7).
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "src/engine.h"
#include "src/icons.h"
#include "src/profile_edit.h"
#include "src/scene.h"
#include "src/ui.h"
#include "src/ui_widgets.h"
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
constexpr float kMaxStrength = 2.0f;
constexpr float kMinFrequency = 0.3f, kMaxFrequency = 12.0f;  // Hz
constexpr float kMaxDampingRatio = 1.5f;
constexpr float kMinLimit = 0.1f, kMaxLimit = 30.0f;          // units
constexpr float kMaxWeaponAngle = 45.0f;                      // degrees
constexpr float kPercent = 100.0f;                            // Simple shows shares as percent
constexpr float kPi = 3.14159265f;
// Layout, in em (the font size): the Body page's tree pane and the profile combos.
constexpr float kTreeEm = 16.0f;
constexpr float kProfileComboEm = 14.0f;
constexpr int kNameCapacity = 64;  // characters of a group or ellipsoid name, with the end

bool g_debugView = false;
float g_kickSpeed = 120;
float g_frozenTimeScale = 1;  // the time scale Freeze put aside (restored on unfreeze)
int g_bodyPageFrame = -1;     // the last ImGui frame the Body page was drawn in

// The profile being edited (index into world::Profiles()) and the selection in it: a group
// (region -1) or an ellipsoid; highlighted in the debug view while the Body page shows.
int g_editedProfile = 0;
int g_selectedGroup = -1, g_selectedRegion = -1;

// Simple / Advanced per ellipsoid (DESIGN.md §7): UI state, not saved. Keyed by (profile,
// group, region); the weapon's choice is (profile, -1, -1). Present: Advanced.
using EditorKey = std::tuple<int, int, int>;
std::set<EditorKey> g_advanced;

// Moves the keys when the lists change: `map` gives a key's new value, or none to drop it.
template <typename Map>
void RemapAdvanced(Map map) {
  std::set<EditorKey> next;
  for (const EditorKey& key : g_advanced)
    if (const std::optional<EditorKey> moved = map(key)) next.insert(*moved);
  g_advanced.swap(next);
}

// An index among siblings after inserting (delta +1) or removing (delta -1) at `at`.
std::optional<int> Shifted(int value, int at, int delta) {
  if (delta < 0 && value == at) return std::nullopt;
  return value >= at && (delta > 0 || value > at) ? value + delta : value;
}

void RegionInserted(int group, int at) {
  RemapAdvanced([&](EditorKey key) -> std::optional<EditorKey> {
    auto [profile, g, r] = key;
    if (profile == g_editedProfile && g == group && r >= 0) r = *Shifted(r, at, +1);
    return EditorKey{profile, g, r};
  });
}

void RegionRemoved(int group, int at) {
  RemapAdvanced([&](EditorKey key) -> std::optional<EditorKey> {
    auto [profile, g, r] = key;
    if (profile != g_editedProfile || g != group || r < 0) return key;
    const std::optional<int> moved = Shifted(r, at, -1);
    if (!moved) return std::nullopt;
    return EditorKey{profile, g, *moved};
  });
}

void GroupInserted(int at) {
  RemapAdvanced([&](EditorKey key) -> std::optional<EditorKey> {
    auto [profile, g, r] = key;
    if (profile == g_editedProfile && g >= 0) g = *Shifted(g, at, +1);
    return EditorKey{profile, g, r};
  });
}

void GroupRemoved(int at) {
  RemapAdvanced([&](EditorKey key) -> std::optional<EditorKey> {
    auto [profile, g, r] = key;
    if (profile != g_editedProfile || g < 0) return key;
    const std::optional<int> moved = Shifted(g, at, -1);
    if (!moved) return std::nullopt;
    return EditorKey{profile, *moved, r};
  });
}

void ProfileRemoved(int at) {
  RemapAdvanced([&](EditorKey key) -> std::optional<EditorKey> {
    const std::optional<int> moved = Shifted(std::get<0>(key), at, -1);
    if (!moved) return std::nullopt;
    return EditorKey{*moved, std::get<1>(key), std::get<2>(key)};
  });
}

bool Advanced(int group, int region) {
  return g_advanced.contains({g_editedProfile, group, region});
}

void SetAdvanced(int group, int region, bool advanced) {
  if (advanced)
    g_advanced.insert({g_editedProfile, group, region});
  else
    g_advanced.erase({g_editedProfile, group, region});
}

// The Simple / Advanced switch; true when Advanced is shown.
bool EditorModeRow(int group, int region) {
  static constexpr const char* kLabels[] = {"Simple", "Advanced"};
  static constexpr const char* kIcons[] = {icon::kPreset, icon::kAdvanced};
  static constexpr const char* kTips[] = {
      "A few plain controls over the same values.",
      "Every value of the shape and the motion."};
  RowLabel("Editor");
  int mode = Advanced(group, region) ? 1 : 0;
  if (Segmented("editor", &mode, 2, kLabels, kIcons, kTips)) SetAdvanced(group, region, mode == 1);
  return mode == 1;
}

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

std::string Lower(std::string text) {
  for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

// A combo of the reference actor's bones with a filter, filling the row; true when `bone`
// changed.
bool BonePicker(const char* id, std::string& bone) {
  static char filter[kNameCapacity] = {};
  bool changed = false;
  if (ImGui::BeginCombo(id, bone.c_str(), ImGuiComboFlags_HeightLarge)) {
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint("##filter", Label(icon::kBone, "filter").c_str(), filter, sizeof filter);
    const std::vector<std::string>& bones = SkeletonBones();
    if (bones.empty()) Hint("No actor with this skeleton nearby: no bones to list.");
    const std::string needle = Lower(filter);
    for (const std::string& name : bones) {
      if (!needle.empty() && Lower(name).find(needle) == std::string::npos) continue;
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
// region on the counterpart bone is overwritten (its name kept). Returns the counterpart's
// index and whether it was inserted (-1: the bone has no other side).
int MirrorRegion(world::GroupDef& group, int index, bool& inserted) {
  inserted = false;
  const world::RegionDef& source = group.regions[size_t(index)];
  if (world::OtherSide(source.bone).empty()) return -1;
  const world::RegionDef mirrored =
      world::Mirrored(source, LateralAxis(source.bone, world::OtherSide(source.bone)));
  for (size_t i = 0; i < group.regions.size(); ++i) {
    world::RegionDef& existing = group.regions[i];
    if (existing.bone != mirrored.bone) continue;
    const std::string keep = existing.name;
    existing = mirrored;
    existing.name = keep;
    return int(i);
  }
  group.regions.insert(group.regions.begin() + index + 1, mirrored);
  inserted = true;
  return index + 1;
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
      g_selectedGroup = int(groups.size()) - 1;
      g_selectedRegion = -1;
      break;
    }
    case Edit::kDuplicateGroup:
      if (groupOk) {
        world::GroupDef copy = groups[size_t(edit.group)];
        copy.name += " copy";
        groups.insert(groups.begin() + edit.group + 1, copy);
        GroupInserted(edit.group + 1);
        for (int r = 0; r < int(copy.regions.size()); ++r)
          if (Advanced(edit.group, r)) SetAdvanced(edit.group + 1, r, true);
        g_selectedGroup = edit.group + 1;
        g_selectedRegion = -1;
      }
      break;
    case Edit::kDeleteGroup:
      if (groupOk) {
        groups.erase(groups.begin() + edit.group);
        GroupRemoved(edit.group);
      }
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
        RegionInserted(edit.group, edit.region + 1);
        SetAdvanced(edit.group, edit.region + 1, Advanced(edit.group, edit.region));
        g_selectedGroup = edit.group;
        g_selectedRegion = edit.region + 1;
      }
      break;
    case Edit::kMirrorRegion:
      if (regionOk) {
        bool inserted = false;
        const int counterpart = MirrorRegion(groups[size_t(edit.group)], edit.region, inserted);
        if (counterpart >= 0) {
          if (inserted) RegionInserted(edit.group, counterpart);
          SetAdvanced(edit.group, counterpart, Advanced(edit.group, edit.region));
          g_selectedGroup = edit.group;
          g_selectedRegion = counterpart;
        }
      }
      break;
    case Edit::kDeleteRegion:
      if (regionOk) {
        auto& regions = groups[size_t(edit.group)].regions;
        regions.erase(regions.begin() + edit.region);
        RegionRemoved(edit.group, edit.region);
      }
      g_selectedGroup = edit.group;
      g_selectedRegion = -1;
      break;
    case Edit::kNone: break;
  }
  world::ProfileChanged();
}

bool InputName(const char* id, std::string& name) {
  char buffer[kNameCapacity];
  std::snprintf(buffer, sizeof buffer, "%s", name.c_str());
  if (!ImGui::InputText(id, buffer, sizeof buffer)) return false;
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

// --- Editors: Advanced (every field) and Simple (DESIGN.md §7), over the same values ----------

constexpr char kInflateHelp[] =
    "Above 0 pushes the surface out from the centre, below 0 pulls it in; the push peaks at "
    "about 0.4 x inflate x radius, part-way out. Static: the movement adds on top. Ctrl+click "
    "to type any value.";
constexpr char kFirmnessHelp[] = "How fast it springs back. Higher is firmer.";
constexpr char kBounceHelp[] =
    "How long it keeps swinging: 0 stops without a swing, 100% swings longest.";

void DynamicsAdvanced(soft::Dynamics& d) {
  SliderRow("Frequency", &d.frequency, kMinFrequency, kMaxFrequency, "%.2f Hz", kFirmnessHelp);
  SliderRow("Damping ratio", &d.damping, 0.0f, kMaxDampingRatio, "%.2f",
            "1 stops without swinging; lower swings longer.");
  SliderRow("Inertia", &d.inertia, 0.0f, 2.0f, "%.2f",
            "How much of the body's acceleration it feels.");
  SliderRow("Rotation", &d.rotation, 0.0f, 2.0f, "%.2f",
            "How much of the bone's turning it feels, at the lever.");
  Drag3Row("Lever", &d.lever.x, 0.05f, -20, 20, "%.1f",
           "Where the mass reaches from the bone, in units: turning swings it out.");
  SliderRow("Gravity", &d.gravity, 0.0f, 2.0f, "%.2f",
            "Extra sag under gravity (the meshes already rest in their sagging shape).");
  Drag3Row("Limit", &d.limit.x, 0.05f, kMinLimit, kMaxLimit, "%.1f",
           "The largest offset along the bone's axes, in units.");
  SliderRow("Smoothing", &d.smoothing, 0.0f, 0.1f, "%.3f s",
            "Smooths the measured acceleration over this time (hides animation noise).");
}

void ShapeAdvanced(world::RegionDef& region) {
  soft::Shape& s = region.shape;
  Drag3Row("Centre", &s.centre.x, 0.05f, -30, 30, "%.2f", "From the bone's origin, in units.");
  Drag3Row("Rotation", &s.rotationDegrees.x, 0.5f, -180, 180, "%.0f°", "About X, then Y, then Z.");
  Drag3Row("Radii", &s.radii.x, 0.05f, kMinRadius, kMaxRadius, "%.2f", "Along its own axes, in units.");
  SliderRow("Strength", &s.strength, 0.0f, kMaxStrength, "%.2f", "Multiplies the movement.");
  SliderRow("Falloff", &s.falloff, 0.2f, 6.0f, "%.2f",
            "1 is soft, higher keeps the movement near the centre.");
  SliderRow("Inflate", &s.inflate, -kMaxInflate, kMaxInflate, "%.2f", kInflateHelp);
  if (ToggleRow("Parent bone's axes", &region.parentAxes,
                "Centre and rotation along the parent bone's axes, so mirrored bones share "
                "forward. Off: along this bone's own axes."))
    world::ProfileChanged();
}

void ShapeSimple(soft::Shape& s) {
  float size = world::SizeOf(s.radii);
  if (SliderRow("Size", &size, kMinRadius, kMaxRadius, "%.1f units",
                "The largest radius; the others keep their proportion."))
    world::SetSize(s.radii, std::max(size, kMinRadius));
  float amount = s.strength * kPercent;
  if (SliderRow("Amount", &amount, 0.0f, kMaxStrength * kPercent, "%.0f%%",
                "How much of the motion reaches the mesh."))
    s.strength = amount / kPercent;
  SliderRow("Inflate", &s.inflate, -kMaxInflate, kMaxInflate, "%.2f", kInflateHelp);
}

// Firmness and bounce, shared by ellipsoids and weapons.
void MotionSimple(soft::Dynamics& d) {
  SliderRow("Firmness", &d.frequency, kMinFrequency, kMaxFrequency, "%.1f Hz", kFirmnessHelp);
  float bounce = world::BounceOf(d.damping) * kPercent;
  if (SliderRow("Bounce", &bounce, 0.0f, kPercent, "%.0f%%", kBounceHelp))
    d.damping = world::DampingFor(bounce / kPercent);
}

void PresetRow(soft::Dynamics& d) {
  RowLabel("Preset", "Sets firmness and bounce; everything else stays.");
  for (const world::Preset& preset : world::kPresets) {
    const bool current = world::Matches(preset, d);
    if (&preset != &world::kPresets[0]) ImGui::SameLine();
    if (current) {
      ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccent);
      ImGui::PushStyleColor(ImGuiCol_Text, kOnAccent);
    }
    if (ImGui::Button(preset.name)) world::Apply(preset, d);
    if (current) ImGui::PopStyleColor(3);
    HelpTooltip(preset.description);
  }
}

void DynamicsSimple(soft::Dynamics& d) {
  PresetRow(d);
  MotionSimple(d);
  float limit = world::SizeOf(d.limit);
  if (SliderRow("Movement limit", &limit, kMinLimit, kMaxLimit, "%.1f units",
                "How far it may move from rest at most; the axes keep their proportion."))
    world::SetSize(d.limit, std::max(limit, kMinLimit));
}

// --- Body page --------------------------------------------------------------------------------

bool BuiltIn(const world::Profile& profile) {
  return world::NormalizeSkeleton(profile.skeleton) == world::NormalizeSkeleton(world::kDefaultSkeleton);
}

std::string ProfileLabel(const world::Profile& profile) {
  return Label(BuiltIn(profile) ? icon::kHuman : icon::kCreature, profile.name.c_str());
}

// Which ellipsoid the tree and the inspector show: kept valid, and the first one when none is
// (an empty inspector says little).
void ValidateSelection(const world::Profile& profile) {
  const int groups = int(profile.groups.size());
  if (g_selectedGroup >= groups) g_selectedGroup = g_selectedRegion = -1;
  if (g_selectedGroup < 0 && groups > 0) {
    g_selectedGroup = 0;
    g_selectedRegion = profile.groups[0].regions.empty() ? -1 : 0;
  }
  if (g_selectedGroup >= 0 && g_selectedRegion >= int(profile.groups[size_t(g_selectedGroup)].regions.size()))
    g_selectedRegion = -1;
}

// A dim note drawn after the last tree node's label (the node spans the row, so SameLine
// would land past its end).
void TreeNote(const char* label, const char* note) {
  const ImVec2 min = ImGui::GetItemRectMin();
  const float x = min.x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::CalcTextSize(label).x +
                  ImGui::GetStyle().ItemSpacing.x;
  const float y = min.y + (ImGui::GetItemRectSize().y - ImGui::GetFontSize()) * 0.5f;
  ImGui::GetWindowDrawList()->AddText(ImVec2(x, y), Colour(kTextDim), note);
}

void Tree(world::Profile& profile) {
  const ImGuiTreeNodeFlags base = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
  for (int g = 0; g < int(profile.groups.size()); ++g) {
    const world::GroupDef& group = profile.groups[size_t(g)];
    ImGui::PushID(g);
    if (!group.enabled) ImGui::PushStyleColor(ImGuiCol_Text, kTextDim);
    const std::string label = Label(icon::kGroup, group.name.c_str());
    ImGuiTreeNodeFlags flags = base | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen;
    if (g == g_selectedGroup && g_selectedRegion < 0) flags |= ImGuiTreeNodeFlags_Selected;
    const bool open = ImGui::TreeNodeEx("group", flags, "%s", label.c_str());
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) g_selectedGroup = g, g_selectedRegion = -1;
    char count[16];
    std::snprintf(count, sizeof count, "%zu", group.regions.size());
    TreeNote(label.c_str(), count);
    if (open) {
      for (int r = 0; r < int(group.regions.size()); ++r) {
        const world::RegionDef& region = group.regions[size_t(r)];
        ImGui::PushID(r);
        const std::string name = Label(icon::kEllipsoid, region.name.c_str());
        ImGuiTreeNodeFlags leaf = base | ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (g == g_selectedGroup && r == g_selectedRegion) leaf |= ImGuiTreeNodeFlags_Selected;
        ImGui::TreeNodeEx("region", leaf, "%s", name.c_str());
        if (ImGui::IsItemClicked()) g_selectedGroup = g, g_selectedRegion = r;
        HelpTooltip(region.simulate ? region.bone.c_str() : (region.bone + ", shape only").c_str());
        TreeNote(name.c_str(), region.bone.c_str());
        ImGui::PopID();
      }
      ImGui::TreePop();
    }
    if (!group.enabled) ImGui::PopStyleColor();
    ImGui::PopID();
  }
  if (profile.groups.empty()) Hint("No groups yet.");
  ImGui::Spacing();
  if (ImGui::Button(Label(icon::kAdd, "Add group").c_str())) g_pending = {Edit::kAddGroup};
  HelpTooltip("Groups switch together and can be limited to women or men.");
}

void GroupInspector(world::GroupDef& group, int g) {
  Section("Group");
  RowLabel("Name");
  InputName("##name", group.name);
  if (ToggleRow("Enabled", &group.enabled, "Off: none of its ellipsoids are used.")) world::ProfileChanged();
  static constexpr const char* kWho[] = {"Everyone", "Women", "Men"};
  RowLabel("Who", "Which actors get this group.");
  int sex = int(group.sex);
  if (Segmented("who", &sex, 3, kWho)) {
    group.sex = world::Sex(sex);
    world::ProfileChanged();
  }
  ImGui::Spacing();
  if (ImGui::Button(Label(icon::kAdd, "Add ellipsoid").c_str())) g_pending = {Edit::kAddRegion, g};
  ImGui::SameLine();
  if (ImGui::Button(Label(icon::kDuplicate, "Duplicate").c_str())) g_pending = {Edit::kDuplicateGroup, g};
  ImGui::SameLine();
  if (ConfirmButton(icon::kDelete, "Delete", "Deletes the group and its ellipsoids."))
    g_pending = {Edit::kDeleteGroup, g};
}

void RegionInspector(world::RegionDef& region, int g, int r) {
  const ImGuiStyle& style = ImGui::GetStyle();
  // name, then duplicate, mirror and delete at the end of the line
  const float button = ImGui::GetFrameHeight();
  const float confirm = std::max(ImGui::CalcTextSize(Label(icon::kDelete, "Delete").c_str()).x,
                                 ImGui::CalcTextSize(Label(icon::kDelete, "Really?").c_str()).x) +
                        style.FramePadding.x * 2;
  const float buttons = IconsLoaded()
                            ? button * 2 + confirm + style.ItemSpacing.x * 3
                            : ImGui::CalcTextSize("Duplicate Copy to other side").x +
                                  style.FramePadding.x * 4 + confirm + style.ItemSpacing.x * 3;
  ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - buttons, button * 4));
  InputName("##name", region.name);
  ImGui::SameLine();
  if (IconButton(icon::kDuplicate, "Duplicate", "Duplicate this ellipsoid."))
    g_pending = {Edit::kDuplicateRegion, g, r};
  ImGui::SameLine();
  const std::string otherSide = world::OtherSide(region.bone);
  ImGui::BeginDisabled(otherSide.empty());
  const std::string mirrorTip = otherSide.empty()
                                    ? std::string("The bone's name has no left/right counterpart.")
                                    : "Mirrors this ellipsoid onto " + otherSide + " (replaces it if present).";
  if (IconButton(icon::kMirror, "Copy to other side", mirrorTip.c_str())) g_pending = {Edit::kMirrorRegion, g, r};
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ConfirmButton(icon::kDelete, "Delete", "Deletes this ellipsoid.")) g_pending = {Edit::kDeleteRegion, g, r};

  RowLabel("Bone", "The bone it moves with. The list is the nearest actor's skeleton.");
  if (BonePicker("##bone", region.bone)) world::ProfileChanged();
  if (ToggleRow("Moves", &region.simulate, "Off: shape only (inflate or deflate); it does not move."))
    world::ProfileChanged();
  const bool advanced = EditorModeRow(g, r);

  Section("Shape");
  if (advanced)
    ShapeAdvanced(region);
  else
    ShapeSimple(region.shape);
  if (!region.simulate) return;
  Section("Motion");
  if (advanced)
    DynamicsAdvanced(region.dynamics);
  else
    DynamicsSimple(region.dynamics);
}

// The profile picker: which skeleton's profile the editor shows, new profiles for skeletons
// nearby that have none, and deleting one (the human one stays). Returns the edited profile.
world::Profile& ProfilePicker() {
  std::vector<world::Profile>& profiles = world::Profiles();
  g_editedProfile = std::clamp(g_editedProfile, 0, int(profiles.size()) - 1);
  const float em = ImGui::GetFontSize();
  RowLabel("Profile", "Each skeleton has its own profile; actors with no profile stay vanilla.");
  ImGui::SetNextItemWidth(em * kProfileComboEm);
  if (ImGui::BeginCombo("##profile", ProfileLabel(profiles[size_t(g_editedProfile)]).c_str())) {
    for (int i = 0; i < int(profiles.size()); ++i) {
      ImGui::PushID(i);
      if (ImGui::Selectable(ProfileLabel(profiles[size_t(i)]).c_str(), i == g_editedProfile)) {
        g_editedProfile = i;
        g_selectedGroup = g_selectedRegion = -1;
      }
      HelpTooltip(profiles[size_t(i)].skeleton.c_str());
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  HelpTooltip(profiles[size_t(g_editedProfile)].skeleton.c_str());
  ImGui::SameLine();
  const std::vector<world::UnmatchedSkeleton>& unmatched = world::Unmatched();
  ImGui::BeginDisabled(unmatched.empty());
  ImGui::SetNextItemWidth(em * kProfileComboEm);
  if (ImGui::BeginCombo("##new", Label(icon::kAdd, "New profile for...").c_str(),
                        ImGuiComboFlags_HeightLarge)) {
    for (const world::UnmatchedSkeleton& skeleton : unmatched) {
      char label[256];
      std::snprintf(label, sizeof label, "%s: %s, %.0f units away (%d nearby)",
                    world::ProfileNameFor(skeleton.skeleton).c_str(),
                    skeleton.example.empty() ? "(no name)" : skeleton.example.c_str(),
                    skeleton.distance, skeleton.actors);
      if (ImGui::Selectable(Label(icon::kCreature, label).c_str())) {
        profiles.push_back(world::NewProfile(skeleton.skeleton));
        g_editedProfile = int(profiles.size()) - 1;
        g_selectedGroup = g_selectedRegion = -1;
        world::ProfileChanged();
      }
      HelpTooltip(skeleton.skeleton.c_str());
    }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  HelpTooltip(unmatched.empty() ? "Every skeleton nearby already has a profile."
                                : "Skeletons of actors nearby that have no profile.");
  if (!BuiltIn(profiles[size_t(g_editedProfile)])) {
    ImGui::SameLine();
    ImGui::PushID(g_editedProfile);
    if (ConfirmButton(icon::kDelete, "Delete profile", "Deletes this profile: its actors stay vanilla.")) {
      profiles.erase(profiles.begin() + g_editedProfile);
      ProfileRemoved(g_editedProfile);
      g_editedProfile = 0;
      g_selectedGroup = g_selectedRegion = -1;
      world::ProfileChanged();
    }
    ImGui::PopID();
  }
  return profiles[size_t(g_editedProfile)];
}

}  // namespace

void BodyPage() {
  g_bodyPageFrame = ImGui::GetFrameCount();
  Heading(icon::kBody, "Body");
  world::Profile& profile = ProfilePicker();
  ValidateSelection(profile);
  RowLabel("Show ellipsoids", "Draws each ellipsoid on the actors, the selected one brighter.");
  Toggle("##show", &g_debugView);
  ImGui::Spacing();

  const float height = ImGui::GetContentRegionAvail().y;
  if (BeginCard("tree", height, ImGui::GetFontSize() * kTreeEm)) Tree(profile);
  EndCard();
  ImGui::SameLine();
  if (BeginCard("inspector", height)) {
    ImGui::PushID(g_selectedGroup);
    ImGui::PushID(g_selectedRegion);
    if (g_selectedGroup < 0) {
      Hint("Add a group, then add ellipsoids to it. Each ellipsoid follows a bone and moves the "
           "meshes around it.");
    } else {
      world::GroupDef& group = profile.groups[size_t(g_selectedGroup)];
      if (g_selectedRegion < 0)
        GroupInspector(group, g_selectedGroup);
      else
        RegionInspector(group.regions[size_t(g_selectedRegion)], g_selectedGroup, g_selectedRegion);
    }
    ImGui::PopID();
    ImGui::PopID();
  }
  EndCard();

  ApplyPending(profile);
}

// --- Weapons page -----------------------------------------------------------------------------

void WeaponsPage() {
  Heading(icon::kWeapon, "Weapons");
  world::Profile& profile = ProfilePicker();
  world::WeaponDef& weapon = profile.weapon;
  Hint("A holstered weapon the actor carries swings a little as they move. Weapons holstered "
       "on an arm or a hand never swing.");

  Section("Which weapons");
  ToggleRow("Sway", &weapon.enabled, "Off: holstered weapons stay still.");
  ImGui::BeginDisabled(!weapon.enabled);
  ToggleRow("Melee", &weapon.melee, "One- and two-handed melee weapons.");
  ToggleRow("Unarmed", &weapon.unarmed, "Fist weapons spin about their grip: off by default.");
  ToggleRow("Thrown", &weapon.thrown, "Grenades, mines and thrown weapons.");

  Section("Motion");
  ImGui::PushID("weapon");
  const bool advanced = EditorModeRow(-1, -1);
  SliderRow("Max angle", &weapon.maxAngleDegrees, 0, kMaxWeaponAngle, "%.0f°",
            "How far the weapon may turn from its holstered pose.");
  if (advanced) {
    Drag3Row("Tip", &weapon.tip.x, 0.1f, -60, 60, "%.1f",
             "The end that swings, in the weapon model's own frame (units).");
    DynamicsAdvanced(weapon.dynamics);
  } else {
    MotionSimple(weapon.dynamics);
  }
  ImGui::PopID();
  ImGui::EndDisabled();

  Section("Now");
  if (!ImGui::BeginTable("weapons", 4,
                         ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                             ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
    return;
  ImGui::TableSetupColumn("Actor", ImGuiTableColumnFlags_WidthStretch, 2.0f);
  ImGui::TableSetupColumn("Weapon", ImGuiTableColumnFlags_WidthStretch, 2.5f);
  ImGui::TableSetupColumn("Holster", ImGuiTableColumnFlags_WidthStretch, 1.6f);
  ImGui::TableSetupColumn("Swing", ImGuiTableColumnFlags_WidthStretch, 0.8f);
  ImGui::TableHeadersRow();
  int rows = 0;
  for (const world::ActorState& actor : world::Actors()) {
    if (actor.weapon.label.empty()) continue;
    ++rows;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Text("%s%s", actor.player ? "> " : "", actor.name.empty() ? "(no name)" : actor.name.c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(actor.weapon.label.c_str());
    HelpTooltip(actor.weapon.label.c_str());  // the column may cut it
    ImGui::TableNextColumn();
    ImGui::TextColored(actor.weapon.armHolster ? kTextDim : kText, "%s%s", actor.weapon.holsterName.c_str(),
                       actor.weapon.armHolster ? " (arm)" : "");
    ImGui::TableNextColumn();
    if (actor.weapon.swinging)
      ImGui::Text("%.1f°", actor.weapon.angleDegrees);
    else
      ImGui::TextColored(kTextDim, "still");
  }
  ImGui::EndTable();
  if (!rows) Hint("No simulated actor carries a holstered weapon.");
}

// --- Debug page: the physics part --------------------------------------------------------------

void DebugPhysics() {
  world::Settings& settings = world::ActiveSettings();
  Section("Physics");
  ToggleRow("Show ellipsoids", &g_debugView,
            "Draws each ellipsoid, its rest centre and how far it moved, on every simulated actor.");
  bool frozen = settings.timeScale == 0;
  if (ToggleRow("Freeze", &frozen, "Stops the simulation where it is (time scale 0); off restores it.")) {
    if (frozen) {
      g_frozenTimeScale = settings.timeScale > 0 ? settings.timeScale : 1.0f;
      settings.timeScale = 0;
    } else {
      settings.timeScale = g_frozenTimeScale;
    }
  }
  SliderRow("Kick speed", &g_kickSpeed, 10, 600, "%.0f units/s", "How hard the kick buttons push.");
  RowLabel("Kick", "Pushes every simulated ellipsoid of every actor once.");
  if (ImGui::Button(Label(icon::kKick, "Up").c_str())) world::Kick(0, {0, 0, g_kickSpeed});
  ImGui::SameLine();
  if (ImGui::Button(Label(icon::kKick, "Sideways").c_str())) world::Kick(0, {g_kickSpeed, 0, 0});
  ImGui::SameLine();
  if (ImGui::Button(Label(icon::kKick, "Forward").c_str())) world::Kick(0, {0, g_kickSpeed, 0});

  Section("Live");
  if (world::Actors().empty()) Hint("No actor is simulated.");
  for (const world::ActorState& actor : world::Actors()) {
    ImGui::Text("%s%s", actor.player ? "> " : "", actor.name.empty() ? "(no name)" : actor.name.c_str());
    for (const world::RegionState& region : actor.regions) {
      const world::RegionDef* def = world::FindDef(actor, region);
      if (!def) continue;  // edited this frame: rebound at the next update
      ImGui::SameLine();
      if (!region.bone) {
        ImGui::TextColored(kTextDim, "[%s: no bone]", def->bone.c_str());
        continue;
      }
      // offset (units) and the target's acceleration (units/s²): what drives the region
      ImGui::TextColored(kTextDim, "[%s %.2f, %.0f/s²]", def->name.c_str(), Length(region.localOffset),
                         Length(region.lastStep.targetAcceleration));
    }
    if (actor.weapon.swinging) {
      ImGui::SameLine();
      ImGui::TextColored(kTextDim, "[weapon %.1f°]", actor.weapon.angleDegrees);
    }
  }
}

// --- Debug view --------------------------------------------------------------------------------

void DrawDebugView() {
  if (!g_debugView) return;
  float rows[3][4];
  // the world camera as the frame started: at present, in first person, the engine has already
  // set it up for the first-person model's own field of view
  if (!world::FrameCamera(rows)) return;
  ImDrawList* list = ImGui::GetBackgroundDrawList();
  // the selection is highlighted while the Body page shows (drawn last frame: this runs first)
  const bool editing = g_bodyPageFrame >= ImGui::GetFrameCount() - 1;
  const bool anySelected =
      editing && world::FindDef(g_editedProfile, g_selectedGroup, g_selectedRegion) != nullptr;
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

bool SetEditorMode(const char* mode) {
  const bool advanced = std::strcmp(mode, "advanced") == 0;
  if (!advanced && std::strcmp(mode, "simple") != 0) return false;
  const std::vector<world::Profile>& profiles = world::Profiles();
  g_editedProfile = std::clamp(g_editedProfile, 0, int(profiles.size()) - 1);
  ValidateSelection(profiles[size_t(g_editedProfile)]);
  SetAdvanced(g_selectedGroup, g_selectedRegion, advanced);
  SetAdvanced(-1, -1, advanced);
  return true;
}

}  // namespace phys::ui
