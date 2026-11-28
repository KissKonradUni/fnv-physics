#include "src/report.h"

#include <cmath>
#include <cstdio>
#include <vector>

#include "src/engine.h"
#include "src/log.h"
#include "src/scene.h"

namespace phys::report {
namespace {

constexpr const char* kBones[] = {
    "Bip01 Pelvis",   "Bip01 Spine",     "Bip01 Spine1",    "Bip01 Spine2", "breast.L",
    "breast.R",       "Bip01 L Buttock", "Bip01 R Buttock", "Weapon",       "Bip01 Weapon2",
    "Bip01 LPauldron", "Bip01 RPauldron"};
constexpr int kMaxHighActors = 256;  // a longer list means a broken pointer chain

void Actor(FILE* file, uintptr_t actor, const scene::Vec3& playerPosition) {
  using scene::Get;
  const uint32_t refId = Get<uint32_t>(actor + engine::form::kRefId);
  const uintptr_t base = Get<uintptr_t>(actor + engine::refr::kBaseForm);
  const uint8_t baseType = Get<uint8_t>(base + engine::form::kType);
  const bool actorBase = baseType == engine::form::kTypeNpc || baseType == engine::form::kTypeCreature;
  const std::string name =
      actorBase ? scene::String(Get<uintptr_t>(base + engine::actorBase::kFullName)) : "";
  const std::string model =
      actorBase ? scene::String(Get<uintptr_t>(base + engine::actorBase::kModelPath)) : "";
  const bool female = baseType == engine::form::kTypeNpc &&
                      (Get<uint32_t>(base + engine::actorBase::kFlags) &
                       engine::actorBase::kFlagFemale) != 0;
  const scene::Vec3 position = Get<scene::Vec3>(actor + engine::refr::kPosition);
  const float dx = position.x - playerPosition.x, dy = position.y - playerPosition.y,
              dz = position.z - playerPosition.z;
  const uintptr_t renderState = Get<uintptr_t>(actor + engine::refr::kRenderState);
  const uintptr_t root = Get<uintptr_t>(renderState + engine::refr::kRenderStateRoot);

  std::fprintf(file, "== %08X \"%s\" base %08X type %02X %s, skeleton \"%s\", %.0f units away\n",
               refId, name.c_str(), Get<uint32_t>(base + engine::form::kRefId), baseType,
               baseType == engine::form::kTypeNpc ? (female ? "female" : "male") : "-",
               model.c_str(), std::sqrt(dx * dx + dy * dy + dz * dz));
  if (!root) {
    std::fprintf(file, "   no 3D\n\n");
    return;
  }
  std::fprintf(file, "   root %p \"%s\" (%s)\n", reinterpret_cast<void*>(root),
               scene::Name(root).c_str(), scene::ClassName(root).c_str());
  for (const char* boneName : kBones) {
    const uintptr_t bone = scene::Find(root, boneName);
    if (!bone) {
      std::fprintf(file, "   %-16s missing\n", boneName);
      continue;
    }
    const scene::Vec3 local = scene::LocalTranslate(bone), world = scene::WorldTranslate(bone);
    const uintptr_t parent = Get<uintptr_t>(bone + engine::av::kParent);
    std::fprintf(file, "   %-16s parent \"%s\" local (%.2f %.2f %.2f) world (%.1f %.1f %.1f)",
                 boneName, scene::Name(parent).c_str(), local.x, local.y, local.z, world.x,
                 world.y, world.z);
    if (scene::IsNode(bone)) {
      const std::vector<uintptr_t> children = scene::Children(bone);
      std::fprintf(file, " children %zu", children.size());
      for (uintptr_t child : children)
        std::fprintf(file, " [\"%s\" %s]", scene::Name(child).c_str(),
                     scene::ClassName(child).c_str());
    }
    std::fprintf(file, "\n");
  }
  for (uintptr_t geometry : scene::SkinnedGeometries(root)) {
    const std::vector<uintptr_t> bones = scene::SkinBones(geometry);
    std::fprintf(file, "   mesh \"%s\" (%s), %zu skin bones:", scene::Name(geometry).c_str(),
                 scene::ClassName(geometry).c_str(), bones.size());
    for (const char* boneName : kBones)
      for (uintptr_t bone : bones)
        if (bone && scene::Name(bone) == boneName) {
          std::fprintf(file, " [%s]", boneName);
          break;
        }
    std::fprintf(file, "\n");
  }
  std::fprintf(file, "\n");
}

}  // namespace

bool WriteActors(const std::string& path) {
  using scene::Get;
  FILE* file = std::fopen(path.c_str(), "w");
  if (!file) return false;
  const uintptr_t player = Get<uintptr_t>(engine::kPlayerSingleton);
  const scene::Vec3 playerPosition = Get<scene::Vec3>(player + engine::refr::kPosition);
  std::fprintf(file, "player %p, third person %d\n\n", reinterpret_cast<void*>(player),
               int(Get<uint8_t>(player + engine::kPlayerIsThirdPerson)));
  int count = 0;
  if (player) {
    Actor(file, player, playerPosition);
    ++count;
  }
  // tList<Actor>: {Actor* data, node* next}, the first node inline
  uintptr_t node = engine::kHighActors;
  for (int i = 0; node && i < kMaxHighActors; ++i) {
    const uintptr_t actor = Get<uintptr_t>(node);
    if (actor && actor != player) {
      Actor(file, actor, playerPosition);
      ++count;
    }
    node = Get<uintptr_t>(node + sizeof(uintptr_t));
  }
  std::fclose(file);
  PHYS_LOG("report: %d actors written to %s", count, path.c_str());
  return true;
}

}  // namespace phys::report
