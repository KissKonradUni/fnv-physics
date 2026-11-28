// Native tests of src/sm3: a hand-assembled skinned vs_3_0 stream and the edge cases.
#include "src/sm3.h"

#include <cstdio>
#include <cstring>
#include <vector>

using namespace phys::sm3;

namespace {

int g_failures = 0;
#define CHECK(condition)                                                    \
  do {                                                                      \
    if (!(condition)) {                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);       \
      ++g_failures;                                                         \
    }                                                                       \
  } while (0)

constexpr uint32_t kMaskAll = 0xF << 16;   // write mask .xyzw
constexpr uint32_t kSwizzleXyzw = 0xE4 << 16;
constexpr uint32_t kSwizzleXxxx = 0x00 << 16;
uint32_t Instruction(uint16_t opcode, uint32_t length) { return opcode | (length << 24); }
uint32_t Float(float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof bits);
  return bits;
}

// vs_3_0: dcl_position v0, dcl_blendindices v1, dcl_position o0, def c200, mova a0.x, v1.x,
// mul r0, c44[a0.x], v0, m4x4 o0, r0, c0, a comment, end.
std::vector<uint32_t> SkinnedShader() {
  return {
      0xFFFE0300,
      Instruction(kDcl, 2), 0x80000000 | kPosition, MakeRegister(kInput, 0) | kMaskAll,
      Instruction(kDcl, 2), 0x80000000 | kBlendIndices, MakeRegister(kInput, 1) | kMaskAll,
      Instruction(kDcl, 2), 0x80000000 | kPosition, MakeRegister(kOutput, 0) | kMaskAll,
      Instruction(kDef, 5), MakeRegister(kConst, 200) | kMaskAll, Float(1), Float(0), Float(0),
      Float(0),
      Instruction(kMova, 2), MakeRegister(kAddr, 0) | (0x1 << 16),
      MakeRegister(kInput, 1) | kSwizzleXxxx,
      Instruction(kMul, 4), MakeRegister(kTemp, 0) | kMaskAll,
      MakeRegister(kConst, 44) | 0x2000 | kSwizzleXyzw, MakeRegister(kAddr, 0) | kSwizzleXxxx,
      MakeRegister(kInput, 0) | kSwizzleXyzw,
      Instruction(kM4x4, 3), MakeRegister(kOutput, 0) | kMaskAll,
      MakeRegister(kTemp, 0) | kSwizzleXyzw, MakeRegister(kConst, 0) | kSwizzleXyzw,
      kCommentOpcode | (2 << 16), 0x12345678, 0x9ABCDEF0,
      kEndToken,
  };
}

void TestSkinned() {
  const std::vector<uint32_t> shader = SkinnedShader();
  CHECK(StreamLength(shader.data()) == shader.size());
  const Info info = Parse(shader.data());
  CHECK(info.ok);
  CHECK(info.vertex && info.major == 3 && info.minor == 0);
  CHECK(info.tokens == shader.size());
  CHECK(info.instructions == 3);
  CHECK(info.slots == 6);  // mova 1 + mul 1 + m4x4 4
  CHECK(info.maxTemp == 0);
  CHECK(info.maxConst == 200);
  CHECK(info.maxDefConst == 200);
  CHECK(info.relativeConst && info.minRelativeBase == 44);
  CHECK(info.maxAddr == 0);
  CHECK(!info.flowControl);
  CHECK(info.Skinned());
  CHECK(info.PositionInput() == 0);
  CHECK(info.inputs.size() == 2 && info.outputs.size() == 1);
}

void TestRegisterEncoding() {
  for (uint8_t type : {kTemp, kInput, kConst, kOutput, kConstInt, kSampler, kConstBool, kLoopReg,
                       kPredicate}) {
    const uint32_t token = MakeRegister(type, 1234 & 0x7FF);
    CHECK(RegisterTypeOf(token) == type);
    CHECK(RegisterNumber(token) == (1234 & 0x7FF));
    CHECK(!IsRelative(token));
  }
}

void TestRejections() {
  const uint32_t sm1[] = {0xFFFE0101, kEndToken};
  CHECK(!Parse(sm1).ok);
  const uint32_t notShader[] = {0x12345678, kEndToken};
  CHECK(!Parse(notShader).ok);
  CHECK(!Parse(nullptr).ok);
  const uint32_t pixel[] = {0xFFFF0300, kEndToken};
  const Info info = Parse(pixel);
  CHECK(info.ok && !info.vertex && info.instructions == 0);
}

void TestHash() {
  const std::vector<uint32_t> a = SkinnedShader();
  std::vector<uint32_t> b = a;
  CHECK(Hash(a.data(), a.size()) == Hash(b.data(), b.size()));
  b[1] ^= 1;
  CHECK(Hash(a.data(), a.size()) != Hash(b.data(), b.size()));
}

}  // namespace

int main() {
  TestSkinned();
  TestRegisterEncoding();
  TestRejections();
  TestHash();
  std::printf("sm3_test: %s\n", g_failures ? "FAILED" : "ok");
  return g_failures ? 1 : 0;
}
