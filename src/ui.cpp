#include "src/ui.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "src/actors.h"
#include "src/deform.h"
#include "src/hotkey.h"
#include "src/icons.h"
#include "src/patch.h"
#include "src/scene.h"
#include "src/store.h"
#include "src/ui_widgets.h"
#include "src/world.h"

namespace phys::ui {
namespace {

constexpr int kSnapshotFrames = 30;  // the actor list refreshes twice a second at 60 fps
// The window's first size, in em, capped to a share of the display.
constexpr float kWindowWidthEm = 62.0f, kWindowHeightEm = 46.0f;
constexpr float kMaxWidthShare = 0.92f, kMaxHeightShare = 0.88f;
constexpr float kWindowXShare = 0.02f, kWindowYShare = 0.06f;
constexpr float kSidebarEm = 11.5f;
constexpr float kPageFadeSeconds = 0.18f;  // a new page fades and slides in
constexpr float kPageSlideEm = 0.8f;
constexpr float kActorListRows = 9.0f;
constexpr float kInfoColumnEm = 10.0f;     // label column of the info lines
constexpr float kRowWidgetEm = 9.5f;       // where row widgets start (ui_widgets.cpp kRowLabelEm)
constexpr float kHeaderGapEm = 1.5f;       // between the mode control and Save

enum class Page { kBody, kWeapons, kActors, kDebug, kSettings };
struct PageInfo {
  Page page;
  const char* name;  // also the self-test's page name (case-insensitive)
  const char* icon;
};
constexpr PageInfo kPages[] = {
    {Page::kBody, "Body", icon::kBody},           {Page::kWeapons, "Weapons", icon::kWeapon},
    {Page::kActors, "Actors", icon::kActors},     {Page::kDebug, "Debug", icon::kDebug},
    {Page::kSettings, "Settings", icon::kSettings},
};

Page g_page = Page::kBody;
double g_pageChanged = -1.0;

actors::Snapshot g_snapshot;
int g_snapshotAge = kSnapshotFrames;
uint32_t g_selected = 0;  // refId of the selected actor
constexpr float kMinUserScale = 0.6f, kMaxUserScale = 2.0f;
float g_userScale = 1.0f;     // saved in the config file
float g_pendingScale = 1.0f;  // the slider while dragging (applied on release)
constexpr int kDirtyCheckFrames = 15;  // the unsaved marker serializes everything: not every frame
int g_dirtyAge = kDirtyCheckFrames;
bool g_dirty = false;

void RefreshDirty(bool now = false) {
  if (now) g_dirtyAge = kDirtyCheckFrames;
  if (++g_dirtyAge >= kDirtyCheckFrames) {
    g_dirty = store::Dirty();
    g_dirtyAge = 0;
  }
}

// A dim label and a value on one line.
void InfoLine(const char* label, const char* format, ...) IM_FMTARGS(2);
void InfoLine(const char* label, const char* format, ...) {
  ImGui::TextColored(kTextDim, "%s", label);
  ImGui::SameLine(ImGui::GetFontSize() * kInfoColumnEm);
  va_list args;
  va_start(args, format);
  ImGui::TextV(format, args);
  va_end(args);
}

// `text` cut from the left ("...rest") to fit `width` pixels: a path's end says the most.
std::string FitLeft(const std::string& text, float width) {
  if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
  static constexpr char kEllipsis[] = "...";
  for (size_t start = 1; start < text.size(); ++start) {
    const std::string cut = kEllipsis + text.substr(start);
    if (ImGui::CalcTextSize(cut.c_str()).x <= width) return cut;
  }
  return kEllipsis;
}

// --- Header ------------------------------------------------------------------------------------

void Header(overlay::InputMode& mode, bool& open) {
  // close, at the right end of the title line (drawn first: the title ends its line)
  const ImVec2 top = ImGui::GetCursorPos();
  const float closeWidth = IconsLoaded() ? ImGui::GetFrameHeight()
                                         : ImGui::CalcTextSize("Close").x + ImGui::GetStyle().FramePadding.x * 2;
  // right edge of the content region (a scrollbar narrows it), centred on the heading's line,
  // which is taller than a button's frame
  const float right = top.x + ImGui::GetContentRegionAvail().x;
  const float centred = top.y + (HeadingLineHeight() - ImGui::GetFrameHeight()) * 0.5f;
  ImGui::SetCursorPos(ImVec2(right - closeWidth, centred));
  if (IconButton(icon::kClose, "Close", "Close the menu (the menu key opens it again).", true)) open = false;
  ImGui::SetCursorPos(top);
  Heading(icon::kApp, "FNV Physics");

  static constexpr const char* kModes[] = {"Menu", "Walk", "Watch"};
  static constexpr const char* kModeIcons[] = {icon::kModeMenu, icon::kModeWalk, icon::kModeWatch};
  static constexpr const char* kModeTips[] = {
      "Keyboard and mouse go to this menu.",
      "The mouse goes to this menu, the keyboard to the game: walk around while tuning.",
      ("The menu stays on screen but takes no input. The menu key closes it; opening it again "
       "returns to the last interactive mode.")};
  int current = int(mode);
  if (Segmented("mode", &current, 3, kModes, kModeIcons, kModeTips)) mode = overlay::InputMode(current);

  ImGui::SameLine(0, ImGui::GetFontSize() * kHeaderGapEm);
  RefreshDirty();
  ImGui::PushStyleColor(ImGuiCol_Button, g_dirty ? kAccentDim : kFrame);
  if (ImGui::Button(Label(icon::kSave, "Save").c_str())) {
    store::Save();
    RefreshDirty(true);
  }
  ImGui::PopStyleColor();
  HelpTooltip(("Writes " + store::Path()).c_str());
  ImGui::SameLine();
  if (ImGui::Button(Label(icon::kRevert, "Revert").c_str())) {
    store::Revert();
    g_pendingScale = g_userScale;
    RefreshDirty(true);
  }
  HelpTooltip(store::FileExists() ? "Back to the saved file." : "No file yet: back to the built-in defaults.");
  ImGui::SameLine(0, ImGui::GetFontSize());
  if (!store::LastError().empty())
    StatusDot(kBad, store::LastError().c_str());
  else if (g_dirty)
    StatusDot(kAccent, "unsaved changes");
  else if (store::FileExists())
    StatusDot(kGood, "saved");
  else
    StatusDot(kTextDim, "defaults (no file yet)");
}

// --- Actors page ----------------------------------------------------------------------------------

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
    Section("Deformation");
    InfoLine("Profile", "%s", world::Profiles()[size_t(actor.profile)].name.c_str());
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
        const world::RegionDef* def = world::FindDef(actor, region);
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
  Section("Deformation");
  Hint("Not simulated: no profile for this skeleton, or beyond the distance and actor limits "
       "(Settings). Body > New profile for... makes one.");
}

void ActorDetails(const actors::Actor& actor) {
  Section(actor.name.empty() ? "(no name)" : actor.name.c_str());
  InfoLine("Reference", "%08X, base %08X", actor.refId, actor.baseId);
  InfoLine("Skeleton", "%s", actor.skeleton.empty() ? "default (characters\\_male)" : actor.skeleton.c_str());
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
        ImGui::TextColored(kTextDim, "missing");
      ImGui::TableNextColumn();
      if (bone.node) ImGui::Text("%6.2f %6.2f %6.2f", bone.local.x, bone.local.y, bone.local.z);
    }
    ImGui::EndTable();
  }
  DeformationDetails(actor.refId);
  Section("Skinned meshes");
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

void ActorsPage() {
  Heading(icon::kActors, "Actors");
  if (++g_snapshotAge >= kSnapshotFrames) {
    g_snapshot = actors::Take();
    g_snapshotAge = 0;
    // keep the selection while that actor is listed, else select the player
    bool listed = false;
    for (const actors::Actor& actor : g_snapshot.actors) listed |= actor.refId == g_selected;
    if (!listed && !g_snapshot.actors.empty()) g_selected = g_snapshot.actors.front().refId;
  }
  Hint(g_snapshot.thirdPerson ? "Loaded actors, closest first. Select one for its skeleton and meshes."
                              : "Loaded actors, closest first (the player is in first person, so "
                                "the player's body is not simulated).");
  const float listHeight = ImGui::GetTextLineHeightWithSpacing() * kActorListRows;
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
      if (ImGui::Selectable(label, g_selected == actor.refId, ImGuiSelectableFlags_SpanAllColumns))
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

// --- Debug page -----------------------------------------------------------------------------------

void DebugPage(const Status& status) {
  Heading(icon::kDebug, "Debug");
  DebugPhysics();

  Section("Deformation");
  deform::Settings& settings = deform::ActiveSettings();
  ToggleRow("Deform meshes", &settings.upload, "Off: every mesh is drawn rigid (the patched shaders get zeros).");
  ToggleRow("Original shaders", &settings.originals, "Draw with the game's unpatched shaders, to compare.");
  const deform::Stats& stats = deform::LastStats();
  const int patched = stats.outcomes[int(patch::Outcome::kPatched)];
  int skipped = 0;
  for (patch::Outcome outcome : {patch::Outcome::kNoPosition, patch::Outcome::kRelativeInput,
                                 patch::Outcome::kTemps, patch::Outcome::kSlots,
                                 patch::Outcome::kConstants, patch::Outcome::kIntegers})
    skipped += stats.outcomes[int(outcome)];
  InfoLine("Shaders", "%d skinned patched (up to %d ellipsoids per draw), %d skipped, %d refused",
           patched, stats.highestCap, skipped, stats.refused);
  using patch::Frame;
  InfoLine("Surface frame", "%d tangents carried, %d orthogonalized, %d normal only, %d position only",
           stats.frames[int(Frame::kTangentFrame)], stats.frames[int(Frame::kOrthogonalTangents)],
           stats.frames[int(Frame::kNormal)], stats.frames[int(Frame::kPosition)]);
  InfoLine("Last frame", "%u patched draws, %u deformed, %u uploads, %u ellipsoids culled",
           stats.patchedDraws, stats.recordDraws, stats.uploads, stats.culled);
  const world::Stats& simulation = world::LastStats();
  InfoLine("Simulation", "%d actors, %d regions, %d of %d meshes deformed, %.0f us", simulation.actors,
           simulation.regions, simulation.records, simulation.meshes, simulation.cpuMicroseconds);
  InfoLine("Display", "%ux%u, %.2f ms per frame", status.displayWidth, status.displayHeight, status.frameMs);
}

// --- Settings page --------------------------------------------------------------------------------

// The menu's hotkey and its rebinding (DESIGN.md §7).
void HotkeyRow() {
  RowLabel("Menu key", "One key, optionally with Ctrl, Shift or Alt. Esc, Tab and ~ belong to the game.");
  if (overlay::CapturingHotkey()) {
    ImGui::TextColored(kAccent, "Press a key (with Ctrl, Shift or Alt if you like); Esc cancels");
    const std::string& refused = overlay::HotkeyCaptureMessage();
    if (!refused.empty()) {
      ImGui::SetCursorPosX(ImGui::GetFontSize() * kRowWidgetEm);
      ImGui::TextColored(kBad, "%s", refused.c_str());
    }
    return;
  }
  const std::string current = hotkey::Format(overlay::Hotkey());
  ImGui::PushStyleColor(ImGuiCol_Button, kCard);
  ImGui::Button(Label(icon::kKeyboard, current.c_str()).c_str());
  ImGui::PopStyleColor();
  ImGui::SameLine();
  if (ImGui::Button("Change")) overlay::StartHotkeyCapture();
  ImGui::SameLine();
  ImGui::BeginDisabled(overlay::Hotkey() == hotkey::Default());
  if (ImGui::Button("Default##hotkey")) overlay::SetHotkey(hotkey::Default());
  ImGui::EndDisabled();
}

void SettingsPage(const Status& status) {
  Heading(icon::kSettings, "Settings");

  Section("Simulation");
  world::Settings& settings = world::ActiveSettings();
  ToggleRow("Physics on", &settings.enabled, "Off: nothing is simulated or deformed.");
  SliderIntRow("Max actors", &settings.maxActors, 0, 64, "The closest actors are simulated, up to this many.");
  SliderRow("Distance", &settings.maxDistance, 256, 16384, "%.0f units",
            "Actors farther than this from the player are left alone (about 70 units per metre).");
  SliderRow("Time scale", &settings.timeScale, 0.0f, 2.0f, "%.2f",
            "Slows the simulation down (below 1) or speeds it up; 0 freezes it.");

  Section("Menu");
  HotkeyRow();
  RowLabel("UI scale", "Applied when you let go of the slider.");
  ImGui::SliderFloat("##scale", &g_pendingScale, kMinUserScale, kMaxUserScale, "%.2f");
  if (ImGui::IsItemDeactivatedAfterEdit()) g_userScale = g_pendingScale;
  RowLabel("Opens in", "The input mode the menu key opens the menu in.");
  static constexpr const char* kModes[] = {"Menu", "Walk"};
  static constexpr const char* kModeIcons[] = {icon::kModeMenu, icon::kModeWalk};
  int reopen = overlay::ReopenMode() == overlay::InputMode::kMenu ? 0 : 1;
  if (Segmented("reopen", &reopen, 2, kModes, kModeIcons))
    overlay::SetReopenMode(reopen == 0 ? overlay::InputMode::kMenu : overlay::InputMode::kWalk);

  Section("System");
  StatusDot(status.deviceHooked ? kGood : kBad,
            status.deviceHooked ? "Direct3D device hooked" : "Direct3D device not hooked: no deformation");
  StatusDot(status.inputFilter ? kGood : kBad,
            status.inputFilter ? "Input filter installed" : "Input filter unavailable: the game keeps its input");
  StatusDot(IconsLoaded() ? kGood : kTextDim,
            IconsLoaded() ? "Built-in fonts and icons" : "System font (the built-in fonts did not load)");
  InfoLine("Config file", "%s", FitLeft(store::Path(), ImGui::GetContentRegionAvail().x -
                                                         ImGui::GetFontSize() * kInfoColumnEm).c_str());
  HelpTooltip(store::Path().c_str());

  Section("Defaults");
  Hint("Replaces every setting and profile with the built-in ones (creature profiles are "
       "removed). Nothing is written until you press Save.");
  if (ConfirmButton(icon::kDefaults, "Reset to defaults", "The built-in defaults, not saved yet.")) {
    store::ResetToDefaults();
    g_pendingScale = g_userScale;
    RefreshDirty(true);
  }
}

// --- Window ---------------------------------------------------------------------------------------

void Sidebar() {
  for (const PageInfo& info : kPages)
    if (NavItem(info.icon, info.name, g_page == info.page) && g_page != info.page) {
      g_page = info.page;
      g_pageChanged = ImGui::GetTime();
    }
  // the hotkey reminder at the bottom, in line with the entries
  const ImGuiStyle& style = ImGui::GetStyle();
  ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(),
                                ImGui::GetWindowHeight() - style.WindowPadding.y - ImGui::GetFrameHeight()));
  const std::string note = hotkey::Format(overlay::Hotkey()) + " closes";
  SidebarNote(icon::kKeyboard, note.c_str());
}

void PageContent(const Status& status) {
  // fade and slide in after a page change
  const float t = g_pageChanged < 0 ? 1.0f
                                    : std::clamp(float(ImGui::GetTime() - g_pageChanged) / kPageFadeSeconds, 0.0f, 1.0f);
  const float eased = 1.0f - (1.0f - t) * (1.0f - t);
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * eased);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (1.0f - eased) * ImGui::GetFontSize() * kPageSlideEm);
  ImGui::BeginGroup();
  switch (g_page) {
    case Page::kBody: BodyPage(); break;
    case Page::kWeapons: WeaponsPage(); break;
    case Page::kActors: ActorsPage(); break;
    case Page::kDebug: DebugPage(status); break;
    case Page::kSettings: SettingsPage(status); break;
  }
  ImGui::EndGroup();
  ImGui::PopStyleVar();
}

}  // namespace

void ApplyTheme(float scale) {
  ImGuiStyle& style = ImGui::GetStyle();
  ImGui::StyleColorsDark(&style);
  style.WindowRounding = 10.0f;
  style.ChildRounding = 8.0f;
  style.FrameRounding = 6.0f;
  style.PopupRounding = 8.0f;
  style.GrabRounding = 5.0f;
  style.TabRounding = 6.0f;
  style.ScrollbarRounding = 8.0f;
  style.WindowBorderSize = 1.0f;
  style.ChildBorderSize = 0.0f;
  style.FrameBorderSize = 0.0f;
  style.PopupBorderSize = 1.0f;
  style.WindowPadding = ImVec2(16, 14);
  style.FramePadding = ImVec2(10, 6);
  style.ItemSpacing = ImVec2(10, 8);
  style.ItemInnerSpacing = ImVec2(8, 6);
  style.ScrollbarSize = 12.0f;
  style.GrabMinSize = 12.0f;
  style.SeparatorTextBorderSize = 1.0f;
  style.SeparatorTextPadding = ImVec2(0, 4);

  ImVec4* c = style.Colors;
  c[ImGuiCol_Text] = kText;
  c[ImGuiCol_TextDisabled] = kTextDim;
  c[ImGuiCol_WindowBg] = kPanel;
  c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_PopupBg] = Mix(kPanel, ImVec4(0, 0, 0, 1), 0.2f);
  c[ImGuiCol_Border] = ImVec4(1, 1, 1, 0.07f);
  c[ImGuiCol_FrameBg] = kFrame;
  c[ImGuiCol_FrameBgHovered] = Mix(kFrame, kAccent, 0.15f);
  c[ImGuiCol_FrameBgActive] = Mix(kFrame, kAccent, 0.25f);
  c[ImGuiCol_Button] = kFrame;
  c[ImGuiCol_ButtonHovered] = Mix(kFrame, kAccent, 0.30f);
  c[ImGuiCol_ButtonActive] = kAccentDim;
  c[ImGuiCol_Header] = Mix(kFrame, kAccent, 0.22f);
  c[ImGuiCol_HeaderHovered] = Mix(kFrame, kAccent, 0.32f);
  c[ImGuiCol_HeaderActive] = kAccentDim;
  c[ImGuiCol_CheckMark] = kAccent;
  // the slider's value is drawn over the grab: a dim grab keeps it readable
  c[ImGuiCol_SliderGrab] = kAccentDim;
  c[ImGuiCol_SliderGrabActive] = Mix(kAccentDim, kAccent, 0.45f);
  c[ImGuiCol_Separator] = ImVec4(1, 1, 1, 0.09f);
  c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.12f);
  c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.2f);
  c[ImGuiCol_ScrollbarGrabActive] = kAccentDim;
  c[ImGuiCol_TableHeaderBg] = kFrame;
  c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.025f);
  c[ImGuiCol_NavCursor] = kAccent;
  c[ImGuiCol_TextSelectedBg] = Mix(kFrame, kAccent, 0.45f);
  style.ScaleAllSizes(scale);
}

bool Draw(overlay::InputMode& mode, const Status& status) {
  DrawDebugView();
  const ImGuiIO& io = ImGui::GetIO();
  const float em = ImGui::GetFontSize();
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * kWindowXShare, io.DisplaySize.y * kWindowYShare),
                          ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(std::min(em * kWindowWidthEm, io.DisplaySize.x * kMaxWidthShare),
                                  std::min(em * kWindowHeightEm, io.DisplaySize.y * kMaxHeightShare)),
                           ImGuiCond_FirstUseEver);
  bool open = true;
  ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  if (mode == overlay::InputMode::kWatch) flags |= ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("FNV Physics", nullptr, flags)) {
    Header(mode, open);
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kSidebar);
    ImGui::BeginChild("sidebar", ImVec2(em * kSidebarEm, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    Sidebar();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::BeginChild("page", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    PageContent(status);
    ImGui::EndChild();
  }
  ImGui::End();
  return open;
}

float UserScale() { return g_userScale; }

void SetUserScale(float scale) {
  g_userScale = g_pendingScale = std::clamp(scale, kMinUserScale, kMaxUserScale);
}

bool SetPage(const char* name) {
  for (const PageInfo& info : kPages)
    if (_stricmp(info.name, name) == 0) {
      g_page = info.page;
      g_pageChanged = -1.0;  // no fade: screenshots show the page at once
      return true;
    }
  return false;
}

void Forget() {
  g_snapshot = {};
  g_snapshotAge = kSnapshotFrames;
}

}  // namespace phys::ui
