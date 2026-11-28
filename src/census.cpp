#include "src/census.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "src/engine.h"
#include "src/log.h"
#include "src/patch.h"
#include "src/scene.h"
#include "src/sm3.h"

namespace phys::census {
namespace {

// What the patcher makes of a shader (DESIGN.md §5): the census runs it again on the game's
// stream, so the report shows the real outcome, frame and slot use of the loop patch.
struct PatchRecord {
  patch::Outcome outcome = patch::Outcome::kUnparsed;
  patch::Frame frame = patch::Frame::kPosition;
  int newTemps = 0;
  uint32_t slotsAfter = 0;  // instruction slots of the patched stream
  bool device = false;      // the device took the patched stream (the hook's report)
};

struct ShaderRecord {
  uint64_t hash = 0;
  sm3::Info info;
  PatchRecord patch;
  uint64_t sets = 0, draws = 0;
};

std::mutex g_lock;  // shader creation may come from loader threads
std::vector<ShaderRecord> g_shaders;
std::unordered_map<IDirect3DVertexShader9*, size_t> g_byPointer;
constexpr size_t kNoShader = SIZE_MAX;
size_t g_current = kNoShader;  // index into g_shaders (a pointer would dangle on growth)

// --- Draw identity window ---
uint32_t g_framesLeft = 0;
bool g_windowRan = false;
struct DrawCounts {
  uint64_t draws = 0, skinnedShaderDraws = 0, noPass = 0, noGeometry = 0, noSkin = 0,
           withSkin = 0, withActor = 0;
} g_counts;
struct GeometryRecord {
  std::string name, ownerName;
  uint32_t ownerRefId = 0, ownerType = 0, bones = 0, draws = 0;
  std::string anchors;  // which of the interesting bones the skin lists
};
std::map<uintptr_t, GeometryRecord> g_geometries;
std::map<std::string, uint32_t> g_unskinned;  // "name (class)" -> draws

constexpr const char* kInterestingBones[] = {"Bip01 Pelvis",    "Bip01 Spine",
                                             "Bip01 Spine1",    "Bip01 Spine2",
                                             "breast.L",        "breast.R",
                                             "Bip01 L Buttock", "Bip01 R Buttock"};

GeometryRecord Describe(uintptr_t geometry) {
  GeometryRecord record;
  record.name = scene::Name(geometry);
  const std::vector<uintptr_t> bones = scene::SkinBones(geometry);
  record.bones = uint32_t(bones.size());
  for (const char* wanted : kInterestingBones)
    for (uintptr_t bone : bones)
      if (bone && scene::Name(bone) == wanted) {
        if (!record.anchors.empty()) record.anchors += ", ";
        record.anchors += wanted;
        break;
      }
  if (const uintptr_t ref = scene::OwnerReference(geometry)) {
    record.ownerRefId = scene::Get<uint32_t>(ref + engine::form::kRefId);
    record.ownerType = scene::Get<uint8_t>(ref + engine::form::kType);
    const uintptr_t base = scene::Get<uintptr_t>(ref + engine::refr::kBaseForm);
    const uint8_t baseType = scene::Get<uint8_t>(base + engine::form::kType);
    if (baseType == engine::form::kTypeNpc || baseType == engine::form::kTypeCreature)
      record.ownerName = scene::String(scene::Get<uintptr_t>(base + engine::actorBase::kFullName));
  }
  return record;
}

}  // namespace

void OnShaderCreated(IDirect3DVertexShader9* shader, const uint32_t* tokens, int ellipsoids) {
  ShaderRecord record;
  record.info = sm3::Parse(tokens);
  record.hash = record.info.tokens ? sm3::Hash(tokens, record.info.tokens) : 0;
  const patch::Result result = patch::Patch(tokens);
  record.patch.outcome = result.outcome;
  record.patch.frame = result.frame;
  record.patch.newTemps = result.newTemps;
  if (result.outcome == patch::Outcome::kPatched)
    record.patch.slotsAfter = sm3::Parse(result.tokens.data()).slots;
  record.patch.device = ellipsoids > 0;
  std::lock_guard guard(g_lock);
  g_byPointer[shader] = g_shaders.size();
  g_shaders.push_back(std::move(record));
}

void OnShaderSet(IDirect3DVertexShader9* shader) {
  std::lock_guard guard(g_lock);
  const auto found = g_byPointer.find(shader);
  g_current = found == g_byPointer.end() ? kNoShader : found->second;
  if (g_current != kNoShader) ++g_shaders[g_current].sets;
}

void OnDraw(uint32_t) {
  std::lock_guard guard(g_lock);
  ShaderRecord* current = g_current == kNoShader ? nullptr : &g_shaders[g_current];
  if (current) ++current->draws;
  if (!g_framesLeft) return;
  ++g_counts.draws;
  if (!current || !current->info.Skinned()) return;
  ++g_counts.skinnedShaderDraws;
  const uintptr_t pass = scene::Get<uintptr_t>(engine::kCurrentRenderPass);
  if (!pass) return void(++g_counts.noPass);
  const uintptr_t geometry = scene::Get<uintptr_t>(pass + engine::kRenderPassGeometry);
  if (!geometry) return void(++g_counts.noGeometry);
  if (!scene::Get<uintptr_t>(geometry + engine::geometry::kSkinInstance)) {
    ++g_unskinned[scene::Name(geometry) + " (" + scene::ClassName(geometry) + ")"];
    return void(++g_counts.noSkin);
  }
  ++g_counts.withSkin;
  auto found = g_geometries.find(geometry);
  if (found == g_geometries.end()) found = g_geometries.emplace(geometry, Describe(geometry)).first;
  ++found->second.draws;
  if (found->second.ownerRefId) ++g_counts.withActor;
}

void StartDraws(uint32_t frames) {
  std::lock_guard guard(g_lock);
  g_counts = {};
  g_geometries.clear();
  g_unskinned.clear();
  g_framesLeft = frames;
  g_windowRan = true;
}

bool DrawsDone() { return g_windowRan && g_framesLeft == 0; }

void OnPresent() {
  if (g_framesLeft) --g_framesLeft;
}

bool WriteShaders(const std::string& path) {
  std::lock_guard guard(g_lock);
  FILE* file = std::fopen(path.c_str(), "w");
  if (!file) return false;
  std::fprintf(file,
               "# vertex shaders created by the game, and what the loop patch makes of them: "
               "outcome, corrected frame, temporaries added, slots after, slots left, whether "
               "the device took it (up to %d ellipsoids per draw)\n",
               patch::kMaxEllipsoids);
  std::fprintf(file,
               "hash\tversion\ttokens\tinstr\tslots\tmax_temp\tmax_const\tdef_const\trel_const"
               "\trel_base\tmax_int\tmax_bool\tflow\tskinned\tpos_input\tpatch\tframe"
               "\tnew_temps\tslots_after\tslots_left\tdevice\tsets\tdraws\n");
  int skinned = 0, skinned20 = 0, patched = 0, accepted = 0, highestConst = -1;
  int frames[patch::kFrames] = {};
  int lowestLeft = 1 << 30;
  for (const ShaderRecord& record : g_shaders) {
    const sm3::Info& info = record.info;
    if (!info.ok || !info.vertex) {
      std::fprintf(file, "%016llx\tunparsed: %s\n", static_cast<unsigned long long>(record.hash),
                   info.error.c_str());
      continue;
    }
    const bool sm30 = info.major >= 3;
    const PatchRecord& p = record.patch;
    const bool isPatched = p.outcome == patch::Outcome::kPatched;
    const uint32_t slotLimit = sm30 ? patch::kSlots30 : patch::kSlots20;
    const int left = isPatched ? int(slotLimit) - int(p.slotsAfter) : 0;
    std::fprintf(file,
                 "%016llx\tvs_%u_%u\t%zu\t%u\t%u\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\t%s"
                 "\t%d\t%u\t%d\t%d\t%llu\t%llu\n",
                 static_cast<unsigned long long>(record.hash), info.major, info.minor,
                 info.tokens, info.instructions, info.slots, info.maxTemp, info.maxConst,
                 info.maxDefConst, int(info.relativeConst), info.minRelativeBase,
                 info.maxConstInt, info.maxConstBool, int(info.flowControl), int(info.Skinned()),
                 info.PositionInput(), patch::Describe(p.outcome),
                 isPatched ? patch::Describe(p.frame) : "-", p.newTemps, p.slotsAfter, left,
                 int(p.device), static_cast<unsigned long long>(record.sets),
                 static_cast<unsigned long long>(record.draws));
    if (info.Skinned()) {
      ++skinned;
      if (!sm30) ++skinned20;
      highestConst = std::max(highestConst, info.maxConst);
    }
    if (isPatched) {
      ++patched;
      if (p.device) ++accepted;
      ++frames[int(p.frame)];
      lowestLeft = std::min(lowestLeft, left);
    }
  }
  using patch::Frame;
  std::fprintf(file,
               "# summary: %zu vertex shaders, %d skinned (%d vs_2_x), highest constant read by "
               "a skinned shader c%d; %d patched (%d taken by the device): %d tangent frame, %d "
               "orthogonal tangents, %d normal, %d position only; fewest slots left %d\n",
               g_shaders.size(), skinned, skinned20, highestConst, patched, accepted,
               frames[int(Frame::kTangentFrame)], frames[int(Frame::kOrthogonalTangents)],
               frames[int(Frame::kNormal)], frames[int(Frame::kPosition)],
               patched ? lowestLeft : 0);
  std::fclose(file);
  PHYS_LOG("census: %zu vertex shaders, %d skinned (%d vs_2_x), highest constant c%d, %d "
           "patched (%d taken), fewest slots left %d",
           g_shaders.size(), skinned, skinned20, highestConst, patched, accepted,
           patched ? lowestLeft : 0);
  return true;
}

bool WriteDraws(const std::string& path) {
  std::lock_guard guard(g_lock);
  FILE* file = std::fopen(path.c_str(), "w");
  if (!file) return false;
  const DrawCounts& c = g_counts;
  std::fprintf(file,
               "draws %llu\nskinned-shader draws %llu\n  no render pass %llu\n  pass without "
               "geometry %llu\n  geometry without skin %llu\n  skinned geometry %llu\n  of which "
               "owned by a reference %llu\nunique skinned geometries %zu\n\n",
               static_cast<unsigned long long>(c.draws),
               static_cast<unsigned long long>(c.skinnedShaderDraws),
               static_cast<unsigned long long>(c.noPass),
               static_cast<unsigned long long>(c.noGeometry),
               static_cast<unsigned long long>(c.noSkin),
               static_cast<unsigned long long>(c.withSkin),
               static_cast<unsigned long long>(c.withActor), g_geometries.size());
  std::fprintf(file, "geometry\tdraws\tbones\towner\towner_type\towner_name\tinteresting bones\n");
  for (const auto& [pointer, record] : g_geometries)
    std::fprintf(file, "%s\t%u\t%u\t%08X\t%02X\t%s\t%s\n", record.name.c_str(), record.draws,
                 record.bones, record.ownerRefId, record.ownerType, record.ownerName.c_str(),
                 record.anchors.c_str());
  std::fprintf(file, "\nskinned shader, geometry without skin\tdraws\n");
  for (const auto& [name, draws] : g_unskinned) std::fprintf(file, "%s\t%u\n", name.c_str(), draws);
  std::fclose(file);
  PHYS_LOG("census: draws %llu, skinned-shader %llu, skinned geometry %llu, owned %llu, "
           "%zu geometries",
           static_cast<unsigned long long>(c.draws),
           static_cast<unsigned long long>(c.skinnedShaderDraws),
           static_cast<unsigned long long>(c.withSkin),
           static_cast<unsigned long long>(c.withActor), g_geometries.size());
  return true;
}

}  // namespace phys::census
