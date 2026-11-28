#include "src/deform.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "src/d3d9_hooks.h"
#include "src/engine.h"
#include "src/log.h"
#include "src/scene.h"
#include "src/sm3.h"

namespace phys::deform {
namespace {

// --- Shader table -----------------------------------------------------------------------------
// Shader pointer -> patch::Frame + 1 (0: unpatched), written at creation (any thread, rarely) and
// read at every SetVertexShader (main thread, thousands per frame) without a lock. Open
// addressing, never shrinking: a pointer reused by a new shader is overwritten by that shader's
// creation, so a stale entry cannot outlive its address. When the table is full, new shaders
// are created unpatched. A stale "patched" entry would only cause harmless uploads.
constexpr size_t kTableSize = 8192;  // 467 vertex shaders at start (M1), more after refreshes
std::atomic<uintptr_t> g_keys[kTableSize];
std::atomic<int8_t> g_caps[kTableSize];
std::mutex g_insertLock;
std::atomic<int> g_entries{0};

size_t SlotOf(uintptr_t key) { return (key >> 4) * 2654435761u % kTableSize; }

int CapOf(uintptr_t key) {
  for (size_t i = SlotOf(key), probes = 0; probes < kTableSize; ++probes, i = (i + 1) % kTableSize) {
    const uintptr_t stored = g_keys[i].load(std::memory_order_acquire);
    if (stored == key) return g_caps[i].load(std::memory_order_relaxed);
    if (!stored) return 0;
  }
  return 0;
}

bool Insert(uintptr_t key, int cap) {
  std::lock_guard guard(g_insertLock);
  for (size_t i = SlotOf(key), probes = 0; probes < kTableSize; ++probes, i = (i + 1) % kTableSize) {
    const uintptr_t stored = g_keys[i].load(std::memory_order_relaxed);
    if (stored == key) {
      g_caps[i].store(int8_t(cap), std::memory_order_relaxed);
      return true;
    }
    if (!stored) {
      // keep the table at most half full so probes stay short
      if (g_entries.load() >= int(kTableSize / 2)) return false;
      g_caps[i].store(int8_t(cap), std::memory_order_relaxed);
      g_keys[i].store(key, std::memory_order_release);
      ++g_entries;
      return true;
    }
  }
  return false;
}

const bool g_patching = [] {
  char value[8] = {};
  return !(GetEnvironmentVariableA("FNV_PHYSICS_PATCH", value, sizeof value) && value[0] == '0');
}();

Settings g_settings;

// Patched shader -> its original bytecode and, once needed, the unpatched shader. Kept for the
// whole run (the game never says when it releases a shader; a refresh leaks a few small ones).
struct Original {
  std::vector<uint32_t> tokens;
  IDirect3DVertexShader9* shader = nullptr;
  bool failed = false;
};
std::mutex g_originalsLock;
std::unordered_map<IDirect3DVertexShader9*, Original> g_originals;
std::mutex g_statsLock;  // creation counters may be bumped from loader threads
Stats g_stats, g_frameStats;

// --- Per-frame state (main thread) -------------------------------------------------------------
int g_currentCap = 0;
std::vector<Record> g_records, g_building;
struct IndexEntry {
  uintptr_t geometry;
  uint32_t record;
};
std::vector<IndexEntry> g_index;  // sorted by geometry
uint32_t g_generation = 1;        // bumped by every commit

// What the device holds in our range: the record uploaded (null: zeros) from which commit,
// for how many ellipsoids. Unknown after a reset or a foreign write.
// What the device holds: the ellipsoid registers of which record from which commit, and the
// loop count in i0. Unknown after a reset or someone else's write.
struct Uploaded {
  const Record* record = nullptr;
  uint32_t generation = 0;
  bool floatsKnown = false;
  int loopCount = 0;
  bool loopKnown = false;
} g_uploaded;

const Record* Find(uintptr_t geometry) {
  const auto found = std::lower_bound(
      g_index.begin(), g_index.end(), geometry,
      [](const IndexEntry& entry, uintptr_t key) { return entry.geometry < key; });
  return found != g_index.end() && found->geometry == geometry ? &g_records[found->record] : nullptr;
}

}  // namespace

std::vector<Record>& BeginRecords() {
  g_building.clear();
  return g_building;
}

void CommitRecords() {
  g_records.swap(g_building);
  g_index.clear();
  for (uint32_t i = 0; i < g_records.size(); ++i) g_index.push_back({g_records[i].geometry, i});
  std::sort(g_index.begin(), g_index.end(),
            [](const IndexEntry& a, const IndexEntry& b) { return a.geometry < b.geometry; });
  ++g_generation;
  g_frameStats.records = uint32_t(g_records.size());
  uint32_t ellipsoids = 0;
  for (const Record& record : g_records) ellipsoids += uint32_t(record.count);
  g_frameStats.ellipsoids = ellipsoids;
}

void ClearRecords() {
  BeginRecords();
  CommitRecords();
}

Settings& ActiveSettings() { return g_settings; }
bool PatchingEnabled() { return g_patching; }

const Stats& LastStats() { return g_stats; }

void FrameEnd() {
  std::lock_guard guard(g_statsLock);
  g_stats.patchedDraws = g_frameStats.patchedDraws;
  g_stats.recordDraws = g_frameStats.recordDraws;
  g_stats.uploads = g_frameStats.uploads;
  g_stats.foreignWrites += g_frameStats.foreignWrites;
  g_stats.conflictingWrites += g_frameStats.conflictingWrites;
  g_stats.records = g_frameStats.records;
  g_stats.ellipsoids = g_frameStats.ellipsoids;
  g_stats.originalsBound = g_frameStats.originalsBound;
  g_stats.countUploads = g_frameStats.countUploads;
  g_stats.foreignIntegerWrites += g_frameStats.foreignIntegerWrites;
  g_stats.culled = g_frameStats.culled;
  std::memcpy(g_stats.recordDrawsByFrame, g_frameStats.recordDrawsByFrame, sizeof g_stats.recordDrawsByFrame);
  std::memset(g_frameStats.recordDrawsByFrame, 0, sizeof g_frameStats.recordDrawsByFrame);
  g_frameStats.originalsBound = g_frameStats.countUploads = g_frameStats.foreignIntegerWrites = 0;
  g_frameStats.culled = 0;
  g_frameStats.patchedDraws = g_frameStats.recordDraws = g_frameStats.uploads = 0;
  g_frameStats.foreignWrites = g_frameStats.conflictingWrites = 0;
}

// The frame of the stream PatchShader returned last on this thread: creation runs PatchShader,
// the device, then OnShaderCreated on the same thread.
thread_local int t_lastFrame = 0;

int PatchShader(const uint32_t* tokens, std::vector<uint32_t>& out) {
  patch::Result result = patch::Patch(tokens);
  {
    std::lock_guard guard(g_statsLock);
    ++g_stats.outcomes[int(result.outcome)];
    const sm3::Info info = sm3::Parse(tokens);
    if (info.ok && info.vertex && info.Skinned()) {
      g_stats.withNormal += info.Declares(sm3::kNormal);
      g_stats.withTangent += info.Declares(sm3::kTangent);
      g_stats.withBinormal += info.Declares(sm3::kBinormal);
      const int temps = info.major >= 3 ? patch::kTemps30 : patch::kTemps20;
      ++g_stats.freeTemps[std::clamp(temps - 1 - info.maxTemp, 0, 12)];
      const int slots = int(info.major >= 3 ? patch::kSlots30 : patch::kSlots20) - int(info.slots);
      if (g_stats.fewestFreeSlots < 0 || slots < g_stats.fewestFreeSlots) g_stats.fewestFreeSlots = slots;
    }
  }
  if (result.outcome != patch::Outcome::kPatched) {
    // skinned shaders we leave alone are worth a line each; unskinned ones are the norm
    if (result.outcome != patch::Outcome::kNotSkinned && result.outcome != patch::Outcome::kNotVertex &&
        result.outcome != patch::Outcome::kUnparsed) {  // unparsed: shader model 1, never skinned (M1)
      static int logged = 0;
      if (logged++ < 32) PHYS_LOG("deform: skinned shader not patched: %s", patch::Describe(result.outcome));
    }
    return 0;
  }
  if (!g_patching) return 0;
  {
    std::lock_guard guard(g_statsLock);
    ++g_stats.frames[int(result.frame)];
  }
  t_lastFrame = int(result.frame);
  out = std::move(result.tokens);
  return result.ellipsoids;
}

void OnShaderCreated(IDirect3DVertexShader9* shader, const uint32_t* tokens, int ellipsoids) {
  if (!Insert(reinterpret_cast<uintptr_t>(shader), ellipsoids > 0 ? t_lastFrame + 1 : 0)) {
    static bool logged = false;
    if (!logged) PHYS_LOG("deform: shader table full; later shaders may be patched without constants");
    logged = true;
  }
  if (ellipsoids > 0) {
    const size_t length = sm3::StreamLength(tokens);
    std::lock_guard guard(g_originalsLock);
    Original& original = g_originals[shader];  // a reused address replaces the old entry
    original.tokens.assign(tokens, tokens + length);
    original.shader = nullptr;
    original.failed = false;
  }
  std::lock_guard guard(g_statsLock);
  if (ellipsoids > 0) {
    g_stats.lowestCap = g_stats.lowestCap ? std::min(g_stats.lowestCap, ellipsoids) : ellipsoids;
    g_stats.highestCap = std::max(g_stats.highestCap, ellipsoids);
  }
}

IDirect3DVertexShader9* OnShaderSet(IDirect3DDevice9* device, IDirect3DVertexShader9* shader) {
  g_currentCap = shader ? CapOf(reinterpret_cast<uintptr_t>(shader)) : 0;
  if (!g_settings.originals || g_currentCap <= 0) return shader;
  std::lock_guard guard(g_originalsLock);
  const auto found = g_originals.find(shader);
  if (found == g_originals.end() || found->second.failed) return shader;
  Original& original = found->second;
  if (!original.shader &&
      FAILED(d3d9hook::CreateUnpatchedVertexShader(device, original.tokens.data(), &original.shader))) {
    original.failed = true;
    original.shader = nullptr;
    return shader;
  }
  g_currentCap = 0;  // the original reads none of our constants
  ++g_frameStats.originalsBound;
  return original.shader;
}

void BeforeDraw(IDirect3DDevice9* device) {
  if (g_currentCap <= 0) return;
  ++g_frameStats.patchedDraws;
  const Record* record = nullptr;
  if (g_settings.upload && !g_index.empty()) {
    // the engine publishes the pass it is drawing (M1: every actor skinned draw resolves)
    const uintptr_t pass = scene::Get<uintptr_t>(engine::kCurrentRenderPass);
    const uintptr_t geometry = pass ? scene::Get<uintptr_t>(pass + engine::kRenderPassGeometry) : 0;
    record = geometry ? Find(geometry) : nullptr;
  }
  const int count = record ? record->count : 0;
  if (record) {
    ++g_frameStats.recordDraws;
    ++g_frameStats.recordDrawsByFrame[g_currentCap - 1];
  }
  // the ellipsoids (only when there are any: with a count of 0 the loop reads none)
  if (count > 0 && !(g_uploaded.floatsKnown && g_uploaded.record == record &&
                     g_uploaded.generation == g_generation)) {
    const uint32_t registers = uint32_t(count) * patch::kRegistersPerEllipsoid;
    if (FAILED(d3d9hook::SetVertexConstants(device, patch::kFirstEllipsoid,
                                            &record->ellipsoids[0].rows[0][0], registers))) {
      g_uploaded.floatsKnown = false;
      g_uploaded.loopKnown = false;
      return;
    }
    g_uploaded.record = record;
    g_uploaded.generation = g_generation;
    g_uploaded.floatsKnown = true;
    ++g_frameStats.uploads;
  }
  // the loop count, whenever it changes
  if (!g_uploaded.loopKnown || g_uploaded.loopCount != count) {
    const patch::LoopConstant loop = patch::Loop(count);
    if (FAILED(d3d9hook::SetVertexIntegerConstants(device, patch::kLoopConstant, loop.values,
                                                   patch::kLoopConstants))) {
      g_uploaded.loopKnown = false;
      return;
    }
    g_uploaded.loopCount = count;
    g_uploaded.loopKnown = true;
    ++g_frameStats.countUploads;
  }
}

void OnConstantsSet(uint32_t start, uint32_t count) {
  if (!count) return;
  const int last = int(start + count - 1);
  if (last > g_stats.highestForeignRegister) g_stats.highestForeignRegister = last;
  if (start + count > patch::kConstantBase) {
    g_uploaded.floatsKnown = false;
    ++g_frameStats.foreignWrites;
    if (g_currentCap > 0) ++g_frameStats.conflictingWrites;
  }
}

void OnIntegerConstantsSet(uint32_t start, uint32_t count) {
  if (start < patch::kLoopConstant + patch::kLoopConstants && start + count > patch::kLoopConstant) {
    g_uploaded.loopKnown = false;
    ++g_frameStats.foreignIntegerWrites;
  }
}

void CountCulled(uint32_t count) { g_frameStats.culled += count; }

void AfterReset() { g_uploaded = {}; }

void OnPatchRefused() {
  std::lock_guard guard(g_statsLock);
  ++g_stats.refused;
}

void OnShaderRefresh() { PHYS_LOG("deform: Shader Loader refreshed its shaders"); }

}  // namespace phys::deform
