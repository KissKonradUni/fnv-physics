// Reader for Direct3D 9 shader bytecode (shader model 2 and 3): the facts the census and the
// patcher need. Platform independent, unit-tested natively (tests/sm3_test.cpp).
//
// Token format (D3D9 driver documentation, "Shader Code Tokens"):
//   version token     0xFFFE0000 | major << 8 | minor (vertex), 0xFFFF0000 | ... (pixel)
//   instruction token opcode in bits 0-15, controls in 16-23, and from shader model 2 the number
//                     of following tokens in bits 24-27; bit 28 predicated
//   comment           opcode 0xFFFE, length in bits 16-30
//   end               0x0000FFFF
//   register token    number in bits 0-10, type in bits 28-30 | (bits 11-12 << 3), relative
//                     addressing in bit 13 (an address-register token follows, shader model 2+)
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace phys::sm3 {

inline constexpr uint32_t kEndToken = 0x0000FFFF;
inline constexpr uint32_t kCommentOpcode = 0xFFFE;
inline constexpr uint32_t kVertexVersionMask = 0xFFFE0000;
inline constexpr uint32_t kPixelVersionMask = 0xFFFF0000;
inline constexpr size_t kMaxTokens = 1 << 16;  // larger streams are rejected, not parsed

enum Opcode : uint16_t {
  kNop = 0, kMov = 1, kAdd = 2, kSub = 3, kMad = 4, kMul = 5, kRcp = 6, kRsq = 7, kDp3 = 8,
  kDp4 = 9, kMin = 10, kMax = 11, kSlt = 12, kSge = 13, kExp = 14, kLog = 15, kLit = 16,
  kDst = 17, kLrp = 18, kFrc = 19, kM4x4 = 20, kM4x3 = 21, kM3x4 = 22, kM3x3 = 23, kM3x2 = 24,
  kCall = 25, kCallNz = 26, kLoop = 27, kRet = 28, kEndLoop = 29, kLabel = 30, kDcl = 31,
  kPow = 32, kCrs = 33, kSgn = 34, kAbs = 35, kNrm = 36, kSinCos = 37, kRep = 38, kEndRep = 39,
  kIf = 40, kIfC = 41, kElse = 42, kEndIf = 43, kBreak = 44, kBreakC = 45, kMova = 46,
  kDefB = 47, kDefI = 48, kDef = 81,
};

enum RegisterType : uint8_t {
  kTemp = 0, kInput = 1, kConst = 2, kAddr = 3, kRastOut = 4, kAttrOut = 5, kOutput = 6,
  kConstInt = 7, kColorOut = 8, kDepthOut = 9, kSampler = 10, kConst2 = 11, kConst3 = 12,
  kConst4 = 13, kConstBool = 14, kLoopReg = 15, kTempFloat16 = 16, kMiscType = 17, kLabelReg = 18,
  kPredicate = 19,
};

enum Usage : uint8_t {
  kPosition = 0, kBlendWeight = 1, kBlendIndices = 2, kNormal = 3, kPSize = 4, kTexCoord = 5,
  kTangent = 6, kBinormal = 7, kTessFactor = 8, kPositionT = 9, kColor = 10, kFog = 11,
  kDepth = 12, kSample = 13,
};

inline uint16_t OpcodeOf(uint32_t token) { return uint16_t(token & 0xFFFF); }
inline uint32_t LengthOf(uint32_t token) { return (token >> 24) & 0x0F; }
inline uint32_t CommentLength(uint32_t token) { return (token >> 16) & 0x7FFF; }
inline uint32_t RegisterNumber(uint32_t token) { return token & 0x7FF; }
inline uint8_t RegisterTypeOf(uint32_t token) {
  return uint8_t(((token >> 28) & 0x7) | ((token >> 8) & 0x18));
}
inline bool IsRelative(uint32_t token) { return (token & 0x2000) != 0; }
inline uint32_t MakeRegister(uint8_t type, uint32_t number) {
  return 0x80000000u | (uint32_t(type & 0x7) << 28) | (uint32_t(type & 0x18) << 8) |
         (number & 0x7FF);
}

// One declared input or output (dcl).
struct Declaration {
  uint8_t usage = 0, usageIndex = 0, type = 0;
  uint32_t number = 0;
};

struct Info {
  bool ok = false;
  std::string error;  // why parsing stopped, when !ok
  bool vertex = false;
  uint8_t major = 0, minor = 0;
  size_t tokens = 0;        // including the version and end tokens
  uint32_t instructions = 0;  // real instructions (no dcl, def*, comments)
  uint32_t slots = 0;         // instruction slots, macros counted by their expansion
  int maxTemp = -1, maxConst = -1, maxConstInt = -1, maxConstBool = -1, maxAddr = -1;
  int maxDefConst = -1;           // highest c# set by def
  bool relativeConst = false;     // some c[a0.x + n] / c[aL + n] read
  int minRelativeBase = -1;       // the lowest n of those reads
  bool flowControl = false;       // loop, rep, if, call
  std::vector<Declaration> inputs, outputs;

  bool Declares(uint8_t usage, uint8_t usageIndex = 0) const {
    for (const Declaration& d : inputs)
      if (d.usage == usage && d.usageIndex == usageIndex) return true;
    return false;
  }
  bool Skinned() const { return Declares(kBlendIndices) || Declares(kBlendWeight); }
  // The input register of POSITION0, or -1.
  int PositionInput() const {
    for (const Declaration& d : inputs)
      if (d.usage == kPosition && d.usageIndex == 0 && d.type == kInput) return int(d.number);
    return -1;
  }
};

// Parses a token stream that ends with kEndToken; reads at most kMaxTokens tokens.
Info Parse(const uint32_t* tokens);

// The number of tokens up to and including the end token, or 0 when there is none within
// kMaxTokens (D3D9 creation calls pass no size).
size_t StreamLength(const uint32_t* tokens);

// 64-bit FNV-1a over the token stream, to name shaders in the census.
uint64_t Hash(const uint32_t* tokens, size_t count);

}  // namespace phys::sm3
