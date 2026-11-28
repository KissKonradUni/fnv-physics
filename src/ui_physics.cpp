// The menu's Physics tab and the in-world debug view (see ui.h).
#include <imgui.h>

#include <cmath>
#include <cstdio>

#include "src/scene.h"
#include "src/ui.h"
#include "src/world.h"

namespace phys::ui {
namespace {

constexpr ImU32 kEllipsoidColour = IM_COL32(255, 182, 66, 200);
constexpr ImU32 kRestColour = IM_COL32(170, 170, 170, 220);
constexpr ImU32 kOffsetColour = IM_COL32(255, 230, 120, 255);
constexpr ImU32 kWeaponColour = IM_COL32(110, 190, 255, 230);
constexpr int kCircleSegments = 28;
constexpr float kPi = 3.14159265f;

bool g_debugView = false;
float g_kickSpeed = 120;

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
                const world::RegionDef& def) {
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
      if (visible && hasPrevious) list->AddLine(previous, point, kEllipsoidColour, 1.2f);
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
  Drag3("Radii", s.radii, 0.05f, 0.2f, 40, "%.2f");
  ImGui::SliderFloat("Strength", &s.strength, 0.0f, 2.0f, "%.2f");
  ImGui::SliderFloat("Falloff", &s.falloff, 0.2f, 6.0f, "%.2f");
  ImGui::SetItemTooltip("1 is soft, higher keeps the movement near the centre.");
}

}  // namespace

void PhysicsTab() {
  world::Settings& settings = world::ActiveSettings();
  world::Profile& profile = world::ActiveProfile();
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
  for (int g = 0; g < int(profile.groups.size()); ++g) {
    world::GroupDef& group = profile.groups[g];
    ImGui::PushID(g);
    if (ImGui::CollapsingHeader(group.name.c_str())) {
      if (ImGui::Checkbox("Enabled", &group.enabled)) world::ProfileChanged();
      ImGui::SameLine();
      int sex = int(group.sex);
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
      if (ImGui::Combo("Who", &sex, "everyone\0women\0men\0")) {
        group.sex = world::Sex(sex);
        world::ProfileChanged();
      }
      for (int r = 0; r < int(group.regions.size()); ++r) {
        world::RegionDef& region = group.regions[r];
        ImGui::PushID(r);
        if (ImGui::TreeNode("region", "%s (%s)", region.name.c_str(), region.bone.c_str())) {
          if (ImGui::Checkbox("Parent bone's axes", &region.parentAxes)) world::ProfileChanged();
          ImGui::SetItemTooltip(
              "Centre and rotation along the parent bone's axes, so mirrored bones share "
              "forward. Off: along this bone's own axes.");
          ShapeEditor(region.shape);
          ImGui::Spacing();
          DynamicsEditor(region.dynamics);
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

  ImGui::SeparatorText("Live");
  for (const world::ActorState& actor : world::Actors()) {
    ImGui::Text("%s%s", actor.player ? "> " : "", actor.name.empty() ? "(no name)" : actor.name.c_str());
    for (const world::RegionState& region : actor.regions) {
      const world::RegionDef& def = profile.groups[region.group].regions[region.region];
      ImGui::SameLine();
      if (!region.bone) {
        ImGui::TextDisabled("[%s: no bone]", def.bone.c_str());
        continue;
      }
      // offset (units) and the target's acceleration (units/s²): what drives the region
      ImGui::TextDisabled("[%s %.2f, %.0f/s²]", def.name.c_str(), Length(region.localOffset),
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
  const world::Profile& profile = world::ActiveProfile();
  for (const world::ActorState& actor : world::Actors()) {
    for (const world::RegionState& region : actor.regions)
      if (region.bone) DrawRegion(list, rows, region, profile.groups[region.group].regions[region.region]);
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
