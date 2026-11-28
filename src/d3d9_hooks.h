// Hooks on the game's Direct3D 9 device (DESIGN.md §5 "Device access"; docs/game-map.md).
//
// The game loads D3D9.DLL itself and resolves Direct3DCreate9 / Direct3DCreate9Ex through its
// GetProcAddress import (decomp InitD3D9CreateFunctions 0x00E69410). We swap that import slot
// at plugin load, before the renderer starts, and hand back wrappers for those two names only.
// The wrappers patch CreateDevice(Ex) in the interface's virtual table; a created device gets
// the hooked methods below patched in its virtual table. Every patch keeps the previous pointer
// and calls it, so other hooks on the same slots keep working. No engine code is patched.
#pragma once
#include <cstdint>
#include <vector>

struct IDirect3DDevice9;
struct IDirect3DVertexShader9;

namespace phys::d3d9hook {

struct Listener {
  // Before a vertex shader is created: may write a replacement token stream into `out` and
  // return its ellipsoid cap (> 0). If the device refuses the replacement, the original is
  // created instead (and shaderCreated reports 0).
  int (*patchShader)(const uint32_t* tokens, std::vector<uint32_t>& out) = nullptr;
  // The device refused a patched stream (the original is created instead).
  void (*patchRefused)() = nullptr;
  // After a vertex shader was created successfully; `tokens` is the bytecode the game passed,
  // `ellipsoids` the cap of the patched stream the device got (0: unpatched).
  void (*shaderCreated)(IDirect3DVertexShader9* shader, const uint32_t* tokens,
                        int ellipsoids) = nullptr;
  // Before the call reaches the device (the pointer may be null); returns the shader to bind
  // instead (the same one to change nothing).
  IDirect3DVertexShader9* (*shaderSet)(IDirect3DDevice9* device,
                                       IDirect3DVertexShader9* shader) = nullptr;
  // Before DrawPrimitive / DrawIndexedPrimitive reaches the device.
  void (*beforeDraw)(IDirect3DDevice9* device, uint32_t primitives) = nullptr;
  // Someone (the engine, another mod) set vertex shader float constants; ours (through
  // SetVertexConstants) are not reported.
  void (*constantsSet)(uint32_t start, uint32_t count) = nullptr;
  // The same for integer constants (SetVertexShaderConstantI).
  void (*integerConstantsSet)(uint32_t start, uint32_t count) = nullptr;
  // Before BeginScene reaches the device: the game has finished its update for the frame by
  // the first one (world transforms are final, nothing is drawn yet).
  void (*beforeBeginScene)() = nullptr;
  // Around IDirect3DDevice9::Reset: release DEFAULT-pool resources before, recreate after.
  void (*beforeReset)() = nullptr;
  void (*afterReset)(bool succeeded) = nullptr;
};

// Installs the GetProcAddress import hook; false (and logged) when the import is missing.
bool Install(const Listener& listener);

// The game's device once created (null before).
IDirect3DDevice9* Device();

// SetVertexShaderConstantF straight to the device's original method (not reported to
// constantsSet). For the per-draw ellipsoid constants.
// CreateVertexShader straight to the device's original method: no patch, not reported.
long CreateUnpatchedVertexShader(IDirect3DDevice9* device, const uint32_t* tokens,
                                 IDirect3DVertexShader9** shader);

long SetVertexConstants(IDirect3DDevice9* device, uint32_t start, const float* data,
                        uint32_t count);
// SetVertexShaderConstantI likewise.
long SetVertexIntegerConstants(IDirect3DDevice9* device, uint32_t start, const int* data,
                               uint32_t count);

}  // namespace phys::d3d9hook
