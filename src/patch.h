// Vertex-shader patch for the GPU deformation (DESIGN.md §5). Platform independent, tested
// natively on synthetic bytecode (tests/patch_test.cpp, with a small interpreter).
//
// A skinned vs_2_0 / vs_3_0 shader reads its bind-pose position from the POSITION0 input. The
// patch copies that input into a free temporary right after the declarations, displaces it by
// each ellipsoid in a static loop, and redirects every later read of the input to the
// temporary, so skinning, projection and every other use of the position see the displaced
// one. The loop count is the integer constant i0 = (count, 0, kRegistersPerEllipsoid, 0), set
// per draw, so a draw without ellipsoids runs no iteration. Ellipsoid k's registers start at
// kFirstEllipsoid + kRegistersPerEllipsoid * k, read as c[aL + kFirstEllipsoid + n]:
//
//   mov p, v                  the position, displaced below
//   loop aL, i0
//     dp4 u.x, v, c[aL+129]   3 rows of the unit-ellipsoid map (mesh space -> unit ball),
//     dp4 u.y, v, c[aL+130]   taken at the bind position v (so overlapping ellipsoids add up
//     dp4 u.z, v, c[aL+131]   independently of their order; v.w is 1)
//     dp3 t.x, u, u           |u|²
//     add t.x, c128.y, -t.x   1 - |u|²
//     max t.x, t.x, c128.x    clamped at 0 (outside the ellipsoid)
//     pow t.x, t.x, c[aL+132].w      ^ falloff exponent
//     mad p.xyz, c[aL+132], t.x, p   p += D * w   (D: strength * displacement in mesh space)
//     add u.xyz, v, -c[aL+133]       v - centre (mesh space)
//     mul t.y, t.x, c[aL+133].w      w * inflate (signed: > 0 inflates, < 0 deflates)
//     mad p.xyz, u, t.y, p           p += (v - centre) * inflate * w
//   endloop
//
// c128 is the shader's own `def c128, 0, 1, 0, 0`, so it is never uploaded. Each instruction
// reads at most one constant register and no _sat modifier is used (the strict vs_2_0 rules).
// With a loop count of 0 the output equals the unpatched shader's exactly.
#pragma once
#include <cstdint>
#include <vector>

#include "src/math.h"
#include "src/softbody.h"

namespace phys::patch {

// Constant registers (M1 census, docs/shader-census.md: skinned shaders read at most about
// c118, other vertex shaders at most c45; M5: nothing else writes c128 or above, measured).
// A shader that reads c128+ is not patched.
inline constexpr uint32_t kConstantBase = 128;     // def'd by the patch: (0, 1, 0, 0)
inline constexpr uint32_t kFirstEllipsoid = 129;
// 3 map rows; D (xyz) + falloff (w); centre (xyz) + inflate (w)
inline constexpr uint32_t kRegistersPerEllipsoid = 5;
inline constexpr uint32_t kConstantRegisters = 256;    // vs_2_0 / vs_3_0 float constants
// every register up to c255: (256 - 129) / 5 = 25 ellipsoids per draw
inline constexpr int kMaxEllipsoids =
    int((kConstantRegisters - kFirstEllipsoid) / kRegistersPerEllipsoid);
// The loop's integer constant (no game vertex shader uses integer constants, M1 census): x the
// count, y aL's start, z its step.
inline constexpr uint32_t kLoopConstant = 0;

// Shader model limits (D3D9 reference, "Vertex shader differences"): temporaries and
// instruction slots. vs_2_x may have more of both; the vs_2_0 minimum is assumed.
inline constexpr int kTemps20 = 12, kTemps30 = 32;
inline constexpr uint32_t kSlots20 = 256, kSlots30 = 512;

inline constexpr int kTempsNeeded = 3;            // position, u, t
// mov 1, loop 3, endloop 2, and the body once: dp4 ×3, dp3, add, max, pow (3), mad, add, mul,
// mad (13); a static loop takes its slots once, whatever the count
inline constexpr uint32_t kSlotsPatch = 1 + 3 + 2 + 13;

enum class Outcome : uint8_t {
  kPatched,
  kNotVertex,      // a pixel shader or not shader bytecode
  kUnparsed,       // shader model 1 or malformed
  kNotSkinned,     // no BLENDINDICES / BLENDWEIGHT input: never patched
  kNoPosition,     // no POSITION0 input register
  kRelativeInput,  // reads the position input with relative addressing
  kTemps,          // fewer than kTempsNeeded free temporaries
  kSlots,          // no room for the patch
  kConstants,      // already uses c128 or above
  kIntegers,       // already uses integer constants (the loop needs i0)
};
inline constexpr int kOutcomes = 10;
const char* Describe(Outcome outcome);

struct Result {
  Outcome outcome = Outcome::kUnparsed;
  int ellipsoids = 0;              // kMaxEllipsoids when patched, else 0
  std::vector<uint32_t> tokens;    // the patched stream, end token included
  uint32_t positionInput = 0;      // v# of POSITION0
  uint32_t firstTemp = 0;          // r# of the displaced position; u and t follow
};

// Patches a token stream (ending with the end token).
Result Patch(const uint32_t* tokens);

// The loop constant i0 for `count` ellipsoids.
struct LoopConstant {
  int values[4] = {};
};
LoopConstant Loop(int count);

// The constant registers of one ellipsoid: the map rows (linear row, offset in w), the
// displacement (xyz) and falloff exponent (w), the centre (xyz) and inflate amount (w).
struct EllipsoidConstants {
  float rows[kRegistersPerEllipsoid][4] = {};
};
EllipsoidConstants Pack(const soft::MeshEllipsoid& ellipsoid);

}  // namespace phys::patch
