/* Compile-time check of src/d3d9_slots.h against the SDK's C vtables (no code generated). */
#define CINTERFACE
#define COBJMACROS
#include <stddef.h>
#include <d3d9.h>

#define SLOT(vtbl, method) (offsetof(vtbl, method) / sizeof(void*))
_Static_assert(SLOT(IDirect3D9Vtbl, CreateDevice) == 16, "IDirect3D9::CreateDevice");
_Static_assert(SLOT(IDirect3D9ExVtbl, CreateDeviceEx) == 20, "IDirect3D9Ex::CreateDeviceEx");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, Reset) == 16, "Reset");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, Present) == 17, "Present");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, BeginScene) == 41, "BeginScene");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, DrawPrimitive) == 81, "DrawPrimitive");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, DrawIndexedPrimitive) == 82, "DrawIndexedPrimitive");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, CreateVertexShader) == 91, "CreateVertexShader");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, SetVertexShader) == 92, "SetVertexShader");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, SetVertexShaderConstantF) == 94, "SetVertexShaderConstantF");
_Static_assert(SLOT(IDirect3DDevice9Vtbl, SetVertexShaderConstantI) == 96, "SetVertexShaderConstantI");
_Static_assert(SLOT(IDirect3DDevice9ExVtbl, CreateVertexShader) == 91, "Ex device layout");
