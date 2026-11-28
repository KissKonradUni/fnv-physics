// Snapshot of the loaded actors (player first, then the high-process list): identity,
// skeleton, the bones the physics uses and which of them each skinned mesh is weighted to.
// Built on the main thread through guarded reads (src/scene.h); plain data afterwards.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "src/scene.h"

namespace phys::actors {

// Bones the reports look for (the physics' candidate anchors and attachment points).
inline constexpr const char* kBones[] = {
    "Bip01 Pelvis",   "Bip01 Spine",     "Bip01 Spine1",    "Bip01 Spine2", "breast.L",
    "breast.R",       "Bip01 L Buttock", "Bip01 R Buttock", "Weapon",       "Bip01 Weapon2",
    "Bip01 LPauldron", "Bip01 RPauldron"};
inline constexpr size_t kBoneCount = sizeof(kBones) / sizeof(kBones[0]);

struct Bone {
  uintptr_t node = 0;  // 0: missing
  std::string parent;
  scene::Vec3 local, world;
  Mat3 localRotate;
  std::vector<std::string> children;  // "name (class)"
};

struct Mesh {
  std::string name, className;
  uint32_t skinBones = 0;
  uint32_t weightedMask = 0;  // bit i: weighted to kBones[i]
};

struct Actor {
  uintptr_t ref = 0, root = 0;
  uint32_t refId = 0, baseId = 0;
  uint8_t baseType = 0;
  bool player = false, female = false, npc = false;
  std::string name, skeleton;  // skeleton: base form model path (empty for NPCs: default)
  float distance = 0;
  Bone bones[kBoneCount];
  std::vector<Mesh> meshes;
};

struct Snapshot {
  uintptr_t player = 0;
  bool thirdPerson = false;
  std::vector<Actor> actors;
};

Snapshot Take();

}  // namespace phys::actors
