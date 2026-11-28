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

struct IDirect3DDevice9;
struct IDirect3DVertexShader9;

namespace phys::d3d9hook {

struct Listener {
  // After a vertex shader was created successfully; `tokens` is the bytecode the game passed.
  void (*shaderCreated)(IDirect3DVertexShader9* shader, const uint32_t* tokens) = nullptr;
  // Before the call reaches the device (the pointer may be null).
  void (*shaderSet)(IDirect3DVertexShader9* shader) = nullptr;
  // Before DrawPrimitive / DrawIndexedPrimitive reaches the device.
  void (*beforeDraw)(uint32_t primitives) = nullptr;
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

}  // namespace phys::d3d9hook
