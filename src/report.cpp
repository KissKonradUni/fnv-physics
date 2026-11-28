#include "src/report.h"

#include <cstdio>

#include "src/actors.h"
#include "src/log.h"

namespace phys::report {

bool WriteActors(const std::string& path) {
  FILE* file = std::fopen(path.c_str(), "w");
  if (!file) return false;
  const actors::Snapshot snapshot = actors::Take();
  std::fprintf(file, "player %p, third person %d\n\n", reinterpret_cast<void*>(snapshot.player),
               int(snapshot.thirdPerson));
  for (const actors::Actor& actor : snapshot.actors) {
    std::fprintf(file, "== %08X \"%s\" base %08X type %02X %s, skeleton \"%s\", %.0f units away\n",
                 actor.refId, actor.name.c_str(), actor.baseId, actor.baseType,
                 actor.npc ? (actor.female ? "female" : "male") : "-", actor.skeleton.c_str(),
                 actor.distance);
    if (!actor.root) {
      std::fprintf(file, "   no 3D\n\n");
      continue;
    }
    for (size_t i = 0; i < actors::kBoneCount; ++i) {
      const actors::Bone& bone = actor.bones[i];
      if (!bone.node) {
        std::fprintf(file, "   %-16s missing\n", actors::kBones[i]);
        continue;
      }
      std::fprintf(file, "   %-16s parent \"%s\" local (%.2f %.2f %.2f) world (%.1f %.1f %.1f)",
                   actors::kBones[i], bone.parent.c_str(), bone.local.x, bone.local.y,
                   bone.local.z, bone.world.x, bone.world.y, bone.world.z);
      const Mat3& r = bone.localRotate;
      std::fprintf(file, " rot [%.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f]", r.m[0][0],
                   r.m[0][1], r.m[0][2], r.m[1][0], r.m[1][1], r.m[1][2], r.m[2][0], r.m[2][1],
                   r.m[2][2]);
      if (!bone.children.empty()) {
        std::fprintf(file, " children %zu:", bone.children.size());
        for (const std::string& child : bone.children) std::fprintf(file, " [%s]", child.c_str());
      }
      std::fprintf(file, "\n");
    }
    for (const actors::Mesh& mesh : actor.meshes) {
      std::fprintf(file, "   mesh \"%s\" (%s), %u skin bones:", mesh.name.c_str(),
                   mesh.className.c_str(), mesh.skinBones);
      for (size_t i = 0; i < actors::kBoneCount; ++i)
        if (mesh.weightedMask & (1u << i)) std::fprintf(file, " [%s]", actors::kBones[i]);
      std::fprintf(file, "\n");
    }
    std::fprintf(file, "\n");
  }
  std::fclose(file);
  PHYS_LOG("report: %zu actors written to %s", snapshot.actors.size(), path.c_str());
  return true;
}

}  // namespace phys::report
