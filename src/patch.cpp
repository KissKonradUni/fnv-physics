#include "src/patch.h"

#include <algorithm>
#include <cstdint>
#include <array>
#include <bit>
#include <initializer_list>
#include <utility>

#include "src/sm3.h"

namespace phys::patch {
namespace {

using namespace sm3;

// Parameter-token fields (D3D9 driver documentation, "Destination / Source Parameter Token").
constexpr uint32_t kWriteMaskShift = 16;
constexpr uint32_t kMaskX = 0x1, kMaskY = 0x2, kMaskZ = 0x4, kMaskW = 0x8, kMaskXyz = 0x7, kMaskXyzw = 0xF;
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
bool IsInput(uint32_t token, uint32_t input) {
  return RegisterTypeOf(token) == kInput && RegisterNumber(token) == input;
}

// The input register of a declared usage (index 0), or -1.
int InputOf(const Info& info, uint8_t usage) {
  for (const Declaration& d : info.inputs)
    if (d.usage == usage && d.usageIndex == 0 && d.type == kInput) return int(d.number);
  return -1;
}

// The registers one patch uses.
struct Registers {
  uint32_t v = 0, n = 0, tangent = 0, binormal = 0;  // inputs
  uint32_t p = 0, nOut = 0, tOut = 0, bOut = 0;       // new temporaries (redirect targets)
  uint32_t a = 0, s = 0, g = 0;                       // scratch
};

// Emits the patch for `frame` after the declaration block `tokens[0, body)`.
std::vector<uint32_t> Build(const uint32_t* tokens, size_t body, const Registers& r, Frame frame) {
  const bool normal = frame != Frame::kPosition;
  const bool tangents = frame == Frame::kOrthogonalTangents || frame == Frame::kTangentFrame;
  const bool carried = frame == Frame::kTangentFrame;
  std::vector<uint32_t> out(tokens, tokens + body);
  auto emit = [&](uint16_t opcode, std::initializer_list<uint32_t> parameters) {
    out.push_back(Op(opcode, uint32_t(parameters.size())));
    out.insert(out.end(), parameters);
  };
  // c[aL + n]: the relative bit, then the address token (the loop counter, x)
  auto rel = [](uint32_t n, uint32_t swizzle, bool negate = false) {
    return std::array<uint32_t, 2>{Src(kConst, n, swizzle, negate) | kRelativeBit,
                                   Src(kLoopReg, 0, kSwizzleX)};
  };
  auto temp = [](uint32_t number, uint32_t swizzle = kSwizzleXyzw, bool negate = false) {
    return Src(kTemp, number, swizzle, negate);
  };
  auto input = [](uint32_t number) { return Src(kInput, number, kSwizzleXyzw); };
  constexpr uint32_t kSwizzleZ = 0xAA;
  const uint32_t base = kConstantBase, c = kFirstEllipsoid;
  const auto row0 = rel(c + 0, kSwizzleXyzw), row1 = rel(c + 1, kSwizzleXyzw), row2 = rel(c + 2, kSwizzleXyzw);
  const auto d = rel(c + 3, kSwizzleXyzw), falloff = rel(c + 3, kSwizzleW);
  const auto centreNegated = rel(c + 4, kSwizzleXyzw, true), amount = rel(c + 4, kSwizzleW);

  emit(kDef, {Dst(kConst, base, kMaskXyzw), std::bit_cast<uint32_t>(0.0f), std::bit_cast<uint32_t>(1.0f),
              std::bit_cast<uint32_t>(kEpsilon), std::bit_cast<uint32_t>(-2.0f)});
  emit(kMov, {Dst(kTemp, r.p, kMaskXyzw), input(r.v)});
  if (normal) emit(kMov, {Dst(kTemp, r.nOut, kMaskXyzw), input(r.n)});
  if (tangents) {
    emit(kMov, {Dst(kTemp, r.tOut, kMaskXyzw), input(r.tangent)});
    emit(kMov, {Dst(kTemp, r.bOut, kMaskXyzw), input(r.binormal)});
  }
  emit(kLoop, {Src(kLoopReg, 0, kSwizzleXyzw), Src(kConstInt, kLoopConstant, kSwizzleXyzw)});
  // u (a.xyz), |u|² (a.w), t (s.x), w (s.y)
  emit(kDp4, {Dst(kTemp, r.a, kMaskX), input(r.v), row0[0], row0[1]});
  emit(kDp4, {Dst(kTemp, r.a, kMaskY), input(r.v), row1[0], row1[1]});
  emit(kDp4, {Dst(kTemp, r.a, kMaskZ), input(r.v), row2[0], row2[1]});
  emit(kDp3, {Dst(kTemp, r.a, kMaskW), temp(r.a), temp(r.a)});
  emit(kAdd, {Dst(kTemp, r.s, kMaskX), Src(kConst, base, kSwizzleY), temp(r.a, kSwizzleW, true)});
  emit(kMax, {Dst(kTemp, r.s, kMaskX), temp(r.s, kSwizzleX), Src(kConst, base, kSwizzleX)});
  emit(kPow, {Dst(kTemp, r.s, kMaskY), temp(r.s, kSwizzleX), falloff[0], falloff[1]});
  emit(kMad, {Dst(kTemp, r.p, kMaskXyz), d[0], d[1], temp(r.s, kSwizzleY), temp(r.p)});
  if (normal) {
    // g = -2 f w / max(t, eps) (s.z), then ∇w = g Mᵀu (g register)
    emit(kMax, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleX), Src(kConst, base, kSwizzleZ)});
    emit(kRcp, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ)});
    emit(kMul, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ), temp(r.s, kSwizzleY)});
    emit(kMul, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ), falloff[0], falloff[1]});
    emit(kMul, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ), Src(kConst, base, kSwizzleW)});
    emit(kMul, {Dst(kTemp, r.g, kMaskXyz), row0[0], row0[1], temp(r.a, kSwizzleX)});
    emit(kMad, {Dst(kTemp, r.g, kMaskXyz), row1[0], row1[1], temp(r.a, kSwizzleY), temp(r.g)});
    emit(kMad, {Dst(kTemp, r.g, kMaskXyz), row2[0], row2[1], temp(r.a, kSwizzleZ), temp(r.g)});
    emit(kMul, {Dst(kTemp, r.g, kMaskXyz), temp(r.g), temp(r.s, kSwizzleZ)});
  }
  emit(kAdd, {Dst(kTemp, r.a, kMaskXyz), input(r.v), centreNegated[0], centreNegated[1]});  // v - C
  if (normal) {
    emit(kDp3, {Dst(kTemp, r.s, kMaskX), d[0], d[1], temp(r.nOut)});                     // D·n (running normal)
    emit(kDp3, {Dst(kTemp, r.s, kMaskW), temp(r.a), temp(r.nOut)});                      // (v-C)·n
    emit(kMad, {Dst(kTemp, r.s, kMaskX), temp(r.s, kSwizzleW), amount[0], amount[1], temp(r.s, kSwizzleX)});  // x·n
    emit(kDp3, {Dst(kTemp, r.s, kMaskW), d[0], d[1], temp(r.g)});                      // D·∇w
    emit(kMul, {Dst(kTemp, r.a, kMaskW), temp(r.a, kSwizzleW), temp(r.s, kSwizzleZ)}); // g|u|² = (v-C)·∇w
    emit(kMad, {Dst(kTemp, r.s, kMaskW), temp(r.a, kSwizzleW), amount[0], amount[1], temp(r.s, kSwizzleW)});  // x·∇w
    emit(kMad, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleY), amount[0], amount[1], temp(r.s, kSwizzleW)});  // a w + x·∇w
    emit(kAdd, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ), Src(kConst, base, kSwizzleY)});
    emit(kMax, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ), Src(kConst, base, kSwizzleZ)});
    emit(kRcp, {Dst(kTemp, r.s, kMaskZ), temp(r.s, kSwizzleZ)});
    emit(kMul, {Dst(kTemp, r.s, kMaskX), temp(r.s, kSwizzleX), temp(r.s, kSwizzleZ)});
    emit(kMad, {Dst(kTemp, r.nOut, kMaskXyz), temp(r.g), temp(r.s, kSwizzleX, true), temp(r.nOut)});
  }
  emit(kMul, {Dst(kTemp, r.s, kMaskY), temp(r.s, kSwizzleY), amount[0], amount[1]});   // a w
  emit(kMad, {Dst(kTemp, r.p, kMaskXyz), temp(r.a), temp(r.s, kSwizzleY), temp(r.p)});
  if (carried) {  // t += t a w + D (∇w·t) + (v - C) a (∇w·t)
    emit(kDp3, {Dst(kTemp, r.s, kMaskX), temp(r.g), input(r.tangent)});
    emit(kMad, {Dst(kTemp, r.tOut, kMaskXyz), input(r.tangent), temp(r.s, kSwizzleY), temp(r.tOut)});
    emit(kMad, {Dst(kTemp, r.tOut, kMaskXyz), d[0], d[1], temp(r.s, kSwizzleX), temp(r.tOut)});
    emit(kMul, {Dst(kTemp, r.s, kMaskX), temp(r.s, kSwizzleX), amount[0], amount[1]});
    emit(kMad, {Dst(kTemp, r.tOut, kMaskXyz), temp(r.a), temp(r.s, kSwizzleX), temp(r.tOut)});
  }
  out.push_back(Op(kEndLoop, 0));
  if (normal) {
    // once when there were ellipsoids: unit normal, tangent and binormal orthogonal to it
    emit(kLoop, {Src(kLoopReg, 0, kSwizzleXyzw), Src(kConstInt, kLoopConstant + 1, kSwizzleXyzw)});
    emit(kNrm, {Dst(kTemp, r.nOut, kMaskXyz), temp(r.nOut)});
    if (tangents) {
      // the tangent: the carried one (or the input), minus its part along the normal
      const uint32_t tangentSource = carried ? temp(r.tOut) : input(r.tangent);
      emit(kDp3, {Dst(kTemp, r.s, kMaskX), tangentSource, temp(r.nOut)});
      emit(kMad, {Dst(kTemp, r.tOut, kMaskXyz), temp(r.nOut), temp(r.s, kSwizzleX, true), tangentSource});
      emit(kNrm, {Dst(kTemp, r.tOut, kMaskXyz), temp(r.tOut)});
      // the binormal: the input minus its parts along the normal and the tangent
      emit(kDp3, {Dst(kTemp, r.s, kMaskX), input(r.binormal), temp(r.nOut)});
      emit(kMad, {Dst(kTemp, r.bOut, kMaskXyz), temp(r.nOut), temp(r.s, kSwizzleX, true), input(r.binormal)});
      emit(kDp3, {Dst(kTemp, r.s, kMaskX), temp(r.bOut), temp(r.tOut)});
      emit(kMad, {Dst(kTemp, r.bOut, kMaskXyz), temp(r.tOut), temp(r.s, kSwizzleX, true), temp(r.bOut)});
      emit(kNrm, {Dst(kTemp, r.bOut, kMaskXyz), temp(r.bOut)});
    }
    out.push_back(Op(kEndLoop, 0));
  }
  return out;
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
  if (info.maxConst >= int(kConstantBase) || info.maxDefConst >= int(kConstantBase))
    return result.outcome = Outcome::kConstants, result;
  if (info.maxConstInt >= 0) return result.outcome = Outcome::kIntegers, result;

  // the end of the declaration block: our def and code go there, before any instruction
  const size_t length = info.tokens;
  size_t body = 1;
  while (body + 1 < length) {
    const uint16_t opcode = OpcodeOf(tokens[body]);
    if (opcode != kCommentOpcode && !IsDeclaration(opcode)) break;
    body += 1 + (opcode == kCommentOpcode ? CommentLength(tokens[body]) : LengthOf(tokens[body]));
  }

  // inputs read with relative addressing cannot be redirected
  auto relativeRead = [&](int input) {
    bool relative = false;
    if (input >= 0)
      ForEachParameter(tokens, length, body, [&](size_t i, bool parameter) {
        if (parameter && IsInput(tokens[i], uint32_t(input)) && IsRelative(tokens[i])) relative = true;
      });
    return relative;
  };
  if (relativeRead(position)) return result.outcome = Outcome::kRelativeInput, result;
  const int normalInput = InputOf(info, kNormal), tangentInput = InputOf(info, kTangent),
            binormalInput = InputOf(info, kBinormal);
  const bool canNormal = normalInput >= 0 && !relativeRead(normalInput);
  const bool canTangents = canNormal && tangentInput >= 0 && binormalInput >= 0 &&
                           !relativeRead(tangentInput) && !relativeRead(binormalInput);

  // Register lifetimes in the game's straight-line code (no flow control): the first
  // instruction writing each temporary and the last reading each input. A game temporary first
  // written after an input's last read is empty until then and can carry that input's copy.
  std::vector<size_t> firstWrite(size_t(std::max(info.maxTemp + 1, 0)), SIZE_MAX);
  size_t lastRead[16] = {};
  {
    size_t i = body;
    while (i + 1 < length) {
      const uint32_t token = tokens[i];
      const uint16_t opcode = OpcodeOf(token);
      const size_t count = opcode == kCommentOpcode ? CommentLength(token) : LengthOf(token);
      if (opcode != kCommentOpcode && !IsDeclaration(opcode) && count > 0) {
        const uint32_t dst = tokens[i + 1];
        const uint32_t number = RegisterNumber(dst);
        if (RegisterTypeOf(dst) == kTemp && number < firstWrite.size() && firstWrite[number] == SIZE_MAX)
          firstWrite[number] = i;
        for (size_t q = i + 2; q <= i + count; ++q)
          if (RegisterTypeOf(tokens[q]) == kInput && RegisterNumber(tokens[q]) < 16)
            lastRead[RegisterNumber(tokens[q])] = i;
      }
      i += 1 + count;
    }
  }

  // the best frame that fits the temporaries and the slots
  for (Frame frame : {Frame::kTangentFrame, Frame::kOrthogonalTangents, Frame::kNormal, Frame::kPosition}) {
    const bool withTangents = frame == Frame::kTangentFrame || frame == Frame::kOrthogonalTangents;
    if (withTangents && !canTangents) continue;
    if (frame == Frame::kNormal && !canNormal) continue;
    Registers r;
    r.v = uint32_t(position);
    r.n = uint32_t(std::max(normalInput, 0));
    r.tangent = uint32_t(std::max(tangentInput, 0));
    r.binormal = uint32_t(std::max(binormalInput, 0));
    // copies: a game temporary free until after the input's last read, else a new one
    std::vector<bool> taken(firstWrite.size(), false);
    uint32_t next = uint32_t(info.maxTemp + 1);
    auto holder = [&](uint32_t input) {
      if (!info.flowControl)
        for (size_t k = 0; k < firstWrite.size(); ++k)
          if (!taken[k] && firstWrite[k] != SIZE_MAX && firstWrite[k] > lastRead[input]) {
            taken[k] = true;
            return uint32_t(k);
          }
      return next++;
    };
    if (withTangents) r.bOut = holder(r.binormal), r.tOut = holder(r.tangent);
    if (frame != Frame::kPosition) r.nOut = holder(r.n);
    r.p = holder(r.v);
    // scratch: any game temporaries not holding a copy (all are empty while our code runs)
    std::vector<uint32_t> scratch;
    for (size_t k = 0; k < firstWrite.size() && scratch.size() < size_t(kScratchTemps); ++k)
      if (!taken[k]) scratch.push_back(uint32_t(k));
    while (scratch.size() < size_t(kScratchTemps)) scratch.push_back(next++);
    r.a = scratch[0], r.s = scratch[1], r.g = scratch[2];
    if (int(next) > temps) continue;
    std::vector<uint32_t> out = Build(tokens, body, r, frame);
    const size_t shift = out.size() - body;
    out.insert(out.end(), tokens + body, tokens + length);
    // every later read of a copied input now reads its temporary
    ForEachParameter(tokens, length, body, [&](size_t index, bool parameter) {
      if (!parameter) return;
      const uint32_t token = tokens[index];
      if (IsInput(token, r.v))
        out[index + shift] = Retyped(token, kTemp, r.p);
      else if (frame != Frame::kPosition && IsInput(token, r.n))
        out[index + shift] = Retyped(token, kTemp, r.nOut);
      else if (withTangents && IsInput(token, r.tangent))
        out[index + shift] = Retyped(token, kTemp, r.tOut);
      else if (withTangents && IsInput(token, r.binormal))
        out[index + shift] = Retyped(token, kTemp, r.bOut);
    });
    if (Parse(out.data()).slots > slots) continue;
    result.tokens = std::move(out);
    result.frame = frame;
    result.firstTemp = r.p;
    result.newTemps = int(next) - (info.maxTemp + 1);
    result.outcome = Outcome::kPatched;
    result.ellipsoids = kMaxEllipsoids;
    return result;
  }
  result.outcome = info.maxTemp + 1 >= temps ? Outcome::kTemps : Outcome::kSlots;
  return result;
}

LoopConstant Loop(int count) {
  LoopConstant constant;
  constant.values[0] = count;                         // i0: iterations
  constant.values[1] = 0;                             // aL starts at 0
  constant.values[2] = int(kRegistersPerEllipsoid);   // and steps one ellipsoid
  constant.values[4] = count > 0 ? 1 : 0;             // i1: normalize once
  constant.values[5] = 0;
  constant.values[6] = 1;
  return constant;
}

const char* Describe(Frame frame) {
  switch (frame) {
    case Frame::kPosition: return "position";
    case Frame::kNormal: return "normal";
    case Frame::kOrthogonalTangents: return "orthogonal tangents";
    case Frame::kTangentFrame: return "tangent frame";
  }
  return "?";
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
