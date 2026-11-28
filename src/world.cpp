#include "src/world.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "src/deform.h"
#include "src/engine.h"
#include "src/log.h"
#include "src/profile_edit.h"
#include "src/scene.h"

namespace phys::world {
namespace {

constexpr float kDegrees = 57.2957795f;
constexpr int kMaxHighActors = 256;
constexpr const char kWeaponBone[] = "Weapon";
// Holster spots: walking up from the `Weapon` bone's parent, a torso bone ends the search
// (back, side and hip holsters), an arm or hand bone means the weapon is worn on the arm.
// Bone names of the installed skeleton (Robert's NVCS-based; M1 actors report).
constexpr const char* kTorsoBones[] = {"Spine", "Pelvis", "Neck", "Thigh", "Calf"};
constexpr const char* kArmBones[] = {"Clavicle", "UpperArm", "UpArm", "Forearm", "ForeTwist",
                                     "Hand", "Finger"};
constexpr int kMaxHolsterDepth = 8;
// GPU deformation records (DESIGN.md §5).
// Equipment changes are noticed through the root's children and grandchildren (a cheap
// signature each frame); a full rescan every kMeshRescanFrames catches anything attached deeper.
constexpr uint32_t kMeshRescanFrames = 120;
constexpr int kMaxAnchorDepth = 16;          // bone to skin-bone ancestor, at most
constexpr float kNegligibleDisplacement = 1e-4f;  // units in mesh space: no upload below this
constexpr float kMinFalloff = 0.05f;         // the shader's pow(0, e) needs e > 0
constexpr float kInflatePeak = 0.385f;       // max of s(1 - s²) over s in [0, 1]: 2/(3√3)

// Self-test bisection switches (FNV_PHYSICS_DEBUG=noweapon,nolookup).
bool DebugFlag(const char* flag) {
  char value[64] = {};
  return GetEnvironmentVariableA("FNV_PHYSICS_DEBUG", value, sizeof value) && std::strstr(value, flag);
}
const bool g_noWeapon = DebugFlag("noweapon"), g_noLookup = DebugFlag("nolookup");

std::vector<Profile> g_profiles{DefaultProfile()};
Settings g_settings = [] {
  Settings settings;
  // self-test bisection: FNV_PHYSICS_SIM=0 starts with the simulation off
  char value[8] = {};
  if (GetEnvironmentVariableA("FNV_PHYSICS_SIM", value, sizeof value) && value[0] == '0')
    settings.enabled = false;
  return settings;
}();
uint32_t g_profileVersion = 1, g_boundVersion = 0;
std::vector<ActorState> g_actors;
std::vector<UnmatchedSkeleton> g_unmatched;  // this frame's
Stats g_stats;
uint32_t g_frame = 0;
int g_rescans = 0;  // this frame
float g_forcedSwing = NAN;
bool g_appliedThisFrame = false;
float g_cameraRows[3][4] = {};
bool g_cameraValid = false;
DWORD g_mainThread = 0;          // the thread of xNVSE's main-loop message
uint32_t g_beginScenes = 0;      // BeginScene calls this frame (diagnostics)

Transform WorldTransform(uintptr_t object) {
  return scene::Get<Transform>(object + engine::av::kWorldRotate);
}

// --- Weapon node ----------------------------------------------------------------------------

void RestoreWeapon(WeaponState& weapon) {
  if (weapon.node) {
    scene::SafeWrite(weapon.node + engine::av::kLocalRotate, &weapon.restRotation,
                     sizeof weapon.restRotation);
    scene::Release(weapon.node);
  }
  weapon.node = 0;
  weapon.swinging = false;
  weapon.angleDegrees = 0;
  soft::Reset(weapon.particle);
}

// True when `parent` (the `Weapon` bone's parent) is an arm or hand bone, or lies below one.
bool IsArmHolster(uintptr_t parent) {
  for (int depth = 0; parent && depth < kMaxHolsterDepth; ++depth) {
    const std::string name = scene::Name(parent);
    for (const char* torso : kTorsoBones)
      if (name.find(torso) != std::string::npos) return false;
    for (const char* arm : kArmBones)
      if (name.find(arm) != std::string::npos) return true;
    parent = scene::Get<uintptr_t>(parent + engine::av::kParent);
  }
  return false;
}

void UpdateWeapon(ActorState& actor, float seconds) {
  WeaponState& weapon = actor.weapon;
  const WeaponDef& def = g_profiles[size_t(actor.profile)].weapon;
  // the model is the first child of the `Weapon` bone; it changes when the weapon does
  uintptr_t node = 0;
  if (weapon.bone)
    for (uintptr_t child : scene::Children(weapon.bone))
      if (scene::IsNode(child)) {
        node = child;
        break;
      }
  // Only some weapon types swing: melee and unarmed ones spin about their grip (owner).
  if (node != weapon.checkedNode) {
    weapon.checkedNode = node;
    weapon.allowed = false;
    weapon.label.clear();
    const std::string name = node ? scene::Name(node) : std::string();
    const uint32_t formId = scene::FormIdInName(name);
    const uintptr_t form = formId && !g_noLookup ? scene::LookupForm(formId) : 0;
    if (g_noLookup) weapon.allowed = true;
    if (form && scene::Get<uint8_t>(form + engine::form::kType) == engine::weapon::kFormType) {
      const uint8_t type = scene::Get<uint8_t>(form + engine::weapon::kWeaponType);
      const bool unarmed = type == engine::weapon::kHandToHandMelee;
      const bool melee = type == engine::weapon::kOneHandMelee ||
                         type == engine::weapon::kTwoHandMelee;
      const bool thrown = type >= engine::weapon::kOneHandGrenade;
      weapon.allowed = (!unarmed || def.unarmed) && (!melee || def.melee) &&
                       (!thrown || def.thrown);
      static constexpr const char* kTypes[] = {
          "unarmed", "one-hand melee", "two-hand melee", "pistol", "energy pistol", "rifle",
          "automatic", "energy rifle", "two-hand handle", "launcher", "grenade", "mine",
          "lunchbox mine", "thrown"};
      weapon.label = name + ", " + (type <= engine::weapon::kOneHandThrown ? kTypes[type] : "?");
    } else if (node) {
      weapon.label = name + ", type unknown: not swung";
    }
  }
  // the game moves the `Weapon` bone between holster and hand: recheck when its parent changes
  const uintptr_t holster = weapon.bone ? scene::Get<uintptr_t>(weapon.bone + engine::av::kParent) : 0;
  if (holster != weapon.holster) {
    weapon.holster = holster;
    weapon.holsterName = holster ? scene::Name(holster) : std::string();
    weapon.armHolster = IsArmHolster(holster);
  }
  const bool holstered = node && weapon.allowed && !weapon.armHolster &&
                         !scene::IsWeaponOut(actor.ref);
  if (!def.enabled || !holstered || node != weapon.node) RestoreWeapon(weapon);
  if (!def.enabled || !holstered) return;
  if (!weapon.node) {
    weapon.node = node;
    scene::Hold(node);
    weapon.restRotation = scene::Get<Mat3>(node + engine::av::kLocalRotate);
    weapon.written = weapon.restRotation;
    weapon.keptFrames = 0;
  }

  // Pendulum: the tip of the weapon swings about the model's origin, in the bone's frame.
  const Transform parent = WorldTransform(weapon.bone);
  const Vec3 restLocalTranslate = scene::Get<Vec3>(node + engine::av::kLocalTranslate);
  const Vec3 restDirection = weapon.restRotation * def.tip;  // in the bone's frame
  weapon.pivotWorld = parent.Apply(restLocalTranslate);
  const Vec3 target = weapon.pivotWorld + parent.ApplyDirection(restDirection);
  Mat3 swing;
  if (std::isnan(g_forcedSwing) || !actor.player) {
    soft::Step(weapon.particle, def.dynamics, target, parent.rotate * weapon.restRotation,
               seconds);
    const Vec3 current = parent.InverseDirection(target + weapon.particle.offset - weapon.pivotWorld);
    swing = soft::SwingRotation(restDirection, current, def.maxAngleDegrees / kDegrees);
  } else {
    swing = AxisAngle(weapon.restRotation * Vec3{1, 0, 0}, g_forcedSwing / kDegrees);
  }
  // applied after the game's update (AfterGameUpdate): it re-sets the model's local rotation
  weapon.swing = swing;
  weapon.tipWorld = weapon.pivotWorld + parent.ApplyDirection(swing * restDirection);
  const float cosine = (swing.m[0][0] + swing.m[1][1] + swing.m[2][2] - 1) * 0.5f;
  weapon.angleDegrees = std::acos(std::clamp(cosine, -1.0f, 1.0f)) * kDegrees;
  weapon.swinging = true;
}

// --- Actors -----------------------------------------------------------------------------------

void ReleaseMeshes(ActorState& actor) {
  for (MeshState& mesh : actor.meshes) scene::Release(mesh.geometry);
  actor.meshes.clear();
}

// Which of the actor's regions reach this geometry, and through which skin bone.
std::vector<MeshBinding> BindMesh(const ActorState& actor, uintptr_t geometry, int& skinBones) {
  std::vector<MeshBinding> out;
  const std::vector<uintptr_t> bones = scene::SkinBones(geometry);
  skinBones = int(bones.size());
  const uintptr_t instance = scene::Get<uintptr_t>(geometry + engine::geometry::kSkinInstance);
  const uintptr_t data = scene::Get<uintptr_t>(instance + engine::skin::kInstanceData);
  const uintptr_t boneData = scene::Get<uintptr_t>(data + engine::skin::kDataBoneData);
  if (bones.empty() || !boneData) return out;
  for (int r = 0; r < int(actor.regions.size()); ++r) {
    std::vector<uintptr_t> path;  // B and its ancestors below A, bottom first
    int index = -1;
    for (uintptr_t node = actor.regions[r].bone; node && path.size() < kMaxAnchorDepth;
         node = scene::Get<uintptr_t>(node + engine::av::kParent)) {
      const auto found = std::find(bones.begin(), bones.end(), node);
      if (found != bones.end()) {
        index = int(found - bones.begin());
        break;
      }
      path.push_back(node);
    }
    if (index < 0) continue;  // feet, head: none of B's ancestors is a skin bone
    // SkinBoneData starts with the skin-to-bone transform (NiTransform layout)
    const Transform skinToBone =
        scene::Get<Transform>(boneData + uint32_t(index) * engine::skin::kBoneDataSize);
    if (!(skinToBone.scale > 0) || !Finite(skinToBone.translate)) continue;
    MeshBinding binding;
    binding.region = r;
    binding.anchor = bones[size_t(index)];
    binding.meshFromAnchor = skinToBone.Inverted();
    binding.chain.assign(path.rbegin(), path.rend());
    out.push_back(std::move(binding));
  }
  return out;
}

// The skin bones' vertex bounds of a geometry in its bind space; empty when the skin data has
// none (all radii zero) or cannot be read, which turns culling off for it.
std::vector<MeshSphere> MeshBounds(uintptr_t geometry) {
  std::vector<MeshSphere> out;
  const uintptr_t instance = scene::Get<uintptr_t>(geometry + engine::geometry::kSkinInstance);
  const uintptr_t data = scene::Get<uintptr_t>(instance + engine::skin::kInstanceData);
  const uintptr_t boneData = scene::Get<uintptr_t>(data + engine::skin::kDataBoneData);
  const uint32_t count = scene::Get<uint32_t>(data + engine::skin::kDataBoneCount);
  constexpr uint32_t kMaxBones = 512;  // more means a wrong layout (as in scene::SkinBones)
  if (!boneData || count > kMaxBones) return out;
  bool any = false;
  for (uint32_t i = 0; i < count; ++i) {
    const uintptr_t entry = boneData + i * engine::skin::kBoneDataSize;
    const Transform skinToBone = scene::Get<Transform>(entry);
    const float sphere[4] = {scene::Get<float>(entry + engine::skin::kBoneDataBound),
                             scene::Get<float>(entry + engine::skin::kBoneDataBound + 4),
                             scene::Get<float>(entry + engine::skin::kBoneDataBound + 8),
                             scene::Get<float>(entry + engine::skin::kBoneDataBound + 12)};
    if (!(skinToBone.scale > 0) || !(sphere[3] >= 0)) return {};
    MeshSphere bound;
    bound.centre = skinToBone.Inverted().Apply({sphere[0], sphere[1], sphere[2]});
    bound.radius = sphere[3] / skinToBone.scale;
    any |= bound.radius > 0;
    out.push_back(bound);
  }
  return any ? out : std::vector<MeshSphere>{};
}

bool Reaches(const MeshState& mesh, const Vec3& centre, float radius) {
  if (mesh.bounds.empty()) return true;
  for (const MeshSphere& bound : mesh.bounds)
    if (Length(bound.centre - centre) <= bound.radius + radius) return true;
  return false;
}

// A hash of the pointers of the root's children and grandchildren: changes when equipment is
// attached or removed (the models hang there), without walking the whole tree.
uint32_t SceneSignature(uintptr_t root) {
  uint32_t hash = 2166136261u;  // FNV-1a 32 offset basis
  auto mix = [&hash](uintptr_t value) {
    hash = (hash ^ uint32_t(value)) * 16777619u;  // FNV-1a 32 prime
  };
  for (uintptr_t child : scene::Children(root)) {
    mix(child);
    if (scene::IsNode(child))
      for (uintptr_t grandchild : scene::Children(child)) mix(grandchild);
  }
  return hash;
}

// Lists the actor's skinned geometries again (equipment changes) and rebinds them.
void ScanMeshes(ActorState& actor) {
  std::vector<MeshState> meshes;
  for (uintptr_t geometry : scene::SkinnedGeometries(actor.root)) {
    const auto found = std::find_if(actor.meshes.begin(), actor.meshes.end(),
                                    [&](const MeshState& m) { return m.geometry == geometry; });
    MeshState mesh;
    if (found != actor.meshes.end()) {
      mesh = std::move(*found);
      found->geometry = 0;  // moved: not released below
    } else {
      mesh.geometry = geometry;
      mesh.name = scene::Name(geometry);
      mesh.bounds = MeshBounds(geometry);
      scene::Hold(geometry);
    }
    mesh.bindings = BindMesh(actor, geometry, mesh.skinBones);
    meshes.push_back(std::move(mesh));
  }
  ReleaseMeshes(actor);  // the ones that are gone
  actor.meshes = std::move(meshes);
  actor.meshScanFrame = g_frame;
  actor.sceneSignature = SceneSignature(actor.root);
}

// This frame's constants for each mesh of the actor that a moving region reaches.
void BuildRecords(ActorState& actor, std::vector<deform::Record>& records, Stats& stats) {
  struct Item {
    patch::EllipsoidConstants constants;
    float size;
  };
  std::vector<Item> items;
  for (MeshState& mesh : actor.meshes) {
    mesh.active = 0;
    items.clear();
    for (const MeshBinding& binding : mesh.bindings) {
      const RegionState& region = actor.regions[size_t(binding.region)];
      const RegionDef* def = FindDef(actor, region);
      if (!region.bone || !def) continue;
      if (def->shape.strength == 0 && def->shape.inflate == 0) continue;
      // the rest chain from A down to B, from the live local transforms (soft-body bones are
      // not animated); never through world space (float precision, CLAUDE.md)
      Transform chain;
      for (uintptr_t node : binding.chain)
        chain = chain * scene::Get<Transform>(node + engine::av::kLocalRotate);
      const Transform boneToMesh = binding.meshFromAnchor * chain;
      soft::MeshEllipsoid ellipsoid =
          soft::InMesh(def->shape, region.axes, boneToMesh, region.localOffset);
      // only vertices inside the ellipsoid (at their bind position) move: skip a mesh whose
      // bones' vertex bounds it does not touch
      const Vec3& r = def->shape.radii;
      if (!Reaches(mesh, ellipsoid.centre, std::max({r.x, r.y, r.z}) * boneToMesh.scale)) {
        ++stats.culled;
        continue;
      }
      ellipsoid.falloff = std::max(ellipsoid.falloff, kMinFalloff);
      // the largest move it can cause: the displacement, or the inflate's peak, which is at
      // |u| = 1/√3 for falloff 1 (about 0.385 of the radius)
      const float reach = std::fabs(def->shape.inflate) * kInflatePeak * std::max({r.x, r.y, r.z});
      const float size = std::max(Length(ellipsoid.displacement), reach);
      if (!(size >= kNegligibleDisplacement) || !Finite(ellipsoid.map.offset)) continue;
      items.push_back({patch::Pack(ellipsoid), size});
    }
    if (items.empty()) continue;
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.size > b.size; });
    deform::Record& record = records.emplace_back();
    record.geometry = mesh.geometry;
    record.count = std::min(int(items.size()), patch::kMaxEllipsoids);
    for (int k = 0; k < record.count; ++k) record.ellipsoids[k] = items[size_t(k)].constants;
    mesh.active = record.count;
    ++stats.records;
    stats.ellipsoids += record.count;
  }
  stats.meshes += int(actor.meshes.size());
}

void Drop(ActorState& actor) {
  ReleaseMeshes(actor);
  RestoreWeapon(actor.weapon);
  scene::Release(actor.root);
  actor.root = 0;
}

// The base form's skeleton path (TESModel), normalized; empty for NPCs means the default.
std::string SkeletonOf(uintptr_t base) {
  return NormalizeSkeleton(scene::String(scene::Get<uintptr_t>(base + engine::actorBase::kModelPath)));
}

void NoteUnmatched(const std::string& skeleton, uintptr_t base, float distance) {
  auto found = std::find_if(g_unmatched.begin(), g_unmatched.end(),
                            [&](const UnmatchedSkeleton& u) { return u.skeleton == skeleton; });
  if (found == g_unmatched.end()) {
    g_unmatched.push_back({skeleton, {}, distance, 0});
    found = g_unmatched.end() - 1;
    found->example = scene::String(scene::Get<uintptr_t>(base + engine::actorBase::kFullName));
  }
  ++found->actors;  // candidates come closest first: the first one seen is the example
}

bool SexMatches(Sex sex, bool female) {
  return sex == Sex::kAny || (sex == Sex::kFemale) == female;
}

// Binds the profile's regions to this actor's bones (after a new root or profile change).
void Bind(ActorState& actor) {
  actor.regions.clear();
  const Profile& profile = g_profiles[size_t(actor.profile)];
  for (int g = 0; g < int(profile.groups.size()); ++g) {
    const GroupDef& group = profile.groups[g];
    if (!group.enabled || !SexMatches(group.sex, actor.female)) continue;
    for (int r = 0; r < int(group.regions.size()); ++r) {
      RegionState state;
      state.group = g;
      state.region = r;
      state.bone = scene::Find(actor.root, group.regions[r].bone.c_str());
      // the bone's rest rotation relative to its parent (soft-body bones are not animated)
      if (state.bone && group.regions[r].parentAxes)
        state.axes = scene::Get<Mat3>(state.bone + engine::av::kLocalRotate).Transposed();
      actor.regions.push_back(state);
    }
  }
  actor.weapon.bone = scene::Find(actor.root, kWeaponBone);
}

struct Candidate {
  uintptr_t ref;
  float distance;
  bool player;
};

std::vector<Candidate> Candidates() {
  using scene::Get;
  std::vector<Candidate> out;
  const uintptr_t player = Get<uintptr_t>(engine::kPlayerSingleton);
  if (!player) return out;
  const Vec3 origin = Get<Vec3>(player + engine::refr::kPosition);
  // the third-person body is not drawn in first person, shadow included
  if (Get<uint8_t>(player + engine::kPlayerIsThirdPerson)) out.push_back({player, 0, true});
  uintptr_t node = engine::kHighActors;
  for (int i = 0; node && i < kMaxHighActors; ++i) {
    const uintptr_t ref = Get<uintptr_t>(node);
    node = Get<uintptr_t>(node + sizeof(uintptr_t));
    if (!ref || ref == player) continue;
    const float distance = Length(Get<Vec3>(ref + engine::refr::kPosition) - origin);
    if (distance <= g_settings.maxDistance) out.push_back({ref, distance, false});
  }
  std::sort(out.begin(), out.end(),
            [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
  if (int(out.size()) > g_settings.maxActors) out.resize(std::max(g_settings.maxActors, 0));
  return out;
}

ActorState* Track(const Candidate& candidate) {
  using scene::Get;
  const uint32_t refId = Get<uint32_t>(candidate.ref + engine::form::kRefId);
  const uintptr_t base = Get<uintptr_t>(candidate.ref + engine::refr::kBaseForm);
  const uint8_t baseType = Get<uint8_t>(base + engine::form::kType);
  if (baseType != engine::form::kTypeNpc && baseType != engine::form::kTypeCreature) return nullptr;
  const std::string skeleton = SkeletonOf(base);
  const int profile = MatchProfile(g_profiles, skeleton);
  if (profile < 0) {
    NoteUnmatched(skeleton, base, candidate.distance);
    return nullptr;
  }
  const uintptr_t renderState = Get<uintptr_t>(candidate.ref + engine::refr::kRenderState);
  const uintptr_t root = renderState ? Get<uintptr_t>(renderState + engine::refr::kRenderStateRoot) : 0;
  if (!root) return nullptr;

  auto found = std::find_if(g_actors.begin(), g_actors.end(),
                            [&](const ActorState& a) { return a.refId == refId; });
  if (found == g_actors.end()) {
    g_actors.emplace_back();
    found = g_actors.end() - 1;
    found->refId = refId;
  }
  ActorState& actor = *found;
  actor.ref = candidate.ref;
  actor.player = candidate.player;
  actor.distance = candidate.distance;
  actor.seenFrame = g_frame;
  if (actor.root != root || g_boundVersion != g_profileVersion || actor.profile != profile) {
    actor.profile = profile;
    actor.skeleton = skeleton;
    if (actor.root != root) {
      Drop(actor);
      actor.root = root;
      scene::Hold(root);
      actor.name = baseType == engine::form::kTypeNpc || baseType == engine::form::kTypeCreature
                       ? scene::String(Get<uintptr_t>(base + engine::actorBase::kFullName))
                       : std::string();
      actor.female = baseType == engine::form::kTypeNpc &&
                     (Get<uint32_t>(base + engine::actorBase::kFlags) &
                      engine::actorBase::kFlagFemale) != 0;
    }
    Bind(actor);
    ScanMeshes(actor);
  } else if (g_frame - actor.meshScanFrame >= kMeshRescanFrames ||
             SceneSignature(actor.root) != actor.sceneSignature) {
    ScanMeshes(actor);
    ++g_rescans;
  }
  return &actor;
}

}  // namespace

std::vector<Profile>& Profiles() { return g_profiles; }

const RegionDef* FindDef(int profile, int group, int region) {
  if (profile < 0 || profile >= int(g_profiles.size())) return nullptr;
  const Profile& p = g_profiles[size_t(profile)];
  if (group < 0 || group >= int(p.groups.size())) return nullptr;
  const GroupDef& g = p.groups[size_t(group)];
  return region >= 0 && region < int(g.regions.size()) ? &g.regions[size_t(region)] : nullptr;
}
const RegionDef* FindDef(const ActorState& actor, const RegionState& region) {
  return FindDef(actor.profile, region.group, region.region);
}
const std::vector<UnmatchedSkeleton>& Unmatched() { return g_unmatched; }
Settings& ActiveSettings() { return g_settings; }
void ProfileChanged() { ++g_profileVersion; }
const std::vector<ActorState>& Actors() { return g_actors; }
const Stats& LastStats() { return g_stats; }

void Update() {
  g_mainThread = GetCurrentThreadId();
  LARGE_INTEGER start, end, frequency;
  QueryPerformanceCounter(&start);
  ++g_frame;
  Stats stats;
  g_rescans = 0;
  const float gameSeconds = scene::Get<float>(engine::kSecondsPassed);
  stats.seconds = std::isfinite(gameSeconds) ? std::max(gameSeconds, 0.0f) * g_settings.timeScale : 0;

  // While a game menu is open nothing moves (the game's frame time is 0 then too), but the
  // state is kept: the Pip-Boy must not reset every region.
  if (g_settings.enabled && engine::GameMenuOpen())
    for (ActorState& actor : g_actors) actor.seenFrame = g_frame;
  if (!g_settings.enabled) deform::ClearRecords();
  if (g_settings.enabled && !engine::GameMenuOpen()) {
    std::vector<deform::Record>& records = deform::BeginRecords();
    const std::vector<Candidate> candidates = Candidates();
    g_unmatched.clear();
    for (const Candidate& candidate : candidates) {
      ActorState* actor = Track(candidate);
      if (!actor) continue;
      ++stats.actors;
      for (RegionState& region : actor->regions) {
        if (!region.bone) continue;
        const RegionDef& def =
            g_profiles[size_t(actor->profile)].groups[size_t(region.group)].regions[size_t(region.region)];
        region.boneWorld = WorldTransform(region.bone);
        region.restWorld = region.boneWorld.Apply(region.axes * def.shape.centre);
        if (!def.simulate) {  // shape only
          soft::Reset(region.particle);
          region.lastStep = {};
          region.localOffset = {};
          ++stats.regions;
          continue;
        }
        region.lastStep = soft::Step(region.particle, def.dynamics, region.restWorld,
                                     region.boneWorld.rotate, stats.seconds);
        region.localOffset = soft::LocalOffset(region.particle, region.boneWorld.rotate,
                                               region.boneWorld.scale);
        ++stats.regions;
        stats.substeps += region.lastStep.substeps;
        stats.resets += region.lastStep.reset;
      }
      BuildRecords(*actor, records, stats);
      if (!g_noWeapon) UpdateWeapon(*actor, stats.seconds);
    }
    g_boundVersion = g_profileVersion;
    deform::CommitRecords();
    deform::CountCulled(uint32_t(stats.culled));
    stats.rescans = g_rescans;
  }
  // actors no longer simulated give everything back
  for (auto it = g_actors.begin(); it != g_actors.end();) {
    if (it->seenFrame == g_frame && g_settings.enabled) {
      ++it;
      continue;
    }
    Drop(*it);
    it = g_actors.erase(it);
  }
  QueryPerformanceCounter(&end);
  QueryPerformanceFrequency(&frequency);
  stats.cpuMicroseconds = float(double(end.QuadPart - start.QuadPart) * 1e6 / double(frequency.QuadPart));
  g_stats = stats;
}

void AfterGameUpdate() {
  ++g_beginScenes;
  const DWORD thread = GetCurrentThreadId();
  static uint32_t logged = 0;
  if (logged < 3 && g_beginScenes == 1) {
    ++logged;
    PHYS_LOG("world: first BeginScene of the frame on thread %lu (main loop thread %lu)", thread,
             g_mainThread);
  }
  if (g_appliedThisFrame) return;
  g_appliedThisFrame = true;
  g_cameraValid = scene::CameraRows(g_cameraRows);
  // the engine's node update is only safe on the thread that runs the game's update
  if (thread != g_mainThread) return;
  for (ActorState& actor : g_actors) {
    WeaponState& weapon = actor.weapon;
    if (!weapon.swinging || !weapon.node) continue;
    // If the game has re-applied the model's local rotation, that is this frame's rest. If our
    // previous write is still there bit for bit, it did not: keep the remembered rest.
    const Mat3 current = scene::Get<Mat3>(weapon.node + engine::av::kLocalRotate);
    weapon.gameResets = std::memcmp(&current, &weapon.written, sizeof current) != 0;
    if (weapon.gameResets)
      weapon.restRotation = current;
    else
      ++weapon.keptFrames;
    weapon.written = weapon.swing * weapon.restRotation;
    scene::SafeWrite(weapon.node + engine::av::kLocalRotate, &weapon.written, sizeof weapon.written);
    scene::PropagateWorld(weapon.node);
  }
}

bool FrameCamera(float rows[3][4]) {
  if (!g_cameraValid) return scene::CameraRows(rows);
  std::memcpy(rows, g_cameraRows, sizeof g_cameraRows);
  return true;
}

void FrameEnd() {
  static uint32_t frames = 0;
  if (++frames % 600 == 0) PHYS_LOG("world: %u BeginScene calls in the last frame", g_beginScenes);
  g_beginScenes = 0;
  g_appliedThisFrame = false;
}

void Forget() {
  deform::ClearRecords();
  for (ActorState& actor : g_actors) Drop(actor);
  g_actors.clear();
  PHYS_LOG("world: state cleared");
}

void Kick(uint32_t refId, const Vec3& velocity) {
  for (ActorState& actor : g_actors) {
    if (refId && actor.refId != refId) continue;
    for (RegionState& region : actor.regions) {
      // Verlet carries velocity in the previous position
      const float step = region.particle.lastStep > 0 ? region.particle.lastStep : 1.0f / 240;
      region.particle.previous -= velocity * step;
    }
    const float step = actor.weapon.particle.lastStep > 0 ? actor.weapon.particle.lastStep : 1.0f / 240;
    actor.weapon.particle.previous -= velocity * step;
  }
}

void ForceWeaponSwing(float degrees) { g_forcedSwing = degrees; }

bool CheckWeaponPropagation(WeaponCheck& check) {
  auto angle = [](const Mat3& a, const Mat3& b) {
    const Mat3 d = a * b.Transposed();
    const float cosine = std::clamp((d.m[0][0] + d.m[1][1] + d.m[2][2] - 1) * 0.5f, -1.0f, 1.0f);
    return std::acos(cosine) * kDegrees;
  };
  for (const ActorState& actor : g_actors) {
    if (!actor.player || !actor.weapon.node || !actor.weapon.bone) continue;
    const Mat3 parent = WorldTransform(actor.weapon.bone).rotate;
    const Mat3 local = scene::Get<Mat3>(actor.weapon.node + engine::av::kLocalRotate);
    const Mat3 world = WorldTransform(actor.weapon.node).rotate;
    check.localVsWritten = angle(local, actor.weapon.written);
    check.worldVsLocal = angle(world, parent * local);
    check.worldVsRest = angle(world, parent * actor.weapon.restRotation);
    return true;
  }
  return false;
}

}  // namespace phys::world
