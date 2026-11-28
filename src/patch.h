// Vertex-shader patch for the GPU deformation (DESIGN.md §5). Platform independent, tested
// natively on synthetic bytecode (tests/patch_test.cpp, with a small interpreter).
//
// A skinned vs_2_0 / vs_3_0 shader reads its bind-pose position from the POSITION0 input. The
// patch copies that input into a free temporary right after the declarations, displaces it by
// each ellipsoid, and redirects every later read of the input to the temporary, so skinning,
// projection and every other use of the position see the displaced one. Per ellipsoid k
// (constants from kFirstEllipsoid + kRegistersPerEllipsoid * k):
//
//   dp4 u.x, v, c[k+0]        3 rows of the unit-ellipsoid map (mesh space -> unit ball),
//   dp4 u.y, v, c[k+1]        taken at the bind position v (so overlapping ellipsoids add up
//   dp4 u.z, v, c[k+2]        independently of their order; v.w is 1)
//   dp3 t.x, u, u             |u|²
//   add t.x, c200.y, -t.x     1 - |u|²
//   max t.x, t.x, c200.x      clamped at 0 (outside the ellipsoid)
//   pow t.x, t.x, c[k+3].w    ^ falloff exponent
//   mad p.xyz, c[k+3], t.x, p p += D * w   (D: strength * displacement in mesh space)
//   add u.xyz, v, -c[k+4]     v - centre (mesh space)
//   mul t.y, t.x, c[k+4].w    w * inflate (signed: > 0 inflates, < 0 deflates)
//   mad p.xyz, u, t.y, p      p += (v - centre) * inflate * w
//
// c200 is the shader's own `def c200, 0, 1, 0, 0`, so it never needs uploading. Each
// instruction reads at most one constant register and no _sat modifier is used (the strict
// vs_2_0 rules). With all-zero ellipsoid constants, u = 0, t = pow(1, 0) = 1 and p += 0 twice:
// the output equals the unpatched shader's exactly.
#pragma once
#include <cstdint>
#include <vector>

#include "src/math.h"
#include "src/softbody.h"

namespace phys::patch {

// Constant registers (M1 census, docs/shader-census.md: skinned shaders read at most about
// c118, other vertex shaders at most c45).
inline constexpr uint32_t kConstantBase = 200;     // def'd by the patch: (0, 1, 0, 0)
inline constexpr uint32_t kFirstEllipsoid = 201;
// 3 map rows; D (xyz) + falloff (w); centre (xyz) + inflate (w)
inline constexpr uint32_t kRegistersPerEllipsoid = 5;
inline constexpr uint32_t kConstantRegisters = 256;    // vs_2_0 / vs_3_0 float constants
inline constexpr int kMaxEllipsoids = 8;               // per-shader cap (M1: room is 5 to 18)

// Shader model limits (D3D9 reference, "Vertex shader differences"): temporaries and
// instruction slots. vs_2_x may have more of both; the vs_2_0 minimum is assumed.
inline constexpr int kTemps20 = 12, kTemps30 = 32;
inline constexpr uint32_t kSlots20 = 256, kSlots30 = 512;

inline constexpr int kTempsNeeded = 3;            // position, u, t
inline constexpr uint32_t kSlotsFixed = 1;        // the mov of the position
// dp4 ×3, dp3, add, max, pow (3), mad, then add, mul, mad for inflate
inline constexpr uint32_t kSlotsPerEllipsoid = 13;

enum class Outcome : uint8_t {
  kPatched,
  kNotVertex,      // a pixel shader or not shader bytecode
  kUnparsed,       // shader model 1 or malformed
  kNotSkinned,     // no BLENDINDICES / BLENDWEIGHT input: never patched
  kNoPosition,     // no POSITION0 input register
  kRelativeInput,  // reads the position input with relative addressing
  kTemps,          // fewer than kTempsNeeded free temporaries
  kSlots,          // no room for even one ellipsoid
  kConstants,      // already uses c200 or above
};
inline constexpr int kOutcomes = 9;
const char* Describe(Outcome outcome);

struct Result {
  Outcome outcome = Outcome::kUnparsed;
  int ellipsoids = 0;              // the shader's cap (0 unless patched)
  std::vector<uint32_t> tokens;    // the patched stream, end token included
  uint32_t positionInput = 0;      // v# of POSITION0
  uint32_t firstTemp = 0;          // r# of the displaced position; u and t follow
};

// Patches a token stream (ending with the end token). `maxEllipsoids` lowers the cap.
Result Patch(const uint32_t* tokens, int maxEllipsoids = kMaxEllipsoids);

// The constant registers of one ellipsoid: the map rows (linear row, offset in w), the
// displacement (xyz) and falloff exponent (w), the centre (xyz) and inflate amount (w).
struct EllipsoidConstants {
  float rows[kRegistersPerEllipsoid][4] = {};
};
EllipsoidConstants Pack(const soft::MeshEllipsoid& ellipsoid);

}  // namespace phys::patch
