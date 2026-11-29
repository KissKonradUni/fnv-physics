// See selftest.h. Menu and loading checks follow the owner's renderer control plugin
// (plugin/control/channel.cpp, GPLv3).
#include "src/selftest.h"

#include <windows.h>

#include <imgui.h>

#include <cstdio>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "src/census.h"
#include "src/deform.h"
#include "src/engine.h"
#include "src/hotkey.h"
#include "src/iat.h"
#include "src/log.h"
#include "src/nvse_api.h"
#include "src/overlay.h"
#include "src/paths.h"
#include "src/profile_edit.h"
#include "src/report.h"
#include "src/scene.h"
#include "src/screenshot.h"
#include "src/store.h"
#include "src/ui.h"
#include "src/world.h"

namespace phys::selftest {
namespace {

// The main menu needs a moment after it first shows before the console accepts commands
// (renderer control plugin, measured: 60 ticks).
constexpr uint32_t kMenuSettleTicks = 60;
constexpr uint32_t kDefaultCalmFrames = 60;
constexpr ULONGLONG kDismissQuietMs = 3000;  // no message box for this long: drained
constexpr ULONGLONG kDismissIntervalMs = 200;
constexpr uint32_t kDismissLimit = 32;
constexpr ULONGLONG kDefaultDeadlineMs = 120'000;
constexpr ULONGLONG kLoadDeadlineMs = 300'000;  // a save load on a cold cache
constexpr int kTestMaxActors = 64;  // `reach`: the menu slider's top
// DirectInput scan codes (dinput.h DIK_*) the `filterkey` verb sends.
constexpr uint32_t kScanLeftCtrl = 0x1D, kScanLeftShift = 0x2A, kScanLeftAlt = 0x38;

const NVSEConsoleInterface* g_console = nullptr;
std::string g_out;
std::vector<std::string> g_lines;
size_t g_next = 0;
bool g_active = false, g_finished = false;

enum class Pending { None, WaitMenu, Dismiss, WaitLoad, WaitMs, Shot, Census, CheckWeapon, FrameTime };
Pending g_pending = Pending::None;
std::string g_current;  // the command being run, for messages
ULONGLONG g_deadline = 0, g_until = 0;
uint32_t g_target = 0, g_menuTicks = 0, g_calmFrames = 0, g_dismissed = 0;
ULONGLONG g_quietSince = 0, g_lastDismiss = 0;
bool g_shotDone = false, g_shotOk = false;
std::vector<double> g_frameMs;  // present-to-present times of the `frametime` window
LARGE_INTEGER g_lastPresent{};
std::string g_shotPath, g_shotDetail;

void Finish(const std::string& result) {
  g_finished = true;
  g_pending = Pending::None;
  WriteFileAtomic(g_out + "\\result", result + "\n");
  PHYS_LOG("selftest: %s", result.c_str());
  g_console->RunScriptLine("qqq", nullptr);
}

void Fail(const std::string& why) {
  Finish("fail: line " + std::to_string(g_next) + " (" + g_current + "): " + why);
}

void Done(const std::string& detail = {}) {
  PHYS_LOG("selftest: ok %s", detail.c_str());
  g_pending = Pending::None;
}

std::string Trim(std::string text) {
  while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t'))
    text.pop_back();
  size_t start = 0;
  while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) ++start;
  return text.substr(start);
}

bool Console(const std::string& line) {
  if (line.find(';') != std::string::npos) {
    Fail("';' would start a comment in a console script line");
    return false;
  }
  // The result is the game's Script::Run result and does not track success (true on a failed
  // compile, false on working commands): logged, never trusted. Checks look at effects.
  if (!g_console->RunScriptLine(line.c_str(), nullptr))
    PHYS_LOG("selftest: (console reported false for \"%s\")", line.c_str());
  return true;
}

void StartCommand(const std::string& line) {
  g_current = line;
  PHYS_LOG("selftest: > %s", line.c_str());
  const size_t space = line.find(' ');
  const std::string verb = line.substr(0, space);
  const std::string arg = space == std::string::npos ? "" : Trim(line.substr(space + 1));
  const ULONGLONG now = GetTickCount64();
  g_deadline = now + kDefaultDeadlineMs;

  if (verb == "waitmenu") {
    g_menuTicks = 0;
    g_pending = Pending::WaitMenu;
  } else if (verb == "dismiss") {
    g_dismissed = 0;
    g_quietSince = now;
    g_lastDismiss = 0;
    g_pending = Pending::Dismiss;
  } else if (verb == "load") {
    if (arg.empty()) return Fail("load needs a save name");
    if (arg.find(';') != std::string::npos) return Fail("';' in a save name");
    // the outcome is checked by waitload (see Console about the result)
    if (Console("load " + arg)) Done();
  } else if (verb == "waitload") {
    g_target = arg.empty() ? kDefaultCalmFrames : uint32_t(std::strtoul(arg.c_str(), nullptr, 10));
    g_calmFrames = 0;
    g_deadline = now + kLoadDeadlineMs;
    g_pending = Pending::WaitLoad;
  } else if (verb == "wait") {
    g_until = now + std::strtoull(arg.c_str(), nullptr, 10);
    g_deadline = g_until + kDefaultDeadlineMs;
    g_pending = Pending::WaitMs;
  } else if (verb == "con") {
    if (Console(arg)) Done();
  } else if (verb == "shot") {
    if (arg.empty() || arg.find_first_of("\\/:. ") != std::string::npos)
      return Fail("shot needs a plain name");
    g_shotPath = g_out + "\\shots\\" + arg + ".bmp";
    g_shotDone = false;
    g_pending = Pending::Shot;
  } else if (verb == "shaders") {
    if (census::WriteShaders(g_out + "\\shaders.tsv"))
      Done();
    else
      Fail("cannot write shaders.tsv");
  } else if (verb == "census") {
    const uint32_t frames = uint32_t(std::strtoul(arg.c_str(), nullptr, 10));
    if (!frames) return Fail("census needs a frame count");
    census::StartDraws(frames);
    g_pending = Pending::Census;
  } else if (verb == "actors") {
    if (report::WriteActors(g_out + "\\actors.txt"))
      Done();
    else
      Fail("cannot write actors.txt");
  } else if (verb == "menu") {
    if (arg == "off")
      overlay::SetOpen(false, overlay::InputMode::kWalk);
    else if (arg == "menu")
      overlay::SetOpen(true, overlay::InputMode::kMenu);
    else if (arg == "walk")
      overlay::SetOpen(true, overlay::InputMode::kWalk);
    else if (arg == "watch")
      overlay::SetOpen(true, overlay::InputMode::kWatch);
    else if (arg == "toggle")
      overlay::ToggleForTest();
    else
      return Fail("menu needs menu, walk, watch or off");
    Done();
  } else if (verb == "expectmode") {
    static constexpr const char* kModes[] = {"menu", "walk", "watch"};
    const int mode = int(overlay::Mode());
    if (!overlay::IsOpen()) return Fail("the menu is closed");
    if (arg != kModes[mode]) return Fail(std::string("the menu is in ") + kModes[mode]);
    Done();
  } else if (verb == "hotkey") {
    const std::optional<hotkey::Hotkey> key = hotkey::Parse(arg);
    if (!key) return Fail("hotkey: not a key that can be bound: " + arg);
    overlay::SetHotkey(*key);
    Done();
  } else if (verb == "presskey") {
    // what the toggle sees: the named key with its modifier, ignoring the allowed-key rules
    const std::optional<hotkey::Hotkey> key = hotkey::Parse(arg);
    if (!key) return Fail("presskey: not a key that can be bound: " + arg);
    overlay::PressForTest(*key);
    Done();
  } else if (verb == "expectopen") {
    if (arg != "yes" && arg != "no") return Fail("expectopen needs yes or no");
    if (overlay::IsOpen() != (arg == "yes"))
      return Fail(std::string("the menu is ") + (overlay::IsOpen() ? "open" : "closed"));
    Done();
  } else if (verb == "reach") {
    world::ActiveSettings().maxDistance = std::strtof(arg.c_str(), nullptr);
    world::ActiveSettings().maxActors = kTestMaxActors;
    Done();
  } else if (verb == "newprofile") {
    // a profile for the closest skeleton that has none, with one ellipsoid on `arg`
    const std::vector<world::UnmatchedSkeleton>& unmatched = world::Unmatched();
    if (unmatched.empty()) return Fail("newprofile: every skeleton nearby has a profile");
    const auto closest = std::min_element(
        unmatched.begin(), unmatched.end(),
        [](const auto& a, const auto& b) { return a.distance < b.distance; });
    world::Profile profile = world::NewProfile(closest->skeleton);
    world::GroupDef group{"Test", true, world::Sex::kAny, {}};
    world::RegionDef region;
    region.name = "Test";
    region.bone = arg;
    group.regions.push_back(region);
    profile.groups.push_back(group);
    world::Profiles().push_back(profile);
    world::ProfileChanged();
    PHYS_LOG("selftest: newprofile %s (%s) for %s, %.0f units away", profile.name.c_str(),
             profile.skeleton.c_str(), closest->example.c_str(), closest->distance);
    Done();
  } else if (verb == "profiles") {
    // which profiles the tracked actors use; `creature`: some actor uses a creature profile
    // and has a region on a bone, and the humans still have theirs; `human`: none does
    int humans = 0, humanRegions = 0, creatures = 0, creatureRegions = 0;
    for (const world::ActorState& actor : world::Actors()) {
      const bool human = world::NormalizeSkeleton(world::Profiles()[size_t(actor.profile)].skeleton) ==
                         world::NormalizeSkeleton(world::kDefaultSkeleton);
      int bound = 0;
      for (const world::RegionState& region : actor.regions) bound += region.bone != 0;
      (human ? humans : creatures) += 1;
      (human ? humanRegions : creatureRegions) += bound;
      PHYS_LOG("selftest: profiles %08X %s: %s, %d regions on bones", actor.refId,
               actor.name.c_str(), world::Profiles()[size_t(actor.profile)].name.c_str(), bound);
    }
    PHYS_LOG("selftest: profiles: %zu profiles; %d human actors (%d regions), %d creatures (%d "
             "regions); %zu skeletons without a profile nearby",
             world::Profiles().size(), humans, humanRegions, creatures, creatureRegions,
             world::Unmatched().size());
    if (arg == "creature") {
      if (!creatures || !creatureRegions) return Fail("profiles: no creature tracked with a bound region");
      if (!humans || !humanRegions) return Fail("profiles: the human actors lost their regions");
    } else if (arg == "human") {
      if (creatures) return Fail("profiles: a creature is tracked without a creature profile");
      if (!humans || !humanRegions) return Fail("profiles: no human actor with regions");
    } else {
      return Fail("profiles needs creature or human");
    }
    Done();
  } else if (verb == "filterkey") {
    // "ctrl down": a key change as the input filter hands it to the menu
    const size_t space = arg.find(' ');
    const std::string name = arg.substr(0, space), state = space == std::string::npos ? "" : arg.substr(space + 1);
    const uint32_t scan = name == "ctrl" ? kScanLeftCtrl : name == "shift" ? kScanLeftShift
                          : name == "alt" ? kScanLeftAlt : 0;
    if (!scan || (state != "down" && state != "up")) return Fail("filterkey needs ctrl|shift|alt down|up");
    overlay::FilteredKeyForTest(scan, state == "down");
    Done();
  } else if (verb == "expectmods") {
    const int mods = overlay::MenuModifiersForTest();
    PHYS_LOG("selftest: the menu holds modifiers %04X", unsigned(mods));
    if (arg == "none" ? mods != 0 : arg == "ctrl" ? !(mods & ImGuiMod_Ctrl) : true)
      return Fail(arg == "none" || arg == "ctrl" ? "expectmods: the menu's modifiers differ"
                                                 : "expectmods needs none or ctrl");
    Done();
  } else if (verb == "page") {
    if (!ui::SetPage(arg.c_str())) return Fail("page: no such page: " + arg);
    Done();
  } else if (verb == "editmode") {
    if (!ui::SetEditorMode(arg.c_str())) return Fail("editmode needs simple or advanced");
    Done();
  } else if (verb == "debugview") {
    ui::SetDebugView(arg == "on");
    Done();
  } else if (verb == "kick") {
    world::Kick(0, {0, 0, std::strtof(arg.c_str(), nullptr)});
    Done();
  } else if (verb == "physics") {
    const world::Stats& stats = world::LastStats();
    int regions = 0, outside = 0, broken = 0;
    float largest = 0;
    for (const world::ActorState& actor : world::Actors()) {
      for (const world::RegionState& region : actor.regions) {
        if (!region.bone) continue;
        ++regions;
        const world::RegionDef* found = world::FindDef(actor, region);
        if (!found) continue;
        const world::RegionDef& def = *found;
        // the limit holds in world units along the bone's axes; the local offset is divided by
        // the bone's scale (smaller actors), so scale it back. Allow rounding.
        const Vec3 o = region.localOffset * region.boneWorld.scale, l = def.dynamics.limit;
        if (!Finite(o)) ++broken;
        const float extent = (o.x * o.x) / (l.x * l.x) + (o.y * o.y) / (l.y * l.y) +
                             (o.z * o.z) / (l.z * l.z);
        if (extent > 1.05f) ++outside;
        largest = std::max(largest, Length(o));
        PHYS_LOG("selftest: physics %08X %s %s offset (%.3f %.3f %.3f) substeps %d", actor.refId,
                 actor.name.c_str(), def.bone.c_str(), o.x, o.y, o.z, region.lastStep.substeps);
      }
      if (actor.weapon.swinging)
        PHYS_LOG("selftest: physics %08X weapon swing %.2f deg, game resets rest %d, kept "
                 "%u frames", actor.refId, actor.weapon.angleDegrees,
                 int(actor.weapon.gameResets), actor.weapon.keptFrames);
      if (!actor.weapon.label.empty())
        PHYS_LOG("selftest: physics %08X weapon %s, holster %s%s", actor.refId,
                 actor.weapon.label.c_str(), actor.weapon.holsterName.c_str(),
                 actor.weapon.armHolster ? " (arm)" : "");
    }
    PHYS_LOG("selftest: physics: %d actors, %d regions, largest offset %.3f, %.0f us, frame %.2f ms, "
             "%d mesh rescans",
             stats.actors, regions, largest, stats.cpuMicroseconds, stats.seconds * 1000, stats.rescans);
    if (!regions) return Fail("no region is simulated");
    if (broken) return Fail(std::to_string(broken) + " regions with non-finite offsets");
    if (outside) return Fail(std::to_string(outside) + " regions outside their limit");
    Done(std::to_string(regions) + " regions, largest offset " + std::to_string(largest));
  } else if (verb == "deform") {
    const deform::Stats& d = deform::LastStats();
    const world::Stats& w = world::LastStats();
    std::string outcomes;
    for (int i = 0; i < patch::kOutcomes; ++i)
      if (d.outcomes[i])
        outcomes += std::string(outcomes.empty() ? "" : ", ") + patch::Describe(patch::Outcome(i)) +
                    " " + std::to_string(d.outcomes[i]);
    PHYS_LOG("selftest: deform shaders: %s; refused %d; up to %d ellipsoids per draw; patching %s",
             outcomes.c_str(), d.refused, d.highestCap, deform::PatchingEnabled() ? "on" : "off");
    std::string temps;
    for (int i = 0; i <= 12; ++i)
      if (d.freeTemps[i]) temps += " " + std::to_string(i) + ":" + std::to_string(d.freeTemps[i]);
    PHYS_LOG("selftest: deform frames: position %d, normal %d, orthogonal tangents %d, tangent frame %d; "
             "last frame's draws with ellipsoids by frame: %u, %u, %u, %u",
             d.frames[0], d.frames[1], d.frames[2], d.frames[3], d.recordDrawsByFrame[0],
             d.recordDrawsByFrame[1], d.recordDrawsByFrame[2], d.recordDrawsByFrame[3]);
    PHYS_LOG("selftest: deform skinned inputs: normal %d, tangent %d, binormal %d; free temps "
             "(count:shaders)%s; fewest free slots %d",
             d.withNormal, d.withTangent, d.withBinormal, temps.c_str(), d.fewestFreeSlots);
    PHYS_LOG("selftest: deform last frame: %u patched draws, %u with a record, %u uploads, %u "
             "count uploads; %u records, %u ellipsoids, %u culled; %d meshes of simulated actors",
             d.patchedDraws, d.recordDraws, d.uploads, d.countUploads, d.records, d.ellipsoids,
             d.culled, w.meshes);
    PHYS_LOG("selftest: deform since start: highest register written by others c%d (ours from "
             "c%u), %u foreign writes into it, %u of them while a patched shader was bound, %u "
             "foreign writes of i%u",
             d.highestForeignRegister, patch::kConstantBase, d.foreignWrites, d.conflictingWrites,
             d.foreignIntegerWrites, patch::kLoopConstant);
    for (const world::ActorState& actor : world::Actors())
      for (const world::MeshState& mesh : actor.meshes) {
        std::string bindings;
        for (const world::MeshBinding& b : mesh.bindings) {
          const world::RegionState& region = actor.regions[size_t(b.region)];
          const world::RegionDef* def = world::FindDef(actor, region);
          bindings += " " + (def ? def->bone : std::string("?")) + "->" + scene::Name(b.anchor) + "(+" + std::to_string(b.chain.size()) + ")";
        }
        PHYS_LOG("selftest: deform %08X %s: %d skin bones, %d active,%s", actor.refId,
                 mesh.name.c_str(), mesh.skinBones, mesh.active, bindings.c_str());
      }
    const int patched = d.outcomes[int(patch::Outcome::kPatched)];
    if (deform::PatchingEnabled() && !patched) return Fail("no shader was patched");
    if (d.refused) return Fail(std::to_string(d.refused) + " patched shaders refused by the device");
    if (d.conflictingWrites)
      return Fail(std::to_string(d.conflictingWrites) +
                  " foreign writes into c128+ while a patched shader was bound");
    if (d.foreignIntegerWrites)
      return Fail(std::to_string(d.foreignIntegerWrites) + " foreign writes of the loop constant");
    if (arg == "records" && (!d.records || !d.recordDraws))
      return Fail("expected draws with ellipsoid records");
    if (arg == "none" && d.recordDraws) return Fail("expected no draws with ellipsoid records");
    Done(std::to_string(patched) + " patched, " + std::to_string(d.recordDraws) + " record draws");
  } else if (verb == "sameshot" || verb == "diffshot") {
    // two shots of this run (32-bit BMPs from SaveBackBuffer): sameshot fails on any differing
    // pixel, diffshot when none differs
    // arguments: shot a, shot b, then a pixel count and (sameshot) a channel delta
    char nameA[64] = {}, nameB[64] = {};
    unsigned long pixels = 0, delta = 0;
    if (std::sscanf(arg.c_str(), "%63s %63s %lu %lu", nameA, nameB, &pixels, &delta) < 3)
      return Fail("usage: sameshot <a> <b> <pixels> <delta> / diffshot <a> <b> <pixels>");
    std::string a, b;
    if (!ReadFile(g_out + "\\shots\\" + nameA + ".bmp", a) ||
        !ReadFile(g_out + "\\shots\\" + nameB + ".bmp", b))
      return Fail("cannot read the shots");
    constexpr size_t kPixelOffset = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    constexpr size_t kPixelBytes = 4;
    if (a.size() != b.size() || a.size() < kPixelOffset) return Fail("the shots differ in size");
    BITMAPINFOHEADER header;
    std::memcpy(&header, a.data() + sizeof(BITMAPFILEHEADER), sizeof header);
    const long width = std::max(header.biWidth, 1L);
    size_t differing = 0;
    int largest = 0;
    long left = LONG_MAX, top = LONG_MAX, right = -1, bottom = -1;
    for (size_t i = kPixelOffset; i + kPixelBytes <= a.size(); i += kPixelBytes) {
      bool differs = false;
      for (size_t k = 0; k < kPixelBytes; ++k) {
        const int change = std::abs(int(uint8_t(a[i + k])) - int(uint8_t(b[i + k])));
        largest = std::max(largest, change);
        differs |= change != 0;
      }
      if (!differs) continue;
      ++differing;
      const long index = long((i - kPixelOffset) / kPixelBytes), x = index % width, y = index / width;
      left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
    }
    std::string detail = std::to_string(differing) + " pixels differ, largest channel delta " +
                         std::to_string(largest);
    if (differing)
      detail += ", within x " + std::to_string(left) + ".." + std::to_string(right) + " y " +
                std::to_string(top) + ".." + std::to_string(bottom);
    PHYS_LOG("selftest: %s %s: %s", verb.c_str(), arg.c_str(), detail.c_str());
    const bool same = differing <= pixels && largest <= int(delta);
    if (verb == "sameshot" ? !same : differing <= pixels) return Fail(detail);
    Done(detail);
  } else if (verb == "originals") {
    deform::ActiveSettings().originals = arg == "on";
    Done();
  } else if (verb == "config") {
    // round trip through the file in the capture folder: save, change, dirty, revert, clean
    world::Settings& settings = world::ActiveSettings();
    const float saved = settings.timeScale;
    if (!store::Save()) return Fail("save: " + store::LastError());
    if (store::Dirty()) return Fail("dirty right after saving");
    settings.timeScale = saved * 0.5f + 0.25f;
    if (!store::Dirty()) return Fail("a changed setting is not dirty");
    if (!store::Revert()) return Fail("revert: " + store::LastError());
    if (settings.timeScale != saved || store::Dirty()) return Fail("revert did not restore the setting");
    std::string text;
    ReadFile(store::Path(), text);
    PHYS_LOG("selftest: config %s, %zu bytes", store::Path().c_str(), text.size());
    Done(store::Path());
  } else if (verb == "inflate") {
    // every region becomes shape only with this inflate (0: back to simulated, no inflate)
    const float amount = std::strtof(arg.c_str(), nullptr);
    for (world::Profile& profile : world::Profiles())
      for (world::GroupDef& group : profile.groups)
        for (world::RegionDef& region : group.regions) {
          region.shape.inflate = amount;
          region.simulate = amount == 0;
        }
    world::ProfileChanged();
    Done();
  } else if (verb == "upload") {
    deform::ActiveSettings().upload = arg != "off";
    Done();
  } else if (verb == "frametime") {
    g_until = now + std::strtoull(arg.c_str(), nullptr, 10);
    g_deadline = g_until + kDefaultDeadlineMs;
    g_frameMs.clear();
    g_lastPresent.QuadPart = 0;
    g_pending = Pending::FrameTime;
  } else if (verb == "weaponswing") {
    world::ForceWeaponSwing(arg == "off" ? NAN : std::strtof(arg.c_str(), nullptr));
    Done();
  } else if (verb == "checkweapon") {
    // measured at the next frame present, after the game's update and render
    g_pending = Pending::CheckWeapon;
    g_shotDone = false;
  } else if (verb == "quit") {
    Finish("ok");
  } else {
    Fail("unknown command");
  }
}

// --- Test display size, and no INI writes ---------------------------------------------------
// Self-test runs only. The game reads integer settings through its import of
// GetPrivateProfileIntA (decomp INISettingCollection::ReadSetting 0x00C44280: section, key,
// default, file). Plugins load at CRT start-up, before WinMain reads the INIs, so answering
// [Display] iSize W/H here sets the render size without touching the owner's profile files.
// The game's own INI writes are dropped for the whole run, so the test size can never be
// written back. Other modules' INI calls go through their own imports and are not affected.
using GetPrivateProfileIntFn = UINT(WINAPI*)(LPCSTR, LPCSTR, INT, LPCSTR);
using WritePrivateProfileStringFn = BOOL(WINAPI*)(LPCSTR, LPCSTR, LPCSTR, LPCSTR);
GetPrivateProfileIntFn g_getInt = nullptr;
WritePrivateProfileStringFn g_writeString = nullptr;
int g_width = 0, g_height = 0;
volatile LONG g_droppedWrites = 0;

UINT WINAPI TestGetPrivateProfileInt(LPCSTR section, LPCSTR key, INT fallback, LPCSTR file) {
  if (section && key && _stricmp(section, "Display") == 0) {
    if (_stricmp(key, "iSize W") == 0) return UINT(g_width);
    if (_stricmp(key, "iSize H") == 0) return UINT(g_height);
  }
  return g_getInt(section, key, fallback, file);
}

BOOL WINAPI TestWritePrivateProfileString(LPCSTR section, LPCSTR key, LPCSTR, LPCSTR file) {
  if (InterlockedIncrement(&g_droppedWrites) <= 8)
    PHYS_LOG("selftest: dropped the game's INI write [%s] %s (%s)", section ? section : "",
             key ? key : "", file ? file : "");
  return TRUE;
}

void InstallTestIni() {
  void* exe = GetModuleHandleA(nullptr);
  void** write = iat::FindImport(exe, "kernel32.dll", "WritePrivateProfileStringA");
  g_writeString = reinterpret_cast<WritePrivateProfileStringFn>(
      iat::Patch(write, reinterpret_cast<void*>(&TestWritePrivateProfileString)));
  PHYS_LOG("selftest: game INI writes %s", g_writeString ? "dropped" : "NOT blocked (no import)");

  const std::string size = EnvValue("FNV_PHYSICS_SIZE");
  if (size.empty()) return;
  if (std::sscanf(size.c_str(), "%dx%d", &g_width, &g_height) != 2 || g_width <= 0 ||
      g_height <= 0) {
    PHYS_LOG("selftest: FNV_PHYSICS_SIZE=%s is not WxH; using the profile's size", size.c_str());
    return;
  }
  void** read = iat::FindImport(exe, "kernel32.dll", "GetPrivateProfileIntA");
  g_getInt = reinterpret_cast<GetPrivateProfileIntFn>(
      iat::Patch(read, reinterpret_cast<void*>(&TestGetPrivateProfileInt)));
  if (g_getInt)
    PHYS_LOG("selftest: display size %dx%d", g_width, g_height);
  else
    PHYS_LOG("selftest: cannot hook GetPrivateProfileIntA; using the profile's size");
}

}  // namespace

bool Start(const NVSEConsoleInterface* console) {
  const std::string script = EnvPath("FNV_PHYSICS_SELFTEST");
  if (script.empty()) return false;
  InstallTestIni();
  g_console = console;
  g_out = EnvPath("FNV_PHYSICS_OUT");
  if (g_out.empty()) g_out = LogDir();
  MakeDirs(g_out + "\\shots");
  std::string text;
  if (!ReadFile(script, text)) {
    PHYS_LOG("selftest: cannot read %s", script.c_str());
    WriteFileAtomic(g_out + "\\result", "fail: cannot read the script\n");
    return false;
  }
  size_t start = 0;
  while (start <= text.size()) {
    const size_t end = text.find('\n', start);
    g_lines.push_back(Trim(text.substr(start, end == std::string::npos ? end : end - start)));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  g_active = true;
  PHYS_LOG("selftest: %s, %zu lines, output %s", script.c_str(), g_lines.size(), g_out.c_str());
  return true;
}

void Tick() {
  if (!g_active || g_finished) return;
  const bool loading = engine::MenuVisible(engine::kMenuLoading);
  const bool startMenu = engine::MenuVisible(engine::kMenuStart);
  const ULONGLONG now = GetTickCount64();

  if (g_pending == Pending::None) {
    while (g_next < g_lines.size() && (g_lines[g_next].empty() || g_lines[g_next][0] == '#'))
      ++g_next;
    if (g_next >= g_lines.size()) return Finish("ok");
    const std::string line = g_lines[g_next++];
    StartCommand(line);
    return;
  }
  if (now > g_deadline) return Fail("deadline passed");

  switch (g_pending) {
    case Pending::WaitMenu:
      // the loading-menu flag stays set at the main menu until the first load: not tested
      g_menuTicks = startMenu ? g_menuTicks + 1 : 0;
      if (g_menuTicks >= kMenuSettleTicks) Done();
      break;
    case Pending::Dismiss:
      // At the main menu the loading flag is still set from startup: only a loading screen
      // outside the main menu counts as busy.
      if (loading && !startMenu) {
        g_quietSince = now;
      } else if (engine::MenuVisible(engine::kMenuMessage)) {
        g_quietSince = now;
        if (now - g_lastDismiss >= kDismissIntervalMs) {
          if (++g_dismissed > kDismissLimit) return Fail("message boxes did not drain");
          // JIP LN's CloseActiveMenu closes the box and advances queued notifications.
          if (!Console("CloseActiveMenu")) return;
          g_lastDismiss = now;
        }
      } else if (now - g_quietSince >= kDismissQuietMs) {
        Done("dismissed " + std::to_string(g_dismissed));
      }
      break;
    case Pending::WaitLoad:
      if (g_calmFrames >= g_target) Done();
      break;
    case Pending::WaitMs:
      if (now >= g_until) Done();
      break;
    case Pending::Shot:
      if (g_shotDone) {
        if (g_shotOk)
          Done(g_shotDetail);
        else
          Fail(g_shotDetail);
      }
      break;
    case Pending::Census:
      if (census::DrawsDone()) {
        if (census::WriteDraws(g_out + "\\draws.tsv"))
          Done();
        else
          Fail("cannot write draws.tsv");
      }
      break;
    case Pending::CheckWeapon:
      if (g_shotDone) {
        if (g_shotOk)
          Done(g_shotDetail);
        else
          Fail(g_shotDetail);
      }
      break;
    case Pending::FrameTime:
      if (now >= g_until) {
        if (g_frameMs.size() < 10) return Fail("too few frames measured");
        std::vector<double> sorted = g_frameMs;
        std::sort(sorted.begin(), sorted.end());
        double sum = 0;
        for (double ms : sorted) sum += ms;
        constexpr double kP99 = 0.99;
        char text[160];
        std::snprintf(text, sizeof text, "%zu frames, mean %.3f ms, median %.3f ms, p99 %.3f ms",
                      sorted.size(), sum / double(sorted.size()), sorted[sorted.size() / 2],
                      sorted[size_t(double(sorted.size() - 1) * kP99)]);
        PHYS_LOG("selftest: frame time: %s", text);
        Done(text);
      }
      break;
    case Pending::None: break;
  }
}

void Present(bool loading) {
  if (!g_active || g_finished) return;
  const bool busy = loading || engine::MenuVisible(engine::kMenuLoading) ||
                    engine::MenuVisible(engine::kMenuStart);
  g_calmFrames = busy ? 0 : g_calmFrames + 1;
  if (g_pending == Pending::FrameTime) {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    if (g_lastPresent.QuadPart)
      g_frameMs.push_back(double(now.QuadPart - g_lastPresent.QuadPart) * 1e3 / double(frequency.QuadPart));
    g_lastPresent = now;
  }
  if (g_pending == Pending::CheckWeapon && !g_shotDone) {
    world::WeaponCheck check;
    g_shotDone = true;
    if (!world::CheckWeaponPropagation(check)) {
      g_shotOk = false;
      g_shotDetail = "the player has no holstered weapon";
    } else {
      char text[160];
      std::snprintf(text, sizeof text,
                    "local vs written %.2f deg, world vs bone x local %.2f deg, world vs rest %.2f deg",
                    check.localVsWritten, check.worldVsLocal, check.worldVsRest);
      PHYS_LOG("selftest: weapon after the game's update: %s", text);
      g_shotDetail = text;
      g_shotOk = check.localVsWritten < 0.5f && check.worldVsLocal < 0.5f;
    }
  }
  if (g_pending == Pending::Shot && !g_shotDone) {
    if (engine::MenuVisible(engine::kMenuMessage)) {
      g_shotOk = false;
      g_shotDetail = "a message box is open";
    } else {
      g_shotOk = SaveBackBuffer(g_shotPath, g_shotDetail);
    }
    g_shotDone = true;
  }
}

}  // namespace phys::selftest
