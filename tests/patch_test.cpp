// Native tests of src/patch: synthetic skinned shaders are run before and after patching by a
// small shader-model-2/3 interpreter. With zero constants the outputs must be bit-identical;
// with ellipsoids they must equal the original shader fed p + Σ D·w(p), where w is
// soft::Weight (the CPU reference). Also the skip rules, the caps and the mesh-space math.
#include "src/patch.h"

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
  Dcl(s, kNormal, kInput, 3);
  if (o.sm30) {
    Dcl(s, kPosition, kOutput, 0);
    Dcl(s, kTexCoord, kOutput, 1);
    Dcl(s, kTexCoord, kOutput, 2);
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
  Vec4 position, texcoord;
};
// `loopCount` < 0: as many iterations as ellipsoids.
bool Execute(const std::vector<uint32_t>& code, bool sm30, const Vec3& p, int bone,
             const std::vector<patch::EllipsoidConstants>& ellipsoids, Outputs& out,
             int loopCount = -1) {
  Machine m;
  FillScene(m, bone);
  m.v[0] = {p.x, p.y, p.z, 1};
  const patch::LoopConstant loop = patch::Loop(loopCount < 0 ? int(ellipsoids.size()) : loopCount);
  std::memcpy(m.i[patch::kLoopConstant], loop.values, sizeof loop.values);
  for (size_t k = 0; k < ellipsoids.size(); ++k)
    for (uint32_t row = 0; row < patch::kRegistersPerEllipsoid; ++row)
      std::memcpy(m.c[patch::kFirstEllipsoid + patch::kRegistersPerEllipsoid * k + row].data(),
                  ellipsoids[k].rows[row], sizeof(Vec4));
  if (!Run(code, m)) return false;
  out.position = sm30 ? m.o[0] : m.oPos;
  out.texcoord = sm30 ? m.o[1] : m.o[0];
  return true;
}

std::vector<Vec3> Lattice() {
  std::vector<Vec3> points;
  for (int x = -6; x <= 6; ++x)
    for (int y = -6; y <= 6; ++y)
      for (int z = -6; z <= 6; ++z) points.push_back({x * 2.1f + 0.3f, y * 1.9f - 0.2f, z * 2.3f + 0.1f});
  return points;
}

// --- Tests ----------------------------------------------------------------------------------

void TestStructure(bool sm30) {
  const std::vector<uint32_t> original = MakeShader({.sm30 = sm30});
  const patch::Result result = patch::Patch(original.data());
  CHECK(result.outcome == patch::Outcome::kPatched, "%s", patch::Describe(result.outcome));
  CHECK(result.ellipsoids == patch::kMaxEllipsoids && patch::kMaxEllipsoids == 25, "cap %d", result.ellipsoids);
  const Info before = Parse(original.data()), after = Parse(result.tokens.data());
  CHECK(after.ok, "patched stream does not parse: %s", after.error.c_str());
  CHECK(after.maxTemp == before.maxTemp + patch::kTempsNeeded, "temps %d", after.maxTemp);
  // the body names c129..c133 relative to aL; the last iteration reaches c253
  CHECK(after.maxConst == int(patch::kFirstEllipsoid + patch::kRegistersPerEllipsoid - 1), "highest constant %d",
        after.maxConst);
  CHECK(patch::kFirstEllipsoid + patch::kRegistersPerEllipsoid * patch::kMaxEllipsoids <= patch::kConstantRegisters,
        "the last ellipsoid fits");
  CHECK(after.maxConstInt == int(patch::kLoopConstant) && after.flowControl, "loop on i0");
  CHECK(after.slots == before.slots + patch::kSlotsPatch, "slots %u", after.slots);
  CHECK(after.inputs.size() == before.inputs.size(), "declarations changed");
  CHECK(result.positionInput == 0 && result.firstTemp == uint32_t(before.maxTemp + 1), "registers");
  // no later instruction reads the position input except the patch's own mov and dp4s
  int positionReads = 0;
  for (size_t i = 1; i + 1 < result.tokens.size();) {
    const uint32_t token = result.tokens[i];
    const uint16_t opcode = OpcodeOf(token);
    const size_t length = opcode == kCommentOpcode ? CommentLength(token) : LengthOf(token);
    if (opcode != kCommentOpcode && opcode != kDcl && opcode != kDef)
      for (size_t p = i + 2; p <= i + length; ++p)
        if (RegisterTypeOf(result.tokens[p]) == kInput && RegisterNumber(result.tokens[p]) == 0 &&
            (result.tokens[p] & 0x80000000u))
          ++positionReads;
    i += 1 + length;
  }
  CHECK(positionReads == 1 + 4, "position input read %d times", positionReads);
}

void TestIdentity(bool sm30) {
  const std::vector<uint32_t> original = MakeShader({.sm30 = sm30});
  const patch::Result result = patch::Patch(original.data());
  int mismatches = 0, runs = 0;
  for (const Vec3& p : Lattice())
    for (int bone = 0; bone < 3; ++bone) {
      // no iteration, and every iteration over zero constants
      Outputs a, b, c;
      const std::vector<patch::EllipsoidConstants> zeros(size_t(patch::kMaxEllipsoids));
      const bool okA = Execute(original, sm30, p, bone, {}, a);
      const bool okB = Execute(result.tokens, sm30, p, bone, {}, b);
      const bool okC = Execute(result.tokens, sm30, p, bone, zeros, c);
      if (!okA || !okB || !okC) {
        CHECK(false, "interpreter: %s", g_error ? g_error : "?");
        return;
      }
      runs += 2;
      if (std::memcmp(&a, &b, sizeof a) != 0) ++mismatches;
      if (std::memcmp(&a, &c, sizeof a) != 0) ++mismatches;
    }
  CHECK(mismatches == 0, "%d of %d zero-constant runs differ from the original", mismatches, runs);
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
  CHECK(outcome({.extraTemp = 9}) == Outcome::kTemps, "r9 leaves 2 temporaries in vs_2_0");
  CHECK(outcome({.extraTemp = 8}) == Outcome::kPatched, "r8 leaves 3 temporaries in vs_2_0");
  CHECK(outcome({.sm30 = true, .extraTemp = 28}) == Outcome::kPatched, "vs_3_0 has 32");
  CHECK(outcome({.readConstant = 128}) == Outcome::kConstants, "c128 in use");
  CHECK(outcome({.readConstant = 127}) == Outcome::kPatched, "c127 is fine");
  CHECK(outcome({.integerConstant = true}) == Outcome::kIntegers, "integer constants in use");
  CHECK(outcome({.sm30 = true, .relativeInput = true}) == Outcome::kRelativeInput, "v[aL]");
  const uint32_t pixel[] = {0xFFFF0200, kEndToken};
  CHECK(patch::Patch(pixel).outcome == Outcome::kNotVertex, "pixel shader");
  const uint32_t sm1[] = {0xFFFE0101, kEndToken};
  CHECK(patch::Patch(sm1).outcome == Outcome::kUnparsed, "vs_1_1");

  // the patch takes kSlotsPatch slots whatever the count: it fits exactly at the limit
  const Info base = Parse(MakeShader({}).data());
  const int fits = int(patch::kSlots20 - base.slots - patch::kSlotsPatch);
  const patch::Result exact = patch::Patch(MakeShader({.paddingMovs = fits}).data());
  CHECK(exact.outcome == Outcome::kPatched && Parse(exact.tokens.data()).slots == patch::kSlots20,
        "fits at the slot limit");
  CHECK(outcome({.paddingMovs = fits + 1}) == Outcome::kSlots, "one slot over the limit");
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
