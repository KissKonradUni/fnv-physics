// GPU deformation, game side (DESIGN.md §5): patches skinned vertex shaders as the device
// creates them, tracks the bound shader, and before each draw with a patched shader uploads the
// ellipsoid constants of the geometry being drawn (zeros for anything else, for which the
// patched shader is an exact identity). The constants come from per-frame records that
// world::Update builds.
#pragma once
#include <cstdint>
#include <vector>

#include "src/patch.h"

struct IDirect3DDevice9;
struct IDirect3DVertexShader9;

namespace phys::deform {

// One skinned geometry's ellipsoids this frame, largest displacement first; entries past
// `count` are zero.
struct Record {
  uintptr_t geometry = 0;
  int count = 0;
  patch::EllipsoidConstants ellipsoids[patch::kMaxEllipsoids];
};

// Main thread, once per frame: fill the vector returned by BeginRecords, then CommitRecords.
std::vector<Record>& BeginRecords();
void CommitRecords();
// Loads and exits: no record may point at a geometry the world no longer holds.
void ClearRecords();

struct Settings {
  bool upload = true;   // false: every draw gets zeros (the patched shaders stay in place)
  // Bind each patched shader's unpatched original instead (created on first use): the game
  // exactly as without the patch, for A/B comparisons and the identity self-test.
  bool originals = false;
};
Settings& ActiveSettings();
// Patching happens at shader creation, before the menu exists: FNV_PHYSICS_PATCH=0 creates
// every shader unpatched for the whole run (frame-time comparison, bisection).
bool PatchingEnabled();

struct Stats {
  // shader creation, since start
  int outcomes[patch::kOutcomes] = {};
  int refused = 0;          // the device rejected a patched stream (created unpatched)
  int lowestCap = 0, highestCap = 0;
  // skinned shaders: which declare NORMAL0 / TANGENT0 / BINORMAL0 inputs, how many temporaries
  // they leave free (index: free count, capped at 12) and the fewest free instruction slots
  int withNormal = 0, withTangent = 0, withBinormal = 0;
  int freeTemps[13] = {};
  int fewestFreeSlots = -1;
  int frames[4] = {};  // patched shaders by patch::Frame (how much of the surface frame)
  // the last complete frame
  uint32_t patchedDraws = 0, recordDraws = 0, uploads = 0, countUploads = 0;
  uint32_t records = 0, ellipsoids = 0;
  uint32_t culled = 0;          // ellipsoids left out of meshes they cannot reach
  uint32_t recordDrawsByFrame[4] = {};  // draws with ellipsoids, by the shader's patch::Frame
  uint32_t originalsBound = 0;  // SetVertexShader calls given the unpatched original
  // since start: writes by anyone else into our float range (c128+) or the loops' i0, i1, and the
  // highest float register anyone else wrote. Foreign writes are harmless for unpatched shaders
  // that read them (the game's instanced vs_3_0 shader reads c[20 + a0] up to about c173, and
  // uploads before each of its draws; our upload state is then marked unknown). A conflict is
  // a foreign write into c128+ while one of our patched shaders is bound: the game would be
  // feeding that shader registers the patch has taken.
  uint32_t foreignWrites = 0, foreignIntegerWrites = 0, conflictingWrites = 0;
  int highestForeignRegister = -1;
};
const Stats& LastStats();
void FrameEnd();  // kMessage_OnFramePresent: rolls the per-frame counters

// d3d9hook listener callbacks
int PatchShader(const uint32_t* tokens, std::vector<uint32_t>& out);
void OnShaderCreated(IDirect3DVertexShader9* shader, const uint32_t* tokens, int ellipsoids);
void OnPatchRefused();
IDirect3DVertexShader9* OnShaderSet(IDirect3DDevice9* device, IDirect3DVertexShader9* shader);
void BeforeDraw(IDirect3DDevice9* device);
void OnConstantsSet(uint32_t start, uint32_t count);
void OnIntegerConstantsSet(uint32_t start, uint32_t count);
// world::Update: ellipsoids left out of a mesh by the bounds test this frame.
void CountCulled(uint32_t count);
void AfterReset();
// Shader Loader's SL_ShaderRefresh: shaders are recreated (each creation updates the table).
void OnShaderRefresh();

}  // namespace phys::deform
