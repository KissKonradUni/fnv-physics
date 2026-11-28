#include "src/ui.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "src/actors.h"
#include "src/deform.h"
#include "src/hotkey.h"
#include "src/scene.h"
#include "src/store.h"
#include "src/world.h"

namespace phys::ui {
namespace {

constexpr int kSnapshotFrames = 30;  // the actor list refreshes twice a second at 60 fps
constexpr float kWindowWidthShare = 0.34f;
constexpr float kWindowHeightShare = 0.80f;

// Palette: dark neutral panels, one warm accent (the amber of the game's HUD).
constexpr ImVec4 kAccent{1.00f, 0.71f, 0.26f, 1.00f};
constexpr ImVec4 kAccentDim{0.62f, 0.42f, 0.14f, 1.00f};
constexpr ImVec4 kText{0.92f, 0.90f, 0.86f, 1.00f};
constexpr ImVec4 kTextDim{0.58f, 0.56f, 0.52f, 1.00f};
constexpr ImVec4 kGood{0.47f, 0.80f, 0.42f, 1.00f};
constexpr ImVec4 kBad{0.90f, 0.38f, 0.32f, 1.00f};

actors::Snapshot g_snapshot;
int g_snapshotAge = kSnapshotFrames;
uint32_t g_selected = 0;  // refId of the selected actor
constexpr float kMinUserScale = 0.6f, kMaxUserScale = 2.0f;
float g_userScale = 1.0f;     // saved in the config file
float g_pendingScale = 1.0f;  // the slider while dragging (applied on release)
constexpr int kDirtyCheckFrames = 15;  // the unsaved marker serializes everything: not every frame
int g_dirtyAge = kDirtyCheckFrames;
bool g_dirty = false;
bool g_confirmReset = false;

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
          a.w + (b.w - a.w) * t};
}

void HelpMarker(const char* text) {
  ImGui::SameLine();
  ImGui::TextDisabled("(?)");
  if (ImGui::BeginItemTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}

bool ModeButton(const char* label, bool active, const char* tooltip) {
  if (active) {
    ImGui::PushStyleColor(ImGuiCol_Button, kAccentDim);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentDim);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
  }
  const bool clicked = ImGui::Button(label);
  if (active) ImGui::PopStyleColor(3);
  ImGui::SetItemTooltip("%s", tooltip);
  return clicked;
}

// Save / Revert / Defaults with an unsaved-changes marker. Nothing is saved automatically.
void ConfigBar() {
  if (++g_dirtyAge >= kDirtyCheckFrames) {
    g_dirty = store::Dirty();
    g_dirtyAge = 0;
  }
  ImGui::TextColored(kTextDim, "Config");
  ImGui::SameLine();
  if (ImGui::Button("Save")) {
    store::Save();
    g_dirtyAge = kDirtyCheckFrames;
  }
  ImGui::SetItemTooltip("Writes %s", store::Path().c_str());
  ImGui::SameLine();
  if (ImGui::Button("Revert")) {
    store::Revert();
    g_pendingScale = g_userScale;
    g_dirtyAge = kDirtyCheckFrames;
  }
  ImGui::SetItemTooltip(store::FileExists() ? "Back to the saved file."
                                            : "No file yet: back to the built-in defaults.");
  ImGui::SameLine();
  if (!g_confirmReset) {
    if (ImGui::Button("Defaults")) g_confirmReset = true;
    ImGui::SetItemTooltip("The built-in defaults (not saved until you press Save).");
  } else {
    if (ImGui::Button("Really reset?")) {
      store::ResetToDefaults();
      g_pendingScale = g_userScale;
      g_confirmReset = false;
      g_dirtyAge = kDirtyCheckFrames;
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep")) g_confirmReset = false;
  }
  ImGui::SameLine();
  if (!store::LastError().empty())
    ImGui::TextColored(kBad, "  %s", store::LastError().c_str());
  else if (g_dirty)
    ImGui::TextColored(kAccent, "  unsaved changes");
  else
    ImGui::TextColored(kTextDim, store::FileExists() ? "  saved" : "  defaults (no file yet)");
}

void Header(overlay::InputMode& mode) {
  ImGui::TextColored(kTextDim, "Input");
  ImGui::SameLine();
  if (ModeButton("Menu", mode == overlay::InputMode::kMenu,
                 "Keyboard and mouse go to this menu."))
    mode = overlay::InputMode::kMenu;
  ImGui::SameLine();
  if (ModeButton("Walk", mode == overlay::InputMode::kWalk,
                 "The mouse goes to this menu, the keyboard to the game: walk around while "
                 "tuning."))
    mode = overlay::InputMode::kWalk;
  ImGui::SameLine();
  if (ModeButton("Watch", mode == overlay::InputMode::kWatch,
                 "The menu stays on screen but takes no input. The menu key closes it; "
                 "opening it again returns to the last interactive mode."))
    mode = overlay::InputMode::kWatch;
  ImGui::SameLine();
  const std::string key = hotkey::Format(overlay::Hotkey());
  ImGui::TextColored(kTextDim, mode == overlay::InputMode::kWatch
                                   ? "   %s closes; reopening makes it interactive"
                                   : "   %s closes",
                     key.c_str());
  ConfigBar();
  ImGui::Separator();
}

void BoneCell(const actors::Actor& actor) {
  int found = 0;
  for (const actors::Bone& bone : actor.bones) found += bone.node != 0;
  ImGui::TextColored(found == int(actors::kBoneCount) ? kGood : (found ? kText : kTextDim),
                     "%d/%zu", found, actors::kBoneCount);
}

// The simulated actor's meshes: how many ellipsoids reach each this frame, and through which
// skin bone each region's bone resolves (DESIGN.md §5).
void DeformationDetails(uint32_t refId) {
  for (const world::ActorState& actor : world::Actors()) {
    if (actor.refId != refId) continue;
    ImGui::SeparatorText("Deformation");
    if (!ImGui::BeginTable("deformation", 3,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                               ImGuiTableFlags_SizingStretchProp))
      return;
    ImGui::TableSetupColumn("Mesh", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Active", ImGuiTableColumnFlags_WidthStretch, 0.7f);
    ImGui::TableSetupColumn("Regions -> skin bone", ImGuiTableColumnFlags_WidthStretch, 4.0f);
    ImGui::TableHeadersRow();
    for (const world::MeshState& mesh : actor.meshes) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(mesh.name.empty() ? "(no name)" : mesh.name.c_str());
      ImGui::TableNextColumn();
      ImGui::TextColored(mesh.active ? kAccent : kTextDim, "%d", mesh.active);
      ImGui::TableNextColumn();
      if (mesh.bindings.empty()) ImGui::TextColored(kTextDim, "none reach it");
      bool first = true;
      for (const world::MeshBinding& binding : mesh.bindings) {
        const world::RegionState& region = actor.regions[size_t(binding.region)];
        const world::RegionDef* def = world::FindDef(region.group, region.region);
        if (!def) continue;
        if (!first) ImGui::SameLine();
        first = false;
        const std::string anchor = scene::Name(binding.anchor);
        ImGui::TextColored(kTextDim, "%s%s%s", def->name.c_str(),
                           anchor == def->bone ? "" : " -> ", anchor == def->bone ? "" : anchor.c_str());
      }
    }
    ImGui::EndTable();
    return;
  }
}

void ActorDetails(const actors::Actor& actor) {
  ImGui::SeparatorText(actor.name.empty() ? "(no name)" : actor.name.c_str());
  ImGui::TextColored(kTextDim, "Reference %08X, base %08X, skeleton %s", actor.refId,
                     actor.baseId,
                     actor.skeleton.empty() ? "default (characters\\_male)" : actor.skeleton.c_str());
  if (ImGui::BeginTable("bones", 3,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                            ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Bone");
    ImGui::TableSetupColumn("Parent");
    ImGui::TableSetupColumn("Local position");
    ImGui::TableHeadersRow();
    for (size_t i = 0; i < actors::kBoneCount; ++i) {
      const actors::Bone& bone = actor.bones[i];
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextColored(bone.node ? kText : kTextDim, "%s", actors::kBones[i]);
      ImGui::TableNextColumn();
      if (bone.node)
        ImGui::TextUnformatted(bone.parent.c_str());
      else
        ImGui::TextColored(kBad, "missing");
      ImGui::TableNextColumn();
      if (bone.node)
        ImGui::Text("%6.2f %6.2f %6.2f", bone.local.x, bone.local.y, bone.local.z);
    }
    ImGui::EndTable();
  }
  DeformationDetails(actor.refId);
  ImGui::Spacing();
  ImGui::TextColored(kTextDim, "Skinned meshes and the listed bones they are weighted to");
  for (const actors::Mesh& mesh : actor.meshes) {
    ImGui::BulletText("%s", mesh.name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(kTextDim, "%u bones", mesh.skinBones);
    for (size_t i = 0; i < actors::kBoneCount; ++i)
      if (mesh.weightedMask & (1u << i)) {
        ImGui::SameLine();
        ImGui::TextColored(kAccent, "[%s]", actors::kBones[i]);
      }
  }
}

void ActorsTab() {
  if (++g_snapshotAge >= kSnapshotFrames) {
    g_snapshot = actors::Take();
    g_snapshotAge = 0;
    // keep the selection while that actor is listed, else select the player
    bool listed = false;
    for (const actors::Actor& actor : g_snapshot.actors) listed |= actor.refId == g_selected;
    if (!listed && !g_snapshot.actors.empty()) g_selected = g_snapshot.actors.front().refId;
  }
  ImGui::TextColored(kTextDim, "%zu actors in the high process%s", g_snapshot.actors.size(),
                     g_snapshot.thirdPerson ? "" : " (player in first person)");
  const float listHeight = ImGui::GetTextLineHeightWithSpacing() * 9.0f;
  if (ImGui::BeginTable("actors", 5,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                            ImGuiTableFlags_BordersOuter | ImGuiTableFlags_SizingStretchProp,
                        ImVec2(0, listHeight))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("Distance", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("Bones", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Meshes", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableHeadersRow();
    for (const actors::Actor& actor : g_snapshot.actors) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      char label[160];
      std::snprintf(label, sizeof label, "%s%s##%08X", actor.player ? "> " : "",
                    actor.name.empty() ? "(no name)" : actor.name.c_str(), actor.refId);
      if (ImGui::Selectable(label, g_selected == actor.refId,
                            ImGuiSelectableFlags_SpanAllColumns))
        g_selected = actor.refId;
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(actor.npc ? (actor.female ? "female" : "male") : "creature");
      ImGui::TableNextColumn();
      ImGui::Text("%.0f", actor.distance);
      ImGui::TableNextColumn();
      BoneCell(actor);
      ImGui::TableNextColumn();
      ImGui::Text("%zu", actor.meshes.size());
    }
    ImGui::EndTable();
  }
  for (const actors::Actor& actor : g_snapshot.actors)
    if (actor.refId == g_selected) ActorDetails(actor);
}

// The menu's hotkey and its rebinding (DESIGN.md §7).
void HotkeyRow() {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Menu key");
  ImGui::SameLine(ImGui::GetFontSize() * 12.0f);
  if (overlay::CapturingHotkey()) {
    ImGui::TextColored(kAccent, "Press a key (with Ctrl, Shift or Alt if you like); Esc cancels");
    const std::string& refused = overlay::HotkeyCaptureMessage();
    if (!refused.empty()) ImGui::TextColored(kBad, "%s", refused.c_str());
    return;
  }
  const std::string current = hotkey::Format(overlay::Hotkey());
  ImGui::Text("%s", current.c_str());
  ImGui::SameLine();
  if (ImGui::SmallButton("Change")) overlay::StartHotkeyCapture();
  ImGui::SameLine();
  ImGui::BeginDisabled(overlay::Hotkey() == hotkey::Default());
  if (ImGui::SmallButton("Default##hotkey")) overlay::SetHotkey(hotkey::Default());
  ImGui::EndDisabled();
}

void StatusTab(const Status& status) {
  auto line = [](const char* what, bool ok, const char* good, const char* bad) {
    ImGui::TextColored(kTextDim, "%s", what);
    ImGui::SameLine(ImGui::GetFontSize() * 12.0f);
    ImGui::TextColored(ok ? kGood : kBad, "%s", ok ? good : bad);
  };
  line("D3D9 device", status.deviceHooked, "hooked", "not hooked (no shader patching)");
  line("Input filter", status.inputFilter, "installed",
       "unavailable (the game keeps its input)");
  ImGui::TextColored(kTextDim, "Display");
  ImGui::SameLine(ImGui::GetFontSize() * 12.0f);
  ImGui::Text("%ux%u, %.2f ms per frame", status.displayWidth, status.displayHeight,
              status.frameMs);
  ImGui::SeparatorText("Menu");
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
  // applied on release: the style is rebuilt for a new scale, not while dragging
  ImGui::SliderFloat("UI scale", &g_pendingScale, kMinUserScale, kMaxUserScale, "%.2f");
  if (ImGui::IsItemDeactivatedAfterEdit()) g_userScale = g_pendingScale;
  ImGui::SameLine();
  if (ImGui::SmallButton("Reset")) g_pendingScale = g_userScale = 1.0f;
  HotkeyRow();
  ImGui::SeparatorText("Deformation");
  deform::Settings& settings = deform::ActiveSettings();
  ImGui::Checkbox("Deform meshes", &settings.upload);
  ImGui::SetItemTooltip("Off: every mesh is drawn rigid (the patched shaders get zeros).");
  ImGui::SameLine();
  ImGui::Checkbox("Original shaders", &settings.originals);
  ImGui::SetItemTooltip("Draw with the game's unpatched shaders, to compare.");
  const deform::Stats& stats = deform::LastStats();
  const world::Stats& simulation = world::LastStats();
  const int patched = stats.outcomes[int(patch::Outcome::kPatched)];
  int skipped = 0;
  for (patch::Outcome outcome : {patch::Outcome::kNoPosition, patch::Outcome::kRelativeInput,
                                 patch::Outcome::kTemps, patch::Outcome::kSlots,
                                 patch::Outcome::kConstants, patch::Outcome::kIntegers})
    skipped += stats.outcomes[int(outcome)];
  line("Shader patch", deform::PatchingEnabled() && patched > 0 && !stats.refused, "on", "off");
  ImGui::SameLine();
  ImGui::TextColored(kTextDim, "%d skinned shaders patched (up to %d ellipsoids per draw), %d skipped, %d refused",
                     patched, stats.highestCap, skipped, stats.refused);
  ImGui::TextColored(kTextDim, "Surface frame");
  ImGui::SameLine(ImGui::GetFontSize() * 12.0f);
  ImGui::Text("%d with tangents carried, %d orthogonalized, %d normal only, %d position only",
              stats.frames[3], stats.frames[2], stats.frames[1], stats.frames[0]);
  ImGui::TextColored(kTextDim, "Last frame");
  ImGui::SameLine(ImGui::GetFontSize() * 12.0f);
  ImGui::Text("%u patched draws, %u deformed, %u uploads, %u ellipsoids culled", stats.patchedDraws,
              stats.recordDraws, stats.uploads, stats.culled);
  ImGui::TextColored(kTextDim, "Simulation");
  ImGui::SameLine(ImGui::GetFontSize() * 12.0f);
  ImGui::Text("%d actors, %d regions, %d of %d meshes deformed, %.0f us", simulation.actors,
              simulation.regions, simulation.records, simulation.meshes, simulation.cpuMicroseconds);
  HelpMarker("DESIGN.md in the repository has the plan and the milestones.");
}

}  // namespace

void ApplyTheme(float scale) {
  ImGuiStyle& style = ImGui::GetStyle();
  ImGui::StyleColorsDark(&style);
  style.WindowRounding = 8.0f;
  style.ChildRounding = 6.0f;
  style.FrameRounding = 5.0f;
  style.PopupRounding = 6.0f;
  style.GrabRounding = 4.0f;
  style.TabRounding = 5.0f;
  style.ScrollbarRounding = 6.0f;
  style.WindowBorderSize = 1.0f;
  style.FrameBorderSize = 0.0f;
  style.WindowPadding = ImVec2(14, 12);
  style.FramePadding = ImVec2(9, 5);
  style.ItemSpacing = ImVec2(9, 7);
  style.WindowTitleAlign = ImVec2(0.02f, 0.5f);

  ImVec4* c = style.Colors;
  const ImVec4 panel{0.09f, 0.09f, 0.10f, 0.94f};
  const ImVec4 frame{0.17f, 0.17f, 0.18f, 1.00f};
  c[ImGuiCol_Text] = kText;
  c[ImGuiCol_TextDisabled] = kTextDim;
  c[ImGuiCol_WindowBg] = panel;
  c[ImGuiCol_PopupBg] = Mix(panel, ImVec4(0, 0, 0, 1), 0.2f);
  c[ImGuiCol_Border] = ImVec4(1, 1, 1, 0.08f);
  c[ImGuiCol_TitleBg] = panel;
  c[ImGuiCol_TitleBgActive] = Mix(panel, kAccent, 0.18f);
  c[ImGuiCol_TitleBgCollapsed] = panel;
  c[ImGuiCol_FrameBg] = frame;
  c[ImGuiCol_FrameBgHovered] = Mix(frame, kAccent, 0.15f);
  c[ImGuiCol_FrameBgActive] = Mix(frame, kAccent, 0.25f);
  c[ImGuiCol_Button] = frame;
  c[ImGuiCol_ButtonHovered] = Mix(frame, kAccent, 0.30f);
  c[ImGuiCol_ButtonActive] = kAccentDim;
  c[ImGuiCol_Header] = Mix(frame, kAccent, 0.20f);
  c[ImGuiCol_HeaderHovered] = Mix(frame, kAccent, 0.32f);
  c[ImGuiCol_HeaderActive] = kAccentDim;
  c[ImGuiCol_Tab] = frame;
  c[ImGuiCol_TabHovered] = Mix(frame, kAccent, 0.35f);
  c[ImGuiCol_TabSelected] = Mix(frame, kAccent, 0.45f);
  c[ImGuiCol_TabSelectedOverline] = kAccent;
  c[ImGuiCol_CheckMark] = kAccent;
  c[ImGuiCol_SliderGrab] = kAccentDim;
  c[ImGuiCol_SliderGrabActive] = kAccent;
  c[ImGuiCol_Separator] = ImVec4(1, 1, 1, 0.10f);
  c[ImGuiCol_TableHeaderBg] = frame;
  c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.025f);
  c[ImGuiCol_NavCursor] = kAccent;
  style.ScaleAllSizes(scale);
}

bool Draw(overlay::InputMode& mode, const Status& status) {
  DrawDebugView();
  const ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.02f, io.DisplaySize.y * 0.08f),
                          ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(
      ImVec2(io.DisplaySize.x * kWindowWidthShare, io.DisplaySize.y * kWindowHeightShare),
      ImGuiCond_FirstUseEver);
  bool open = true;
  ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
  if (mode == overlay::InputMode::kWatch) flags |= ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("FNV Physics", &open, flags)) {
    Header(mode);
    if (ImGui::BeginTabBar("tabs")) {
      if (ImGui::BeginTabItem("Physics")) {
        PhysicsTab();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Actors")) {
        ActorsTab();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Status")) {
        StatusTab(status);
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
  }
  ImGui::End();
  return open;
}

float UserScale() { return g_userScale; }

void SetUserScale(float scale) {
  g_userScale = g_pendingScale = std::clamp(scale, kMinUserScale, kMaxUserScale);
}

void Forget() {
  g_snapshot = {};
  g_snapshotAge = kSnapshotFrames;
}

}  // namespace phys::ui
