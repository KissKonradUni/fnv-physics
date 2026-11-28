#include "src/patch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <initializer_list>

#include "src/sm3.h"

namespace phys::patch {
namespace {

using namespace sm3;

// Parameter-token fields (D3D9 driver documentation, "Destination / Source Parameter Token").
constexpr uint32_t kWriteMaskShift = 16;
constexpr uint32_t kMaskX = 0x1, kMaskY = 0x2, kMaskZ = 0x4, kMaskXyz = 0x7, kMaskXyzw = 0xF;
constexpr uint32_t kSwizzleShift = 16;
constexpr uint32_t kSwizzleXyzw = 0xE4;  // identity
constexpr uint32_t kSwizzleX = 0x00, kSwizzleY = 0x55, kSwizzleW = 0xFF;  // replicate
constexpr uint32_t kSourceNegate = 1u << 24;  // D3DSPSM_NEG << D3DSP_SRCMOD_SHIFT
constexpr uint32_t kRelativeBit = 0x2000;     // D3DSHADER_ADDRMODE_RELATIVE
constexpr uint32_t kLengthShift = 24;         // instruction length (shader model 2+)
constexpr uint32_t kRegisterTypeMask = 0x70001800;  // type bits 28-30 and 11-12
constexpr uint32_t kRegisterNumberMask = 0x7FF;

uint32_t Op(uint16_t opcode, uint32_t length) { return opcode | (length << kLengthShift); }
uint32_t Dst(uint8_t type, uint32_t number, uint32_t mask) {
  return MakeRegister(type, number) | (mask << kWriteMaskShift);
}
uint32_t Src(uint8_t type, uint32_t number, uint32_t swizzle, bool negate = false) {
  return MakeRegister(type, number) | (swizzle << kSwizzleShift) | (negate ? kSourceNegate : 0);
}
uint32_t Retyped(uint32_t token, uint8_t type, uint32_t number) {
  const uint32_t fields = MakeRegister(type, number) & (kRegisterTypeMask | kRegisterNumberMask);
  return (token & ~(kRegisterTypeMask | kRegisterNumberMask)) | fields;
}
bool IsDeclaration(uint16_t opcode) {
  return opcode == kDcl || opcode == kDef || opcode == kDefI || opcode == kDefB;
}
bool IsPosition(uint32_t token, uint32_t position) {
  return RegisterTypeOf(token) == kInput && RegisterNumber(token) == position;
}

// Calls `visit(index, isParameter)` for each token of each instruction after the version
// token: parameters of real instructions get true, everything else (instruction tokens,
// comments, dcl/def operands and literals) false. Stops at the end token.
template <typename Visit>
void ForEachParameter(const uint32_t* tokens, size_t length, size_t from, Visit visit) {
  size_t i = from;
  while (i + 1 < length) {
    const uint32_t token = tokens[i];
    const uint16_t opcode = OpcodeOf(token);
    const size_t count = opcode == kCommentOpcode ? CommentLength(token) : LengthOf(token);
    const bool parameters = opcode != kCommentOpcode && !IsDeclaration(opcode);
    for (size_t p = i + 1; p <= i + count && p + 1 < length; ++p) visit(p, parameters);
    i += 1 + count;
  }
}

}  // namespace

const char* Describe(Outcome outcome) {
  switch (outcome) {
    case Outcome::kPatched: return "patched";
    case Outcome::kNotVertex: return "not a vertex shader";
    case Outcome::kUnparsed: return "unparsed";
    case Outcome::kNotSkinned: return "not skinned";
    case Outcome::kNoPosition: return "no position input";
    case Outcome::kRelativeInput: return "relative input read";
    case Outcome::kTemps: return "no free temporaries";
    case Outcome::kSlots: return "no instruction slots";
    case Outcome::kConstants: return "uses c128+";
    case Outcome::kIntegers: return "uses integer constants";
  }
  return "?";
}

Result Patch(const uint32_t* tokens) {
  Result result;
  const Info info = Parse(tokens);
  if (!info.ok) {
    result.outcome = info.error == "not a shader version token" ? Outcome::kNotVertex
                                                                : Outcome::kUnparsed;
    return result;
  }
  if (!info.vertex) return result.outcome = Outcome::kNotVertex, result;
  if (!info.Skinned()) return result.outcome = Outcome::kNotSkinned, result;
  const int position = info.PositionInput();
  if (position < 0) return result.outcome = Outcome::kNoPosition, result;
  result.positionInput = uint32_t(position);

  const bool sm30 = info.major >= 3;
  const int temps = sm30 ? kTemps30 : kTemps20;
  const uint32_t slots = sm30 ? kSlots30 : kSlots20;
  if (info.maxTemp + kTempsNeeded >= temps) return result.outcome = Outcome::kTemps, result;
  if (info.maxConst >= int(kConstantBase) || info.maxDefConst >= int(kConstantBase))
    return result.outcome = Outcome::kConstants, result;
  if (info.maxConstInt >= 0) return result.outcome = Outcome::kIntegers, result;
  if (info.slots + kSlotsPatch > slots) return result.outcome = Outcome::kSlots, result;

  // the end of the declaration block: our def and code go there, before any instruction
  const size_t length = info.tokens;
  size_t body = 1;
  while (body + 1 < length) {
    const uint16_t opcode = OpcodeOf(tokens[body]);
    if (opcode != kCommentOpcode && !IsDeclaration(opcode)) break;
    body += 1 + (opcode == kCommentOpcode ? CommentLength(tokens[body]) : LengthOf(tokens[body]));
  }

  bool relative = false;
  ForEachParameter(tokens, length, body, [&](size_t p, bool parameter) {
    if (parameter && IsPosition(tokens[p], result.positionInput) && IsRelative(tokens[p]))
      relative = true;
  });
  if (relative) return result.outcome = Outcome::kRelativeInput, result;

  // p: the displaced position; u, t: scratch. Every weight is taken at the bind position (the
  // input), so overlapping ellipsoids add up independently of their order.
  const uint32_t v = result.positionInput;
  const uint32_t p = uint32_t(info.maxTemp + 1), u = p + 1, t = p + 2;
  result.firstTemp = p;
  // c[aL + n]: the relative bit, then the address token (the loop counter, x)
  auto rel = [](uint32_t n, uint32_t swizzle, bool negate = false) {
    return std::array<uint32_t, 2>{Src(kConst, n, swizzle, negate) | kRelativeBit,
                                   Src(kLoopReg, 0, kSwizzleX)};
  };
  std::vector<uint32_t>& out = result.tokens;
  out.reserve(length + 64);
  out.insert(out.end(), tokens, tokens + body);
  out.insert(out.end(), {Op(kDef, 5), Dst(kConst, kConstantBase, kMaskXyzw), std::bit_cast<uint32_t>(0.0f),
                         std::bit_cast<uint32_t>(1.0f), std::bit_cast<uint32_t>(0.0f),
                         std::bit_cast<uint32_t>(0.0f)});
  out.insert(out.end(), {Op(kMov, 2), Dst(kTemp, p, kMaskXyzw), Src(kInput, v, kSwizzleXyzw)});
  out.insert(out.end(), {Op(kLoop, 2), Src(kLoopReg, 0, kSwizzleXyzw), Src(kConstInt, kLoopConstant, kSwizzleXyzw)});
  auto emit = [&](uint16_t opcode, std::initializer_list<uint32_t> parameters) {
    out.push_back(Op(opcode, uint32_t(parameters.size())));
    out.insert(out.end(), parameters);
  };
  const uint32_t c = kFirstEllipsoid;
  const auto row0 = rel(c + 0, kSwizzleXyzw), row1 = rel(c + 1, kSwizzleXyzw), row2 = rel(c + 2, kSwizzleXyzw);
  const auto falloff = rel(c + 3, kSwizzleW), displacement = rel(c + 3, kSwizzleXyzw);
  const auto centre = rel(c + 4, kSwizzleXyzw, true), inflate = rel(c + 4, kSwizzleW);
  emit(kDp4, {Dst(kTemp, u, kMaskX), Src(kInput, v, kSwizzleXyzw), row0[0], row0[1]});
  emit(kDp4, {Dst(kTemp, u, kMaskY), Src(kInput, v, kSwizzleXyzw), row1[0], row1[1]});
  emit(kDp4, {Dst(kTemp, u, kMaskZ), Src(kInput, v, kSwizzleXyzw), row2[0], row2[1]});
  emit(kDp3, {Dst(kTemp, t, kMaskX), Src(kTemp, u, kSwizzleXyzw), Src(kTemp, u, kSwizzleXyzw)});
  emit(kAdd, {Dst(kTemp, t, kMaskX), Src(kConst, kConstantBase, kSwizzleY), Src(kTemp, t, kSwizzleX, true)});
  emit(kMax, {Dst(kTemp, t, kMaskX), Src(kTemp, t, kSwizzleX), Src(kConst, kConstantBase, kSwizzleX)});
  emit(kPow, {Dst(kTemp, t, kMaskX), Src(kTemp, t, kSwizzleX), falloff[0], falloff[1]});
  emit(kMad, {Dst(kTemp, p, kMaskXyz), displacement[0], displacement[1], Src(kTemp, t, kSwizzleX),
              Src(kTemp, p, kSwizzleXyzw)});
  emit(kAdd, {Dst(kTemp, u, kMaskXyz), Src(kInput, v, kSwizzleXyzw), centre[0], centre[1]});
  emit(kMul, {Dst(kTemp, t, kMaskY), Src(kTemp, t, kSwizzleX), inflate[0], inflate[1]});
  emit(kMad, {Dst(kTemp, p, kMaskXyz), Src(kTemp, u, kSwizzleXyzw), Src(kTemp, t, kSwizzleY),
              Src(kTemp, p, kSwizzleXyzw)});
  out.push_back(Op(kEndLoop, 0));
  const size_t shift = out.size() - body;
  out.insert(out.end(), tokens + body, tokens + length);
  ForEachParameter(tokens, length, body, [&](size_t index, bool parameter) {
    if (parameter && IsPosition(tokens[index], result.positionInput))
      out[index + shift] = Retyped(tokens[index], kTemp, p);
  });
  result.outcome = Outcome::kPatched;
  result.ellipsoids = kMaxEllipsoids;
  return result;
}

LoopConstant Loop(int count) {
  LoopConstant constant;
  constant.values[0] = count;                         // iterations
  constant.values[1] = 0;                             // aL starts at 0
  constant.values[2] = int(kRegistersPerEllipsoid);   // and steps one ellipsoid
  return constant;
}

EllipsoidConstants Pack(const soft::MeshEllipsoid& ellipsoid) {
  EllipsoidConstants constants;
  const soft::UnitMap& map = ellipsoid.map;
  const float offset[3] = {map.offset.x, map.offset.y, map.offset.z};
  for (int row = 0; row < 3; ++row) {
    for (int column = 0; column < 3; ++column) constants.rows[row][column] = map.linear.m[row][column];
    constants.rows[row][3] = offset[row];
  }
  const Vec3& d = ellipsoid.displacement;
  const Vec3& c = ellipsoid.centre;
  constants.rows[3][0] = d.x, constants.rows[3][1] = d.y, constants.rows[3][2] = d.z;
  constants.rows[3][3] = ellipsoid.falloff;
  constants.rows[4][0] = c.x, constants.rows[4][1] = c.y, constants.rows[4][2] = c.z;
  constants.rows[4][3] = ellipsoid.inflate;
  return constants;
}

}  // namespace phys::patch
