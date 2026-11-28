#include "src/actors.h"

#include <cmath>

#include "src/engine.h"

namespace phys::actors {
namespace {

constexpr int kMaxHighActors = 256;  // a longer list means a broken pointer chain

Actor Read(uintptr_t ref, const scene::Vec3& playerPosition) {
  using scene::Get;
  Actor actor;
  actor.ref = ref;
  actor.refId = Get<uint32_t>(ref + engine::form::kRefId);
  const uintptr_t base = Get<uintptr_t>(ref + engine::refr::kBaseForm);
  actor.baseId = Get<uint32_t>(base + engine::form::kRefId);
  actor.baseType = Get<uint8_t>(base + engine::form::kType);
  actor.npc = actor.baseType == engine::form::kTypeNpc;
  if (actor.npc || actor.baseType == engine::form::kTypeCreature) {
    actor.name = scene::String(Get<uintptr_t>(base + engine::actorBase::kFullName));
    actor.skeleton = scene::String(Get<uintptr_t>(base + engine::actorBase::kModelPath));
  }
  actor.female = actor.npc && (Get<uint32_t>(base + engine::actorBase::kFlags) &
                               engine::actorBase::kFlagFemale) != 0;
  const scene::Vec3 position = Get<scene::Vec3>(ref + engine::refr::kPosition);
  const float dx = position.x - playerPosition.x, dy = position.y - playerPosition.y,
              dz = position.z - playerPosition.z;
  actor.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
  const uintptr_t renderState = Get<uintptr_t>(ref + engine::refr::kRenderState);
  actor.root = renderState ? Get<uintptr_t>(renderState + engine::refr::kRenderStateRoot) : 0;
  if (!actor.root) return actor;

  for (size_t i = 0; i < kBoneCount; ++i) {
    Bone& bone = actor.bones[i];
    bone.node = scene::Find(actor.root, kBones[i]);
    if (!bone.node) continue;
    bone.parent = scene::Name(Get<uintptr_t>(bone.node + engine::av::kParent));
    bone.local = scene::LocalTranslate(bone.node);
    bone.localRotate = Get<Mat3>(bone.node + engine::av::kLocalRotate);
    bone.world = scene::WorldTranslate(bone.node);
    if (scene::IsNode(bone.node))
      for (uintptr_t child : scene::Children(bone.node))
        bone.children.push_back(scene::Name(child) + " (" + scene::ClassName(child) + ")");
  }
  for (uintptr_t geometry : scene::SkinnedGeometries(actor.root)) {
    Mesh mesh;
    mesh.name = scene::Name(geometry);
    mesh.className = scene::ClassName(geometry);
    const std::vector<uintptr_t> bones = scene::SkinBones(geometry);
    mesh.skinBones = uint32_t(bones.size());
    for (size_t i = 0; i < kBoneCount; ++i)
      for (uintptr_t bone : bones)
        if (bone && bone == actor.bones[i].node) mesh.weightedMask |= 1u << i;
    actor.meshes.push_back(std::move(mesh));
  }
  return actor;
}

}  // namespace

Snapshot Take() {
  using scene::Get;
  Snapshot snapshot;
  snapshot.player = Get<uintptr_t>(engine::kPlayerSingleton);
  if (!snapshot.player) return snapshot;
  snapshot.thirdPerson = Get<uint8_t>(snapshot.player + engine::kPlayerIsThirdPerson) != 0;
  const scene::Vec3 playerPosition = Get<scene::Vec3>(snapshot.player + engine::refr::kPosition);
  snapshot.actors.push_back(Read(snapshot.player, playerPosition));
  snapshot.actors.back().player = true;
  // tList<Actor>: {Actor* data, node* next}, the first node inline
  uintptr_t node = engine::kHighActors;
  for (int i = 0; node && i < kMaxHighActors; ++i) {
    const uintptr_t ref = Get<uintptr_t>(node);
    if (ref && ref != snapshot.player) snapshot.actors.push_back(Read(ref, playerPosition));
    node = Get<uintptr_t>(node + sizeof(uintptr_t));
  }
  return snapshot;
}

}  // namespace phys::actors
