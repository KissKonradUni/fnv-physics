// Vertex-shader patch for the GPU deformation (DESIGN.md §5). Platform independent, tested
// natively on synthetic bytecode (tests/patch_test.cpp, with a small interpreter).
//
// A skinned vs_2_0 / vs_3_0 shader reads its bind-pose position (and, when lit, its normal,
// tangent and binormal) from inputs. The patch copies them into new temporaries right after
// the declarations, displaces the position by each ellipsoid in a static loop, corrects the
// normal for the same field, and redirects every later read of those inputs to the
// temporaries, so the rest of the shader (skinning, lighting, projection) sees the deformed
// surface. The loop count is the integer constant i0 = (count, 0, kRegistersPerEllipsoid),
// set per draw; i1 = (count > 0, 0, 0) runs the normalization once, so a draw without
// ellipsoids runs no code of ours and is exactly the unpatched shader.
//
// Per ellipsoid (registers c[aL + 129..133]: 3 map rows, D = displacement + falloff exponent,
// C = centre + inflate amount), with v the bind position and u its unit-ellipsoid coordinates:
//   w   = max(1 - |u|², 0) ^ f                        falloff weight
//   p  += D w + (v - C) a w                           movement + inflate (a: signed amount)
// and for the normal (the inverse transpose of the field's Jacobian; exact for one ellipsoid
// by Sherman-Morrison; overlapping ones are applied one after the other to the running normal,
// which approximates their sum: tests/patch_test.cpp measures 0.5° mean, 95% within 3.5°):
//   ∇w  = -2 f (w / t) Mᵀu                            t = 1 - |u|², M the map's linear part
//   x   = D + a (v - C)
//   n  -= ∇w (x·n) / (1 + a w + x·∇w)
//   t  += t a w + x (∇w·t)                            the tangent: J t
// then the normal is normalized, the tangent and binormal re-orthogonalized (Gram-Schmidt).
// Scratch registers are the game's own when it has them: our code runs before any of the
// game's instructions, so they hold nothing yet. A copy (position, normal, tangent, binormal)
// also goes into a game temporary when that one is first written only after the game's last
// read of the input (straight-line code: lifetimes are plain); otherwise into a new one.
//
// c128 is the shader's own `def c128, 0, 1, eps, -2`. Each instruction reads at most one
// constant register and one input register, and no _sat modifier is used (the strict vs_2_0
// rules). A shader that cannot fit the normal correction gets the position-only patch.
#pragma once
#include <cstdint>
#include <vector>

#include "src/math.h"
#include "src/softbody.h"

namespace phys::patch {

// Constant registers (M1 census, docs/shader-census.md: skinned shaders read at most about
// c118, other vertex shaders at most c45 directly; one instanced vs_3_0 shader reads c[20 + a0]
// up to about c173, uploaded before each of its draws, which is harmless: DESIGN.md §5).
// A shader that reads c128+ is not patched.
inline constexpr uint32_t kConstantBase = 128;     // def'd by the patch: (0, 1, 0, 0)
inline constexpr uint32_t kFirstEllipsoid = 129;
// 3 map rows; D (xyz) + falloff (w); centre (xyz) + inflate (w)
inline constexpr uint32_t kRegistersPerEllipsoid = 5;
inline constexpr uint32_t kConstantRegisters = 256;    // vs_2_0 / vs_3_0 float constants
// every register up to c255: (256 - 129) / 5 = 25 ellipsoids per draw
inline constexpr int kMaxEllipsoids =
    int((kConstantRegisters - kFirstEllipsoid) / kRegistersPerEllipsoid);
// The loops' integer constants (no game vertex shader uses integer constants, M1 census):
// i0 = (count, aL start 0, step), i1 = (count > 0, 0, 0) for the normalization.
inline constexpr uint32_t kLoopConstant = 0;
inline constexpr uint32_t kLoopConstants = 2;
// Clamp for 1 - |u|² in the weight's derivative and for the Jacobian's denominator (a surface
// folding over itself): keeps both finite.
inline constexpr float kEpsilon = 1.0f / 64;

// Shader model limits (D3D9 reference, "Vertex shader differences"): temporaries and
// instruction slots. vs_2_x may have more of both; the vs_2_0 minimum is assumed.
inline constexpr int kTemps20 = 12, kTemps30 = 32;
inline constexpr uint32_t kSlots20 = 256, kSlots30 = 512;

// Scratch temporaries the patch needs while it runs (the game's own when it has them).
inline constexpr int kScratchTemps = 3;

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
  kIntegers,       // already uses integer constants (the loops need i0, i1)
};

// How much of the surface frame the patch corrects (the most the shader's inputs, temporaries
// and slots allow).
//   kPosition            position only (no normal input, or no room)
//   kNormal              + the normal (the shader has no tangents, or no room for them)
//   kOrthogonalTangents  + tangent and binormal re-orthogonalized to the new normal
//   kTangentFrame        + the tangent carried by the field (J t), the binormal orthogonalized
enum class Frame : uint8_t { kPosition, kNormal, kOrthogonalTangents, kTangentFrame };
inline constexpr int kFrames = 4;
const char* Describe(Frame frame);
inline constexpr int kOutcomes = 10;
const char* Describe(Outcome outcome);

struct Result {
  Outcome outcome = Outcome::kUnparsed;
  int ellipsoids = 0;              // kMaxEllipsoids when patched, else 0
  std::vector<uint32_t> tokens;    // the patched stream, end token included
  Frame frame = Frame::kPosition;
  uint32_t positionInput = 0;      // v# of POSITION0
  uint32_t firstTemp = 0;          // r# of the displaced position
  int newTemps = 0;                // temporaries added beyond the game's own
};

// Patches a token stream (ending with the end token).
Result Patch(const uint32_t* tokens);

// The loop constants i0, i1 for `count` ellipsoids.
struct LoopConstant {
  int values[4 * kLoopConstants] = {};
};
LoopConstant Loop(int count);

// The constant registers of one ellipsoid: the map rows (linear row, offset in w), the
// displacement (xyz) and falloff exponent (w), the centre (xyz) and inflate amount (w).
struct EllipsoidConstants {
  float rows[kRegistersPerEllipsoid][4] = {};
};
EllipsoidConstants Pack(const soft::MeshEllipsoid& ellipsoid);

}  // namespace phys::patch
