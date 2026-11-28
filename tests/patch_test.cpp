// Native tests of src/patch: synthetic skinned shaders are run before and after patching by a
// small shader-model-2/3 interpreter. With zero constants the outputs must be bit-identical;
// with ellipsoids they must equal the original shader fed p + Σ D·w(p), where w is
// soft::Weight (the CPU reference). Also the skip rules, the caps and the mesh-space math.
#include "src/patch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "src/sm3.h"
#include "src/softbody.h"

using namespace phys;
using namespace phys::sm3;

namespace {

int g_failures = 0;
#define CHECK(condition, ...)                                         \
  do {                                                                \
    if (!(condition)) {                                               \
      std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #condition); \
      std::printf(__VA_ARGS__);                                       \
      std::printf("\n");                                              \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

// --- Assembler helpers ----------------------------------------------------------------------
constexpr uint32_t kMaskAll = 0xF, kMaskX = 0x1, kMaskW = 0x8;
constexpr uint32_t kXyzw = 0xE4, kXxxx = 0x00, kWwww = 0xFF;
constexpr uint32_t kRelative = 0x2000;
constexpr uint32_t kVs20 = 0xFFFE0200, kVs30 = 0xFFFE0300;
constexpr uint8_t kRastOut = 4;  // oPos in vs_2_0 (D3DSPR_RASTOUT)
constexpr uint32_t kPaletteBase = 44;  // bone palette rows, as the game's shaders do (M1)

uint32_t Op(uint16_t opcode, uint32_t length) { return opcode | (length << 24); }
uint32_t Dst(uint8_t type, uint32_t number, uint32_t mask = kMaskAll) {
  return MakeRegister(type, number) | (mask << 16);
}
uint32_t Src(uint8_t type, uint32_t number, uint32_t swizzle = kXyzw) {
  return MakeRegister(type, number) | (swizzle << 16);
}
uint32_t Bits(float value) { return std::bit_cast<uint32_t>(value); }
void Dcl(std::vector<uint32_t>& s, uint8_t usage, uint8_t type, uint32_t number) {
  s.insert(s.end(), {Op(kDcl, 2), 0x80000000u | usage, Dst(type, number)});
}

struct ShaderOptions {
  bool sm30 = false;
  bool skinned = true;
  int extraTemp = -1;       // also write this temporary (to exhaust the free ones)
  int readConstant = -1;    // also read this constant register
  int paddingMovs = 0;      // extra instruction slots
  bool relativeInput = false;  // vs_3_0 only: read v[aL + 0]
  bool integerConstant = false;  // a defi i3 (the loop needs the integer constants free)
  bool normal = true;            // v3 is NORMAL0 (else COLOR0)
  bool tangents = true;          // v4, v5 are TANGENT0, BINORMAL0
};

// A skinned shader in the shape of the game's (M1 census): palette index from BLENDINDICES,
// relative constant reads, the position read twice (skinning and a texcoord), a def.
std::vector<uint32_t> MakeShader(const ShaderOptions& o) {
  const uint8_t positionOut = o.sm30 ? uint8_t(kOutput) : kRastOut;
  const uint32_t texOut = o.sm30 ? 1 : 0;  // o1 in vs_3_0, oT0 in vs_2_0
  std::vector<uint32_t> s{o.sm30 ? kVs30 : kVs20};
  Dcl(s, kPosition, kInput, 0);
  if (o.skinned) {
    Dcl(s, kBlendWeight, kInput, 1);
    Dcl(s, kBlendIndices, kInput, 2);
  }
  Dcl(s, o.normal ? kNormal : kColor, kInput, 3);
  if (o.tangents) {
    Dcl(s, kTangent, kInput, 4);
    Dcl(s, kBinormal, kInput, 5);
  }
  if (o.sm30) {
    Dcl(s, kPosition, kOutput, 0);
    for (uint8_t k = 1; k <= 5; ++k) Dcl(s, kTexCoord, kOutput, k);
  }
  s.insert(s.end(), {Op(kDef, 5), Dst(kConst, 4), Bits(1), Bits(0), Bits(0), Bits(3)});
  if (o.integerConstant) s.insert(s.end(), {Op(kDefI, 5), Dst(kConstInt, 3), 1, 0, 1, 0});
  s.insert(s.end(), {kCommentOpcode | (1 << 16), 0xC0FFEE00});
  if (o.skinned) {
    // r0.x = index * 3; a0.x = r0.x; r1.xyz = palette rows · v0; r1.w = 1
    s.insert(s.end(), {Op(kMul, 3), Dst(kTemp, 0, kMaskX), Src(kInput, 2, kXxxx), Src(kConst, 4, kWwww)});
    s.insert(s.end(), {Op(kMova, 2), Dst(kAddr, 0, kMaskX), Src(kTemp, 0, kXxxx)});
    for (uint32_t row = 0; row < 3; ++row)
      s.insert(s.end(), {Op(kDp4, 4), Dst(kTemp, 1, 1u << row), Src(kConst, kPaletteBase + row) | kRelative,
                         Src(kAddr, 0, kXxxx), Src(kInput, 0)});
  } else {
    s.insert(s.end(), {Op(kMov, 2), Dst(kTemp, 1), Src(kInput, 0)});
  }
  s.insert(s.end(), {Op(kMov, 2), Dst(kTemp, 1, kMaskW), Src(kConst, 4, kXxxx)});
  s.insert(s.end(), {Op(kM4x4, 3), Dst(positionOut, 0), Src(kTemp, 1), Src(kConst, 0)});
  s.insert(s.end(), {Op(kMov, 2), Dst(kOutput, texOut), Src(kInput, 0)});  // second position read
  // the frame as the rest of the shader sees it
  s.insert(s.end(), {Op(kMov, 2), Dst(kOutput, texOut + 1), Src(kInput, 3)});
  if (o.tangents) {
    s.insert(s.end(), {Op(kMov, 2), Dst(kOutput, texOut + 2), Src(kInput, 4)});
    s.insert(s.end(), {Op(kMov, 2), Dst(kOutput, texOut + 3), Src(kInput, 5)});
  }
  if (o.extraTemp >= 0)
    s.insert(s.end(), {Op(kMov, 2), Dst(kTemp, uint32_t(o.extraTemp)), Src(kInput, 3)});
  if (o.readConstant >= 0)
    s.insert(s.end(), {Op(kAdd, 3), Dst(kOutput, texOut), Src(kInput, 0), Src(kConst, uint32_t(o.readConstant))});
  for (int i = 0; i < o.paddingMovs; ++i)
    s.insert(s.end(), {Op(kMov, 2), Dst(kTemp, 0, kMaskW), Src(kInput, 3)});
  if (o.relativeInput)
    s.insert(s.end(), {Op(kMov, 2), Dst(kTemp, 0), Src(kInput, 0) | kRelative, Src(kLoopReg, 0, kXxxx)});
  s.push_back(kEndToken);
  return s;
}

// --- Interpreter ----------------------------------------------------------------------------
using Vec4 = std::array<float, 4>;
struct Machine {
  Vec4 r[32]{}, v[16]{}, c[256]{}, o[16]{}, oPos{};
  int a0[4]{};
  int i[16][4]{};  // integer constants
  int aL = 0;      // loop counter
};

const char* g_error = nullptr;

Vec4* Register(Machine& m, uint32_t token, uint32_t relativeToken, Vec4& scratch) {
  int number = int(RegisterNumber(token));
  if (IsRelative(token)) {
    if (RegisterTypeOf(relativeToken) == kAddr)
      number += m.a0[(relativeToken >> 16) & 3];  // the x component's swizzle selects the lane
    else if (RegisterTypeOf(relativeToken) == kLoopReg)
      number += m.aL;
    else
      return g_error = "relative through an unknown register", nullptr;
  }
  if (number < 0 || number >= 256) return g_error = "register out of range", nullptr;
  switch (RegisterTypeOf(token)) {
    case kTemp: return number < 32 ? &m.r[number] : nullptr;
    case kInput: return number < 16 ? &m.v[number] : nullptr;
    case kConst: return &m.c[number];
    case kOutput: return number < 16 ? &m.o[number] : nullptr;
    case kRastOut: return number == 0 ? &m.oPos : nullptr;
    case kAddr:
      for (int i = 0; i < 4; ++i) scratch[i] = float(m.a0[i]);
      return &scratch;
    default: return g_error = "register type", nullptr;
  }
}

bool Read(Machine& m, const uint32_t* params, size_t& p, Vec4& out) {
  const uint32_t token = params[p++];
  const uint32_t relative = IsRelative(token) ? params[p++] : 0;
  Vec4 scratch{};
  const Vec4* reg = Register(m, token, relative, scratch);
  if (!reg) return false;
  const uint32_t swizzle = (token >> 16) & 0xFF, modifier = (token >> 24) & 0xF;
  for (int i = 0; i < 4; ++i) out[i] = (*reg)[(swizzle >> (2 * i)) & 3];
  if (modifier == 1)
    for (float& value : out) value = -value;
  else if (modifier != 0)
    return g_error = "source modifier", false;
  return true;
}

bool Run(const std::vector<uint32_t>& code, Machine& m) {
  g_error = nullptr;
  struct Loop {
    size_t body;
    int remaining, step;
  };
  std::vector<Loop> loops;
  size_t i = 1;
  while (code[i] != kEndToken) {
    const uint32_t token = code[i];
    const uint16_t opcode = OpcodeOf(token);
    if (opcode == kCommentOpcode) {
      i += 1 + CommentLength(token);
      continue;
    }
    const size_t length = LengthOf(token), first = i + 1;
    i = first + length;
    if (opcode == kDcl) continue;
    if (opcode == kDef) {
      std::memcpy(m.c[RegisterNumber(code[first])].data(), &code[first + 1], sizeof(Vec4));
      continue;
    }
    if (opcode == kDefI) {
      std::memcpy(m.i[RegisterNumber(code[first])], &code[first + 1], sizeof m.i[0]);
      continue;
    }
    if (opcode == kLoop) {  // loop aL, i#: count, start, step
      const int* constant = m.i[RegisterNumber(code[first + 1])];
      if (constant[0] <= 0) {  // skip to the matching endloop
        int depth = 1;
        while (depth > 0 && code[i] != kEndToken) {
          const uint16_t skipped = OpcodeOf(code[i]);
          depth += skipped == kLoop ? 1 : skipped == kEndLoop ? -1 : 0;
          i += 1 + (skipped == kCommentOpcode ? CommentLength(code[i]) : LengthOf(code[i]));
        }
        continue;
      }
      m.aL = constant[1];
      loops.push_back({i, constant[0], constant[2]});
      continue;
    }
    if (opcode == kEndLoop) {
      if (loops.empty()) return g_error = "endloop without loop", false;
      if (--loops.back().remaining > 0) {
        m.aL += loops.back().step;
        i = loops.back().body;
      } else {
        loops.pop_back();
      }
      continue;
    }
    const uint32_t dst = code[first];
    if ((dst >> 20) & 0xF) return g_error = "result modifier", false;
    size_t p = first + 1;
    Vec4 a{}, b{}, c{}, result{};
    auto dot = [](const Vec4& x, const Vec4& y, int n) {
      float sum = 0;
      for (int k = 0; k < n; ++k) sum += x[k] * y[k];
      return sum;
    };
    switch (opcode) {
      case kMov: if (!Read(m, code.data(), p, a)) return false; result = a; break;
      case kAdd: case kMul: case kMax: case kMin: case kDp3: case kDp4: case kPow:
        if (!Read(m, code.data(), p, a) || !Read(m, code.data(), p, b)) return false;
        for (int k = 0; k < 4; ++k)
          result[k] = opcode == kAdd   ? a[k] + b[k]
                      : opcode == kMul ? a[k] * b[k]
                      : opcode == kMax ? (a[k] >= b[k] ? a[k] : b[k])
                      : opcode == kMin ? (a[k] < b[k] ? a[k] : b[k])
                      : opcode == kDp3 ? dot(a, b, 3)
                      : opcode == kDp4 ? dot(a, b, 4)
                                       : std::pow(std::fabs(a[0]), b[0]);
        break;
      case kRcp:
        if (!Read(m, code.data(), p, a)) return false;
        for (float& value : result) value = 1.0f / a[0];
        break;
      case kNrm: {
        if (!Read(m, code.data(), p, a)) return false;
        const float inverse = 1.0f / std::sqrt(dot(a, a, 3));
        for (int k = 0; k < 4; ++k) result[k] = a[k] * inverse;
        break;
      }
      case kMad:
        if (!Read(m, code.data(), p, a) || !Read(m, code.data(), p, b) || !Read(m, code.data(), p, c))
          return false;
        for (int k = 0; k < 4; ++k) result[k] = a[k] * b[k] + c[k];
        break;
      case kMova: {
        if (!Read(m, code.data(), p, a)) return false;
        for (int k = 0; k < 4; ++k)
          if ((dst >> (16 + k)) & 1) m.a0[k] = int(std::lround(a[k]));
        continue;
      }
      case kM4x4: {
        if (!Read(m, code.data(), p, a)) return false;
        const uint32_t base = code[p];
        for (uint32_t row = 0; row < 4; ++row) {
          size_t q = 0;
          const uint32_t rowToken = base + row;
          if (!Read(m, &rowToken, q, b)) return false;
          result[row] = dot(a, b, 4);
        }
        break;
      }
      default: return g_error = "opcode", false;
    }
    Vec4 scratch{};
    Vec4* out = Register(m, dst, 0, scratch);
    if (!out) return false;
    for (int k = 0; k < 4; ++k)
      if ((dst >> (16 + k)) & 1) (*out)[k] = result[k];
  }
  return true;
}

// The game's constants: a view-projection, a palette of three bones, some normal.
void FillScene(Machine& m, int bone) {
  const Mat3 view = EulerDegrees({10, 20, 30});
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) m.c[row][col] = view.m[row][col];
    m.c[row][3] = float(row * 10 + 5);
  }
  m.c[3] = {0.001f, 0.002f, 0.0f, 1.0f};
  for (int b = 0; b < 3; ++b) {
    const Mat3 rotation = EulerDegrees({float(b) * 15, 5, float(b) * -25});
    for (int row = 0; row < 3; ++row) {
      for (int col = 0; col < 3; ++col) m.c[kPaletteBase + 3 * b + row][col] = rotation.m[row][col];
      m.c[kPaletteBase + 3 * b + row][3] = float(b + row);
    }
  }
  m.v[1] = {1, 0, 0, 0};
  m.v[2] = {float(bone), 0, 0, 0};
  m.v[3] = {0, 0, 1, 0};
}

struct Outputs {
  Vec4 position, texcoord, normal, tangent, binormal;
};
// The surface frame fed to the shader (unit, orthogonal).
struct Frame3 {
  Vec3 normal{0, 0, 1}, tangent{1, 0, 0}, binormal{0, 1, 0};
};
// `loopCount` < 0: as many iterations as ellipsoids.
bool Execute(const std::vector<uint32_t>& code, bool sm30, const Vec3& p, int bone,
             const std::vector<patch::EllipsoidConstants>& ellipsoids, Outputs& out,
             int loopCount = -1, const Frame3& frame = {}) {
  Machine m;
  FillScene(m, bone);
  m.v[0] = {p.x, p.y, p.z, 1};
  m.v[3] = {frame.normal.x, frame.normal.y, frame.normal.z, 0};
  m.v[4] = {frame.tangent.x, frame.tangent.y, frame.tangent.z, 0};
  m.v[5] = {frame.binormal.x, frame.binormal.y, frame.binormal.z, 0};
  const patch::LoopConstant loop = patch::Loop(loopCount < 0 ? int(ellipsoids.size()) : loopCount);
  std::memcpy(m.i[patch::kLoopConstant], loop.values, sizeof loop.values);  // i0 and i1
  for (size_t k = 0; k < ellipsoids.size(); ++k)
    for (uint32_t row = 0; row < patch::kRegistersPerEllipsoid; ++row)
      std::memcpy(m.c[patch::kFirstEllipsoid + patch::kRegistersPerEllipsoid * k + row].data(),
                  ellipsoids[k].rows[row], sizeof(Vec4));
  if (!Run(code, m)) return false;
  out.position = sm30 ? m.o[0] : m.oPos;
  const int tex = sm30 ? 1 : 0;
  out.texcoord = m.o[tex];
  out.normal = m.o[tex + 1];
  out.tangent = m.o[tex + 2];
  out.binormal = m.o[tex + 3];
  return true;
}

std::vector<Vec3> Lattice() {
  std::vector<Vec3> points;
  for (int x = -6; x <= 6; ++x)
    for (int y = -6; y <= 6; ++y)
      for (int z = -6; z <= 6; ++z) points.push_back({x * 2.1f + 0.3f, y * 1.9f - 0.2f, z * 2.3f + 0.1f});
  return points;
}

Vec3 Normalized(const Vec3& v) { return v / Length(v); }

// --- Tests ----------------------------------------------------------------------------------

void TestStructure(bool sm30) {
  // r0, r1 only: the scratch registers are new; with r2 too they are the game's own
  for (int extra : {-1, 2}) {
    const std::vector<uint32_t> original = MakeShader({.sm30 = sm30, .extraTemp = extra});
    const patch::Result result = patch::Patch(original.data());
    CHECK(result.outcome == patch::Outcome::kPatched, "%s", patch::Describe(result.outcome));
    CHECK(result.frame == patch::Frame::kTangentFrame, "frame %s", patch::Describe(result.frame));
    if (result.frame != patch::Frame::kTangentFrame) continue;
    CHECK(result.ellipsoids == patch::kMaxEllipsoids && patch::kMaxEllipsoids == 25, "cap %d", result.ellipsoids);
    const Info before = Parse(original.data()), after = Parse(result.tokens.data());
    CHECK(after.ok, "patched stream does not parse: %s", after.error.c_str());
    CHECK(after.maxTemp == before.maxTemp + result.newTemps && result.newTemps <= 4 + patch::kScratchTemps,
          "temps %d (was %d, %d new)", after.maxTemp, before.maxTemp, result.newTemps);
    // the body names c129..c133 relative to aL; the last iteration reaches c253
    CHECK(after.maxConst == int(patch::kFirstEllipsoid + patch::kRegistersPerEllipsoid - 1), "highest constant %d",
          after.maxConst);
    CHECK(patch::kFirstEllipsoid + patch::kRegistersPerEllipsoid * patch::kMaxEllipsoids <= patch::kConstantRegisters,
          "the last ellipsoid fits");
    CHECK(after.maxConstInt == int(patch::kLoopConstant + 1) && after.flowControl, "loops on i0, i1");
    CHECK(after.slots <= (sm30 ? patch::kSlots30 : patch::kSlots20), "slots %u", after.slots);
    if (extra < 0) std::printf("patch %s: %u slots added for the tangent frame\n", sm30 ? "vs_3_0" : "vs_2_0",
                               after.slots - before.slots);
    // the inputs are read only by the patch's own prologue: mov, 3 dp4, add (position); mov,
    // 2 dp3 (normal); mov, dp3, mad (tangent, binormal each)
    int reads[6] = {};
    for (size_t i = 1; i + 1 < result.tokens.size();) {
      const uint32_t token = result.tokens[i];
      const uint16_t opcode = OpcodeOf(token);
      const size_t length = opcode == kCommentOpcode ? CommentLength(token) : LengthOf(token);
      if (opcode != kCommentOpcode && opcode != kDcl && opcode != kDef && opcode != kDefI)
        for (size_t p = i + 1; p <= i + length; ++p)
          if (RegisterTypeOf(result.tokens[p]) == kInput && (result.tokens[p] & 0x80000000u) &&
              RegisterNumber(result.tokens[p]) < 6)
            ++reads[RegisterNumber(result.tokens[p])];
      i += 1 + length;
    }
    // normal: the mov only (the loop corrects the running normal); tangent: mov, dp3 and mad
    // in the loop (J t); binormal: mov, dp3, mad (Gram-Schmidt)
    CHECK(reads[0] == 5 && reads[3] == 1 && reads[4] == 3 && reads[5] == 3,
          "input reads: position %d, normal %d, tangent %d, binormal %d", reads[0], reads[3], reads[4], reads[5]);
  }
}

void TestIdentity(bool sm30) {
  const std::vector<uint32_t> original = MakeShader({.sm30 = sm30});
  const patch::Result result = patch::Patch(original.data());
  const std::vector<patch::EllipsoidConstants> zeros(size_t(patch::kMaxEllipsoids));
  int mismatches = 0, runs = 0;
  float frameDrift = 0;
  for (const Vec3& p : Lattice())
    for (int bone = 0; bone < 3; ++bone) {
      const Frame3 frame{Normalized({p.y, -p.x, 1.5f}), Normalized({1.5f, 0, -p.y}), {}};
      Frame3 f = frame;
      f.binormal = Cross(f.normal, f.tangent);
      f.tangent = Cross(f.binormal, f.normal);
      // no iteration: every output bit-identical; every iteration over zero constants: the
      // position bit-identical, the (already unit, orthogonal) frame only renormalized
      Outputs a, b, c;
      const bool okA = Execute(original, sm30, p, bone, {}, a, -1, f);
      const bool okB = Execute(result.tokens, sm30, p, bone, {}, b, -1, f);
      const bool okC = Execute(result.tokens, sm30, p, bone, zeros, c, -1, f);
      if (!okA || !okB || !okC) {
        CHECK(false, "interpreter: %s", g_error ? g_error : "?");
        return;
      }
      runs += 2;
      if (std::memcmp(&a, &b, sizeof a) != 0) ++mismatches;
      if (std::memcmp(&a.position, &c.position, sizeof a.position) != 0 ||
          std::memcmp(&a.texcoord, &c.texcoord, sizeof a.texcoord) != 0)
        ++mismatches;
      for (int k = 0; k < 3; ++k) {
        frameDrift = std::max(frameDrift, std::fabs(a.normal[k] - c.normal[k]));
        frameDrift = std::max(frameDrift, std::fabs(a.tangent[k] - c.tangent[k]));
        frameDrift = std::max(frameDrift, std::fabs(a.binormal[k] - c.binormal[k]));
      }
    }
  CHECK(mismatches == 0, "%d of %d zero-ellipsoid runs differ from the original", mismatches, runs);
  CHECK(frameDrift < 1e-6f, "the frame drifts by %g under zero constants", frameDrift);
}

void TestDisplacement(bool sm30) {
  const std::vector<uint32_t> original = MakeShader({.sm30 = sm30});
  const patch::Result result = patch::Patch(original.data());
  // three overlapping ellipsoids in a mesh space with a rotated, scaled bone frame
  struct Case {
    soft::Shape shape;
    Mat3 axes;
    Transform boneToMesh;
    Vec3 offset;
  };
  std::vector<Case> cases(3);
  cases[0].shape = {{0, 2, 0}, {0, 0, 0}, {6, 6, 6}, 1, 1.5f};
  cases[0].boneToMesh = {EulerDegrees({0, 0, 90}), {3, 5, 4}, 1};
  cases[0].offset = {0.5f, -1.0f, 2.0f};
  cases[1].shape = {{1, 0, -1}, {20, 0, 45}, {8, 5, 4}, 0.7f, 2.5f};
  cases[1].axes = EulerDegrees({0, 30, 0});
  cases[1].boneToMesh = {EulerDegrees({-15, 60, 10}), {-2, -3, 1}, 1.1f};
  cases[1].offset = {-1.5f, 0.25f, 0.75f};
  cases[0].shape.inflate = 0.4f;
  cases[2].shape = {{0, 0, 0}, {0, 0, 0}, {10, 10, 10}, 1, 1, -0.3f};
  cases[2].offset = {0, 0, 3};
  std::vector<patch::EllipsoidConstants> constants;
  std::vector<soft::MeshEllipsoid> ellipsoids;
  for (const Case& c : cases) {
    ellipsoids.push_back(soft::InMesh(c.shape, c.axes, c.boneToMesh, c.offset));
    constants.push_back(patch::Pack(ellipsoids.back()));
  }
  float worst = 0, moved = 0;
  int inside = 0;
  for (const Vec3& p : Lattice()) {
    Vec3 displaced = p;
    bool any = false;
    for (const soft::MeshEllipsoid& e : ellipsoids) {
      displaced += soft::Deformed(e, p);
      any |= soft::Weight(e.map, p, e.falloff) > 0;
    }
    inside += any;
    Outputs expected, actual;
    if (any) moved = std::max(moved, Length(displaced - p));
    if (!Execute(original, sm30, displaced, 1, {}, expected) ||
        !Execute(result.tokens, sm30, p, 1, constants, actual)) {
      CHECK(false, "interpreter: %s", g_error ? g_error : "?");
      return;
    }
    for (int k = 0; k < 4; ++k) {
      worst = std::max(worst, std::fabs(expected.position[k] - actual.position[k]));
      worst = std::max(worst, std::fabs(expected.texcoord[k] - actual.texcoord[k]));
    }
  }
  CHECK(inside > 100, "only %d lattice points inside an ellipsoid", inside);
  CHECK(moved > 1.0f, "the reference barely moves (%g units): the test would be vacuous", moved);
  CHECK(worst < 1e-4f, "patched output differs from the reference by %g", worst);
  std::printf("patch %s: %d of %zu points displaced (up to %.2f units), worst difference %.2g\n",
              sm30 ? "vs_3_0" : "vs_2_0", inside, Lattice().size(), moved, worst);
}

void TestOutcomes() {
  using patch::Outcome;
  auto outcome = [](const ShaderOptions& o) { return patch::Patch(MakeShader(o).data()).outcome; };
  CHECK(outcome({.skinned = false}) == Outcome::kNotSkinned, "unskinned");
  // the frame follows the free temporaries: tangent frame 4, normal 2, position 1 (scratch
  // from the game's own); the test shader's extra temporary is first written after the
  // tangent and binormal are read, so it can carry one copy
  auto frame = [](const ShaderOptions& o) { return patch::Patch(MakeShader(o).data()).frame; };
  CHECK(frame({.extraTemp = 7}) == patch::Frame::kTangentFrame, "r7: 4 free");
  CHECK(frame({.extraTemp = 8}) == patch::Frame::kTangentFrame, "r8: 3 free + r8 until its first write");
  CHECK(frame({.extraTemp = 9}) == patch::Frame::kNormal, "r9: 2 free + r9");
  CHECK(frame({.extraTemp = 10}) == patch::Frame::kNormal, "r10: r11 free, r10 holds the position");
  CHECK(frame({.extraTemp = 11}) == patch::Frame::kPosition, "r11: r11 holds the position");
  // the position read after r11's first write: nowhere to keep it
  CHECK(outcome({.extraTemp = 11, .readConstant = 5}) == Outcome::kTemps, "no room at all");
  CHECK(frame({.sm30 = true, .extraTemp = 27}) == patch::Frame::kTangentFrame, "vs_3_0 has 32");
  CHECK(frame({.tangents = false}) == patch::Frame::kNormal, "no tangents");
  CHECK(frame({.normal = false, .tangents = false}) == patch::Frame::kPosition, "no normal");
  CHECK(outcome({.readConstant = 128}) == Outcome::kConstants, "c128 in use");
  CHECK(outcome({.readConstant = 127}) == Outcome::kPatched, "c127 is fine");
  CHECK(outcome({.integerConstant = true}) == Outcome::kIntegers, "integer constants in use");
  CHECK(outcome({.sm30 = true, .relativeInput = true}) == Outcome::kRelativeInput, "v[aL]");
  const uint32_t pixel[] = {0xFFFF0200, kEndToken};
  CHECK(patch::Patch(pixel).outcome == Outcome::kNotVertex, "pixel shader");
  const uint32_t sm1[] = {0xFFFE0101, kEndToken};
  CHECK(patch::Patch(sm1).outcome == Outcome::kUnparsed, "vs_1_1");

  // with fewer free slots the frame steps down, then the shader is skipped; never over the limit
  patch::Frame last = patch::Frame::kTangentFrame;
  bool skipped = false, monotonic = true, withinLimit = true;
  for (int padding = 0; padding <= 256 && !skipped; ++padding) {
    const patch::Result r = patch::Patch(MakeShader({.paddingMovs = padding}).data());
    if (r.outcome != Outcome::kPatched) {
      skipped = r.outcome == Outcome::kSlots;
      continue;
    }
    monotonic &= r.frame <= last;
    last = r.frame;
    withinLimit &= Parse(r.tokens.data()).slots <= patch::kSlots20;
  }
  CHECK(monotonic && withinLimit && skipped && last == patch::Frame::kPosition,
        "slot fallback: monotonic %d, within the limit %d, skipped at the end %d", monotonic, withinLimit,
        skipped);
}

// The corrected normal against the reference: the inverse transpose of the CPU field's
// Jacobian (central differences in double) applied to the input normal.
void TestNormals(bool sm30) {
  const std::vector<uint32_t> original = MakeShader({.sm30 = sm30});
  const patch::Result result = patch::Patch(original.data());
  // limit: the worst normal error for one ellipsoid (exact formula), the 95th percentile for
  // overlapping ones (their corrections are summed: approximate where they overlap)
  struct Case {
    const char* name;
    std::vector<soft::MeshEllipsoid> ellipsoids;
    float limitDegrees;
    bool overlapping = false;
  };
  auto make = [](soft::Shape shape, Vec3 offset, Mat3 axes = {}, Transform boneToMesh = {}) {
    return soft::InMesh(shape, axes, boneToMesh, offset);
  };
  std::vector<Case> cases;
  cases.push_back({"moved", {make({{0, 1, 0}, {10, 0, 30}, {7, 5, 6}, 1, 1.5f}, {0.8f, -0.6f, 1.2f})}, 0.5f});
  // radially r -> r (1 + a w(r)) stays monotonic up to a ≈ 1 at falloff 1.5 (0.5 at falloff 1)
  cases.push_back({"inflated", {make({{0, 0, 0}, {0, 20, 0}, {8, 8, 6}, 1, 1.5f, 0.8f}, {})}, 0.5f});
  cases.push_back({"deflated and moved",
                   {make({{1, 0, 0}, {0, 0, 0}, {6, 7, 8}, 1, 2.0f, -0.6f}, {0, 0.5f, -0.5f})}, 0.5f});
  // overlapping as in the default profile: offsets within the limits (1 to 1.5 units)
  cases.push_back({"three overlapping",
                   {make({{0, 2, 0}, {}, {6, 6, 6}, 1, 1.5f, 0.3f}, {0.5f, -0.6f, 1.0f}),
                    make({{1, 0, -1}, {20, 0, 45}, {8, 5, 4}, 0.7f, 2.5f}, {-1.0f, 0.25f, 0.5f}),
                    make({{0, 0, 0}, {}, {10, 10, 10}, 1, 1, -0.2f}, {0, 0, 1.5f})},
                   5.0f, true});
  // the same with large moves: no fold, but strong overlap
  cases.push_back({"three overlapping, strong",
                   {make({{0, 2, 0}, {}, {6, 6, 6}, 1, 1.5f, 0.4f}, {0.5f, -1, 2}),
                    make({{1, 0, -1}, {20, 0, 45}, {8, 5, 4}, 0.7f, 2.5f}, {-1.5f, 0.25f, 0.75f}),
                    make({{0, 0, 0}, {}, {10, 10, 10}, 1, 1, -0.3f}, {0, 0, 3})},
                   180.0f, true});
  // folds over itself: only finite, unit output is required there
  cases.push_back({"folded (inflate 2)", {make({{0, 0, 0}, {}, {8, 8, 8}, 1, 1.5f, 2.0f}, {})}, 180.0f});
  for (const Case& c : cases) {
    std::vector<patch::EllipsoidConstants> constants;
    for (const soft::MeshEllipsoid& e : c.ellipsoids) {
      soft::MeshEllipsoid clamped = e;
      constants.push_back(patch::Pack(clamped));
    }
    auto field = [&](double x, double y, double z) {
      const Vec3 p{float(x), float(y), float(z)};
      Vec3 moved = p;
      for (const soft::MeshEllipsoid& e : c.ellipsoids) moved += soft::Deformed(e, p);
      return std::array<double, 3>{moved.x, moved.y, moved.z};
    };
    float worst = 0, worstTangent = 0, sumOurs = 0, sumUncorrected = 0;
    int measured = 0, folded = 0;
    bool finite = true;
    constexpr double kFoldDeterminant = 0.02;  // the surface is (nearly) folded below this
    std::vector<float> errors;
    for (const Vec3& p : Lattice()) {
      // skip points within the derivative clamp of a surface (t < 2 eps) and points no
      // ellipsoid reaches
      bool inside = false, nearSurface = false;
      for (const soft::MeshEllipsoid& e : c.ellipsoids) {
        const Vec3 u = e.map.Apply(p);
        const float t = 1 - Dot(u, u);
        inside |= t > 0;
        nearSurface |= t > 0 && t < 2 * patch::kEpsilon;
      }
      if (!inside || nearSurface) continue;
      Frame3 f{Normalized({p.y + 0.3f, -p.x, 1.5f}), Normalized({1.5f, 0.2f, -p.y}), {}};
      f.binormal = Normalized(Cross(f.normal, f.tangent));
      f.tangent = Cross(f.binormal, f.normal);
      // J by central differences, then n' = J^-T n and t' = J t
      constexpr double h = 1e-2;
      double J[3][3];
      for (int j = 0; j < 3; ++j) {
        double plus[3] = {p.x, p.y, p.z}, minus[3] = {p.x, p.y, p.z};
        plus[j] += h, minus[j] -= h;
        const auto a = field(plus[0], plus[1], plus[2]), b = field(minus[0], minus[1], minus[2]);
        for (int i = 0; i < 3; ++i) J[i][j] = (a[i] - b[i]) / (2 * h);
      }
      // cofactor matrix = det · J^-T: its direction is all we need; a fold (det <= 0 or near)
      // has no meaningful reference normal
      double cof[3][3];
      for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
          cof[i][j] = J[(i + 1) % 3][(j + 1) % 3] * J[(i + 2) % 3][(j + 2) % 3] -
                      J[(i + 1) % 3][(j + 2) % 3] * J[(i + 2) % 3][(j + 1) % 3];
      const double det = J[0][0] * cof[0][0] + J[0][1] * cof[0][1] + J[0][2] * cof[0][2];
      const double n[3] = {f.normal.x, f.normal.y, f.normal.z}, t[3] = {f.tangent.x, f.tangent.y, f.tangent.z};
      double nRef[3], tRef[3];
      for (int i = 0; i < 3; ++i) {
        nRef[i] = cof[i][0] * n[0] + cof[i][1] * n[1] + cof[i][2] * n[2];
        tRef[i] = J[i][0] * t[0] + J[i][1] * t[1] + J[i][2] * t[2];
      }
      Vec3 nr{float(nRef[0]), float(nRef[1]), float(nRef[2])}, tr{float(tRef[0]), float(tRef[1]), float(tRef[2])};
      nr = Normalized(nr);
      if (Dot(nr, f.normal) < 0) nr = -nr;  // the determinant's sign (a folded surface)
      tr = Normalized(tr - nr * Dot(tr, nr));
      Outputs out;
      if (!Execute(result.tokens, sm30, p, 1, constants, out, -1, f)) {
        CHECK(false, "interpreter: %s", g_error ? g_error : "?");
        return;
      }
      const Vec3 no{out.normal[0], out.normal[1], out.normal[2]}, to{out.tangent[0], out.tangent[1], out.tangent[2]};
      const Vec3 bo{out.binormal[0], out.binormal[1], out.binormal[2]};
      finite &= Finite(no) && Finite(to) && Finite(bo) && std::fabs(Length(no) - 1) < 1e-3f &&
                std::fabs(Length(to) - 1) < 1e-3f && std::fabs(Length(bo) - 1) < 1e-3f &&
                std::fabs(Dot(no, to)) < 1e-3f && std::fabs(Dot(no, bo)) < 1e-3f;
      if (det < kFoldDeterminant) {
        ++folded;
        continue;
      }
      auto degrees = [](const Vec3& x, const Vec3& y) {
        return std::acos(std::clamp(Dot(x, y) / (Length(x) * Length(y)), -1.0f, 1.0f)) * 57.29578f;
      };
      const float ours = degrees(no, nr), uncorrected = degrees(f.normal, nr);
      worst = std::max(worst, ours);
      errors.push_back(ours);
      worstTangent = std::max(worstTangent, degrees(to, tr));
      sumOurs += ours, sumUncorrected += uncorrected;
      ++measured;
    }
    std::sort(errors.begin(), errors.end());
    constexpr double kPercentile = 0.95;
    const float p95 = errors.empty() ? 0 : errors[size_t(double(errors.size() - 1) * kPercentile)];
    std::printf("normals %s, %s: %d points (%d folded), worst %.3f deg, 95%% within %.3f deg (tangent "
                "worst %.3f), mean %.3f deg; uncorrected mean %.3f deg\n",
                sm30 ? "vs_3_0" : "vs_2_0", c.name, measured, folded, worst, p95, worstTangent,
                measured ? sumOurs / float(measured) : 0, measured ? sumUncorrected / float(measured) : 0);
    CHECK(finite, "%s: a non-finite, non-unit or non-orthogonal frame", c.name);
    if (c.limitDegrees >= 180) continue;  // folded or extreme: finite output is all that is asked
    CHECK(folded == 0, "%s: %d folded points in a case meant to be fold-free", c.name, folded);
    CHECK(measured > 50, "%s: only %d points", c.name, measured);
    CHECK((c.overlapping ? p95 : worst) <= c.limitDegrees, "%s: normal off by up to %.3f deg (95%% %.3f)",
          c.name, worst, p95);
    if (!c.overlapping)
      CHECK(worstTangent <= c.limitDegrees * 2, "%s: tangent off by up to %.3f deg", c.name, worstTangent);
    else
      CHECK(sumOurs / float(measured) <= 1.0f, "%s: mean error %.3f deg", c.name, sumOurs / float(measured));
    CHECK(sumOurs < sumUncorrected * 0.25f, "%s: the correction does not help enough", c.name);
  }
}

// The mesh-space unit map and displacement agree with the same ellipsoid built in world space.
void TestInMesh() {
  const Transform anchorWorld{EulerDegrees({5, -40, 170}), {1200, -3400, 560}, 1};
  const Transform skinToBone{EulerDegrees({90, 0, -12}), {-4, 60, 2}, 1.05f};  // mesh -> anchor
  const Transform chain{EulerDegrees({0, 10, 35}), {3.3f, 5.6f, 4.4f}, 1};        // anchor -> bone
  const Mat3 axes = EulerDegrees({0, 0, -35});
  const soft::Shape shape{{0, 2, 0}, {10, 0, 0}, {6, 5, 4}, 0.8f, 1.5f};
  const Vec3 offset{0.4f, -0.3f, 1.2f};
  const Transform boneToMesh = skinToBone.Inverted() * chain;
  const soft::MeshEllipsoid mesh = soft::InMesh(shape, axes, boneToMesh, offset);
  const Transform meshToWorld = anchorWorld * skinToBone;  // vertices follow the anchor
  const Transform boneWorld = anchorWorld * chain;
  const soft::UnitMap world = soft::MakeUnitMap(shape, boneWorld * Transform{axes, {}, 1});
  float worstWeight = 0;
  const Vec3 centreMesh = boneToMesh.Apply(axes * shape.centre);
  for (const Vec3& lattice : Lattice()) {
    const Vec3 p = centreMesh + lattice * 0.6f;
    worstWeight = std::max(worstWeight, std::fabs(soft::Weight(mesh.map, p, shape.falloff) -
                                                  soft::Weight(world, meshToWorld.Apply(p), shape.falloff)));
  }
  const Vec3 expected = boneWorld.ApplyDirection(offset) * shape.strength;
  const float displacementError = Length(meshToWorld.ApplyDirection(mesh.displacement) - expected);
  // world space is evaluated near 1e3 here: float error of the reference, not of the mesh map
  CHECK(worstWeight < 1e-3f, "weights differ by %g", worstWeight);
  CHECK(displacementError < 1e-4f, "displacement differs by %g", displacementError);
  CHECK(soft::Weight(mesh.map, centreMesh, shape.falloff) > 0.9999f, "centre weight");
  CHECK(Length(meshToWorld.Apply(mesh.centre) - boneWorld.Apply(axes * shape.centre)) < 1e-2f,
        "centre in mesh space");
}

}  // namespace

int main() {
  for (bool sm30 : {false, true}) {
    TestStructure(sm30);
    TestIdentity(sm30);
    TestDisplacement(sm30);
    TestNormals(sm30);
  }
  TestOutcomes();
  TestInMesh();
  if (g_failures) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("patch_test: all passed\n");
  return 0;
}
