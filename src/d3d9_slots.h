// Virtual-table slots of the D3D9 interfaces we hook (d3d9.h declaration order).
// src/d3d9_slots_check.c checks every value against the SDK's C vtable structs at compile time.
#pragma once

namespace phys::d3d9slot {

// IDirect3D9 / IDirect3D9Ex
inline constexpr int kCreateDevice = 16;
inline constexpr int kCreateDeviceEx = 20;
// IDirect3DDevice9
inline constexpr int kReset = 16;
inline constexpr int kPresent = 17;
inline constexpr int kBeginScene = 41;
inline constexpr int kDrawPrimitive = 81;
inline constexpr int kDrawIndexedPrimitive = 82;
inline constexpr int kCreateVertexShader = 91;
inline constexpr int kSetVertexShader = 92;
inline constexpr int kSetVertexShaderConstantF = 94;
inline constexpr int kSetVertexShaderConstantI = 96;

}  // namespace phys::d3d9slot
