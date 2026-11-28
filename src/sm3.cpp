#include "src/sm3.h"

#include <algorithm>

namespace phys::sm3 {
namespace {

// Instruction slots a vertex-shader instruction takes (D3D9 reference, "Instruction slots" of
// each vs_2_0 instruction); 1 for anything not listed.
uint32_t Slots(uint16_t opcode) {
  switch (opcode) {
    case kExp: case kLog: return 10;
    case kSinCos: return 8;
    case kM4x4: case kM3x4: return 4;
    case kM4x3: case kM3x3: case kLit: case kNrm: case kPow: case kSgn: case kCallNz:
    case kLoop: case kRep: case kIf: case kIfC: return 3;
    case kM3x2: case kCrs: case kLrp: case kCall: case kEndLoop: case kEndRep: return 2;
    case kLabel: return 0;
    default: return 1;
  }
}

bool IsFlowControl(uint16_t opcode) {
  switch (opcode) {
    case kLoop: case kRep: case kIf: case kIfC: case kCall: case kCallNz: case kBreak:
    case kBreakC: return true;
    default: return false;
  }
}

void NoteRegister(Info& info, uint32_t token, bool relative, int32_t relativeBase) {
  const int number = int(RegisterNumber(token));
  switch (RegisterTypeOf(token)) {
    case kTemp: info.maxTemp = std::max(info.maxTemp, number); break;
    case kConst:
      info.maxConst = std::max(info.maxConst, number);
      if (relative) {
        info.relativeConst = true;
        if (info.minRelativeBase < 0 || relativeBase < info.minRelativeBase)
          info.minRelativeBase = relativeBase;
      }
      break;
    case kConstInt: info.maxConstInt = std::max(info.maxConstInt, number); break;
    case kConstBool: info.maxConstBool = std::max(info.maxConstBool, number); break;
    case kAddr: info.maxAddr = std::max(info.maxAddr, number); break;
    default: break;
  }
}

}  // namespace

size_t StreamLength(const uint32_t* tokens) {
  if (!tokens) return 0;
  size_t i = 1;  // past the version token
  while (i < kMaxTokens) {
    const uint32_t token = tokens[i];
    if (token == kEndToken) return i + 1;
    if (OpcodeOf(token) == kCommentOpcode)
      i += 1 + CommentLength(token);
    else
      i += 1 + LengthOf(token);
  }
  return 0;
}

Info Parse(const uint32_t* tokens) {
  Info info;
  if (!tokens) {
    info.error = "no bytecode";
    return info;
  }
  const uint32_t version = tokens[0];
  if ((version & 0xFFFF0000) == kVertexVersionMask)
    info.vertex = true;
  else if ((version & 0xFFFF0000) != kPixelVersionMask) {
    info.error = "not a shader version token";
    return info;
  }
  info.major = uint8_t((version >> 8) & 0xFF);
  info.minor = uint8_t(version & 0xFF);
  if (info.major < 2) {
    // shader model 1 has no instruction length field: not supported
    info.error = "shader model 1";
    return info;
  }

  const size_t length = StreamLength(tokens);
  if (!length) {
    info.error = "no end token";
    return info;
  }
  info.tokens = length;

  size_t i = 1;
  while (i + 1 < length) {
    const uint32_t token = tokens[i];
    const uint16_t opcode = OpcodeOf(token);
    if (opcode == kCommentOpcode) {
      i += 1 + CommentLength(token);
      continue;
    }
    const uint32_t count = LengthOf(token);
    const size_t first = i + 1, end = first + count;
    if (end > length - 1) {
      info.error = "instruction runs past the end token";
      return info;
    }

    if (opcode == kDcl) {
      if (count != 2) {
        info.error = "dcl with an unexpected length";
        return info;
      }
      const uint32_t usageToken = tokens[first], reg = tokens[first + 1];
      Declaration d;
      d.usage = uint8_t(usageToken & 0x1F);
      d.usageIndex = uint8_t((usageToken >> 16) & 0xF);
      d.type = RegisterTypeOf(reg);
      d.number = RegisterNumber(reg);
      if (d.type == kInput)
        info.inputs.push_back(d);
      else if (d.type == kOutput)
        info.outputs.push_back(d);
    } else if (opcode == kDef || opcode == kDefI || opcode == kDefB) {
      // a register, then literal values (not registers)
      const uint32_t reg = tokens[first];
      if (opcode == kDef && RegisterTypeOf(reg) == kConst)
        info.maxDefConst = std::max(info.maxDefConst, int(RegisterNumber(reg)));
      NoteRegister(info, reg, false, 0);
    } else {
      ++info.instructions;
      info.slots += Slots(opcode);
      if (IsFlowControl(opcode)) info.flowControl = true;
      for (size_t p = first; p < end; ++p) {
        const uint32_t reg = tokens[p];
        // shader model 2+: a relative reference is followed by its address-register token
        const bool relative = IsRelative(reg) && p + 1 < end;
        NoteRegister(info, reg, relative, int32_t(RegisterNumber(reg)));
        if (relative) {
          NoteRegister(info, tokens[p + 1], false, 0);
          ++p;
        }
      }
    }
    i = end;
  }
  info.ok = true;
  return info;
}

uint64_t Hash(const uint32_t* tokens, size_t count) {
  uint64_t hash = 0xCBF29CE484222325ull;  // FNV-1a 64 offset basis
  const auto* bytes = reinterpret_cast<const uint8_t*>(tokens);
  for (size_t i = 0; i < count * sizeof(uint32_t); ++i) {
    hash ^= bytes[i];
    hash *= 0x100000001B3ull;  // FNV-1a 64 prime
  }
  return hash;
}

}  // namespace phys::sm3
