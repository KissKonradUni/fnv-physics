// The simulation of the loaded actors (DESIGN.md §3, §4, §6): which actors, which regions,
// the particles, and holstered-weapon sway. Runs on the main thread at xNVSE's main-loop
// message, before the game's update: bone world transforms are the previous frame's, and the
// weapon node's local rotation written here reaches this frame's pose through the engine's own
// update.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "src/math.h"
#include "src/softbody.h"

namespace phys::world {

// --- Profiles (DESIGN.md §6, §8): one per skeleton; the built-in one is for the human skeleton --

enum class Sex : uint8_t { kAny, kFemale, kMale };

struct RegionDef {
  std::string name;
  std::string bone;  // the region's anchor: the shape moves with this bone
  // The shape's centre and rotation are given along the parent bone's axes (still relative to
  // this bone's origin). Mirrored bones such as breast.L/R then share "forward".
  bool parentAxes = true;
  // Off: shape only (inflate / deflate), no particle; the dynamics are ignored.
  bool simulate = true;
  soft::Shape shape;
  soft::Dynamics dynamics;
};

struct GroupDef {
  std::string name;
  bool enabled = true;
  Sex sex = Sex::kAny;
  std::vector<RegionDef> regions;
};

struct WeaponDef {
  bool enabled = true;
  bool melee = true;         // one- and two-handed melee weapons
  bool unarmed = false;      // fist weapons (power fist, brass knuckles): worn on the hand
  bool thrown = false;       // grenades, mines and thrown weapons
  // Weapons whose holster spot is on an arm or hand never swing (owner): the `Weapon` bone's
  // parent chain decides, whatever the weapon type.
  Vec3 tip{0, 25, 0};        // the swinging end, in the weapon model's frame (units)
  float maxAngleDegrees = 10;
  soft::Dynamics dynamics;
};

struct Profile {
  std::string name;      // shown in the menu
  std::string skeleton;  // lower case; NPC base forms with no skeleton path use the default
  std::vector<GroupDef> groups;
  WeaponDef weapon;
};

struct Settings {
  bool enabled = true;
  int maxActors = 16;
  float maxDistance = 4096;  // units from the player
  float timeScale = 1;       // multiplies the game's frame time
};

// The default human skeleton: what NPC base forms without a skeleton path use (M1 census).
inline constexpr char kDefaultSkeleton[] = "characters\\_male\\skeleton.nif";
// The built-in profile for the installed skeleton (src/profile_defaults.cpp).
Profile DefaultProfile();

// Every profile; an actor uses the one for its skeleton (src/profile_edit.h MatchProfile).
std::vector<Profile>& Profiles();
Settings& ActiveSettings();
// The definition of a region state, or null when the profiles changed under it (an editor
// deletion before the next Update rebinds).
const RegionDef* FindDef(int profile, int group, int region);
// Call after changing the profile's structure (adding or removing groups or regions).
void ProfileChanged();

// --- State (read by the menu, the debug view and, from M4, the GPU deformation) ---------------

struct RegionState {
  int group = -1, region = -1;  // indices into the actor's profile
  uintptr_t bone = 0;           // 0: the skeleton has no such bone
  Mat3 axes;                    // parent axes in the bone's frame (identity: bone axes)
  Transform boneWorld;          // this frame
  Vec3 restWorld;               // the region's rigid centre this frame
  Vec3 localOffset;             // in the bone's frame: what deforms meshes
  soft::Particle particle;
  soft::StepInfo lastStep;
};

struct WeaponState {
  uintptr_t bone = 0, node = 0;  // `Weapon` bone; its first child, the weapon model (held)
  uintptr_t checkedNode = 0;     // the model whose weapon type was looked up
  bool allowed = false;          // its type may swing (WeaponDef filters)
  uintptr_t holster = 0;         // the `Weapon` bone's parent when last checked
  bool armHolster = false;       // that parent is an arm or hand bone (or below one)
  std::string holsterName;       // the parent's name, for the menu
  std::string label;             // what the menu shows: weapon form and type
  Mat3 restRotation;             // the local rotation the game gives the model this frame
  Mat3 swing;                    // simulated at the main loop, applied after the game's update
  Mat3 written;                  // the local rotation written this frame
  // Whether the game set the model's local rotation again since our last write. It does for
  // rifles on the back; when it does not, our write is still there and the swing must go on
  // the remembered rest, or it adds up every frame and the weapon spins (owner, side holsters).
  bool gameResets = false;
  uint32_t keptFrames = 0;       // frames our previous write was still in place (diagnostics)
  bool swinging = false;
  float angleDegrees = 0;
  Vec3 pivotWorld, tipWorld;
  soft::Particle particle;
};

// A skinned geometry of a simulated actor and the regions that reach it (DESIGN.md §5): each
// region's bone B resolves to the nearest ancestor-or-self A that the geometry is skinned to.
struct MeshBinding {
  int region = -1;              // index into ActorState::regions
  uintptr_t anchor = 0;         // A, a skin bone of the geometry
  Transform meshFromAnchor;     // A's skin-to-bone, inverted: A's bind frame in mesh space
  std::vector<uintptr_t> chain;  // the nodes below A down to B, top first (empty: A is B)
};

// A bounding sphere in a mesh's bind space.
struct MeshSphere {
  Vec3 centre;
  float radius = 0;
};

struct MeshState {
  uintptr_t geometry = 0;  // held
  std::string name;
  int skinBones = 0;
  // Each skin bone's vertex bounds in mesh space: an ellipsoid that overlaps none of them
  // cannot move a vertex of this mesh and is left out (empty: no culling).
  std::vector<MeshSphere> bounds;
  std::vector<MeshBinding> bindings;
  int active = 0;          // ellipsoids in this frame's record
};

struct ActorState {
  uint32_t refId = 0;
  uintptr_t ref = 0, root = 0;  // root held while cached
  int profile = -1;             // index into Profiles()
  std::string skeleton;         // normalized skeleton path
  std::string name;
  bool female = false, player = false;
  float distance = 0;
  uint32_t seenFrame = 0;
  std::vector<RegionState> regions;
  std::vector<MeshState> meshes;
  uint32_t meshScanFrame = 0;   // when the skinned geometries were last listed
  uint32_t sceneSignature = 0;  // the root's children and grandchildren when last listed
  WeaponState weapon;
};

const std::vector<ActorState>& Actors();
// The definition of one of an actor's regions (null as for FindDef).
const RegionDef* FindDef(const ActorState& actor, const RegionState& region);

// Skeletons of nearby actors that no profile is for (this frame's candidates): what the
// menu offers to make a profile for.
struct UnmatchedSkeleton {
  std::string skeleton;  // normalized
  std::string example;   // the closest such actor's name
  float distance = 0;    // its distance
  int actors = 0;
};
const std::vector<UnmatchedSkeleton>& Unmatched();

struct Stats {
  float seconds = 0;          // simulated frame time
  int actors = 0, regions = 0, substeps = 0, resets = 0;
  int meshes = 0, records = 0, ellipsoids = 0;  // GPU deformation records this frame
  int culled = 0;                                // ellipsoids left out by the bounds test
  int rescans = 0;                               // mesh lists refreshed (equipment changes)
  float cpuMicroseconds = 0;
};
const Stats& LastStats();

// --- Frame ------------------------------------------------------------------------------------

// kMessage_MainGameLoop.
void Update();
// The frame's first BeginScene: the game has set this frame's pose (and re-applied the
// holstered weapon's local transform, which it does every frame), so the swing goes on top
// here and the weapon's world transforms are recomputed before anything is drawn.
void AfterGameUpdate();
// The main camera's world-to-clip rows as they were at the frame's first BeginScene, before
// the first-person model is drawn with its own field of view (for the debug view).
bool FrameCamera(float rows[3][4]);
// kMessage_OnFramePresent: the next BeginScene starts a new frame.
void FrameEnd();
// Loads, exits: restores every weapon node and releases every held object.
void Forget();
// Pushes every region of an actor (0: all actors) by `velocity` units/s (the menu's kick).
void Kick(uint32_t refId, const Vec3& velocity);
// Self-test: forces the player's holstered weapon to this swing (degrees about the model's X
// axis) instead of simulating; NaN returns to simulation.
void ForceWeaponSwing(float degrees);
// Self-test, called after the game's update (at frame present): for the player's swinging
// weapon, the angles between what we wrote and what the engine holds now.
struct WeaponCheck {
  float localVsWritten = 0;     // the game rewrote our local rotation when > 0
  float worldVsLocal = 0;       // the engine's world rotation vs bone world × current local
  float worldVsRest = 0;        // how far the drawn model is turned from its rest pose
};
bool CheckWeaponPropagation(WeaponCheck& check);

}  // namespace phys::world
