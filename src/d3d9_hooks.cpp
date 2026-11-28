#include "src/d3d9_hooks.h"

#include <windows.h>

#include <d3d9.h>

#include <cstring>
#include <vector>

#include "src/d3d9_slots.h"
#include "src/iat.h"
#include "src/log.h"

namespace phys::d3d9hook {
namespace {

Listener g_listener;
IDirect3DDevice9* g_device = nullptr;

using GetProcAddressFn = FARPROC(WINAPI*)(HMODULE, LPCSTR);
using Direct3DCreate9Fn = IDirect3D9*(WINAPI*)(UINT);
using Direct3DCreate9ExFn = HRESULT(WINAPI*)(UINT, IDirect3D9Ex**);
GetProcAddressFn g_getProcAddress = nullptr;
Direct3DCreate9Fn g_create9 = nullptr;
Direct3DCreate9ExFn g_create9Ex = nullptr;

// Writes one virtual-table entry; returns the previous one.
void* PatchSlot(void** vtable, int slot, void* replacement) {
  DWORD old = 0;
  if (!VirtualProtect(&vtable[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return nullptr;
  void* previous = InterlockedExchangePointer(&vtable[slot], replacement);
  VirtualProtect(&vtable[slot], sizeof(void*), old, &old);
  return previous;
}

// Originals per patched virtual table. DXVK uses one class for IDirect3D9 and IDirect3D9Ex and
// one for both device kinds, but nothing guarantees that: up to a few tables are tracked.
constexpr int kMaxTables = 4;

template <typename Originals>
struct Tables {
  void** vtables[kMaxTables] = {};
  Originals originals[kMaxTables] = {};
  int count = 0;
  // The originals of the object's table, or null when that table was never patched.
  const Originals* Of(void* object) const {
    void** vtable = *static_cast<void***>(object);
    for (int i = 0; i < count; ++i)
      if (vtables[i] == vtable) return &originals[i];
    return nullptr;
  }
  // A new slot for this table, or null when it is already patched or the list is full.
  Originals* Add(void* object) {
    void** vtable = *static_cast<void***>(object);
    if (Of(object) || count == kMaxTables) return nullptr;
    vtables[count] = vtable;
    return &originals[count++];
  }
};

// --- Device -------------------------------------------------------------------------------
using CreateVertexShaderFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const DWORD*,
                                                         IDirect3DVertexShader9**);
using SetVertexShaderFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, IDirect3DVertexShader9*);
using DrawPrimitiveFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT,
                                                    UINT);
using DrawIndexedPrimitiveFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE,
                                                           INT, UINT, UINT, UINT, UINT);
using SetVertexShaderConstantFFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT,
                                                                const float*, UINT);
using SetVertexShaderConstantIFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT,
                                                                const int*, UINT);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using BeginSceneFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
struct DeviceOriginals {
  ResetFn reset;
  BeginSceneFn beginScene;
  CreateVertexShaderFn createVertexShader;
  SetVertexShaderFn setVertexShader;
  DrawPrimitiveFn drawPrimitive;
  DrawIndexedPrimitiveFn drawIndexedPrimitive;
  SetVertexShaderConstantFFn setVertexShaderConstantF;
  SetVertexShaderConstantIFn setVertexShaderConstantI;
};
Tables<DeviceOriginals> g_deviceTables;

HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice9* self, D3DPRESENT_PARAMETERS* parameters) {
  if (g_listener.beforeReset) g_listener.beforeReset();
  const HRESULT result = g_deviceTables.Of(self)->reset(self, parameters);
  PHYS_LOG("d3d9: Reset -> %08lX", static_cast<unsigned long>(result));
  if (g_listener.afterReset) g_listener.afterReset(SUCCEEDED(result));
  return result;
}

HRESULT STDMETHODCALLTYPE BeginSceneHook(IDirect3DDevice9* self) {
  if (g_listener.beforeBeginScene) g_listener.beforeBeginScene();
  return g_deviceTables.Of(self)->beginScene(self);
}

HRESULT STDMETHODCALLTYPE CreateVertexShaderHook(IDirect3DDevice9* self, const DWORD* function,
                                                 IDirect3DVertexShader9** shader) {
  const CreateVertexShaderFn create = g_deviceTables.Of(self)->createVertexShader;
  int ellipsoids = 0;
  HRESULT result = E_FAIL;
  if (g_listener.patchShader && function && shader) {
    std::vector<uint32_t> patched;
    ellipsoids = g_listener.patchShader(reinterpret_cast<const uint32_t*>(function), patched);
    if (ellipsoids > 0) {
      result = create(self, reinterpret_cast<const DWORD*>(patched.data()), shader);
      if (FAILED(result)) {
        // fail to vanilla: the device refused our stream
        static int logged = 0;
        if (logged++ < 8)
          PHYS_LOG("d3d9: patched vertex shader refused (%08lX); created unpatched",
                   static_cast<unsigned long>(result));
        ellipsoids = 0;
        if (g_listener.patchRefused) g_listener.patchRefused();
      }
    }
  }
  if (ellipsoids == 0) result = create(self, function, shader);
  if (SUCCEEDED(result) && shader && *shader && g_listener.shaderCreated)
    g_listener.shaderCreated(*shader, reinterpret_cast<const uint32_t*>(function), ellipsoids);
  return result;
}

HRESULT STDMETHODCALLTYPE SetVertexShaderConstantFHook(IDirect3DDevice9* self, UINT start,
                                                       const float* data, UINT count) {
  if (g_listener.constantsSet) g_listener.constantsSet(start, count);
  return g_deviceTables.Of(self)->setVertexShaderConstantF(self, start, data, count);
}

HRESULT STDMETHODCALLTYPE SetVertexShaderConstantIHook(IDirect3DDevice9* self, UINT start,
                                                       const int* data, UINT count) {
  if (g_listener.integerConstantsSet) g_listener.integerConstantsSet(start, count);
  return g_deviceTables.Of(self)->setVertexShaderConstantI(self, start, data, count);
}

HRESULT STDMETHODCALLTYPE SetVertexShaderHook(IDirect3DDevice9* self,
                                              IDirect3DVertexShader9* shader) {
  if (g_listener.shaderSet) shader = g_listener.shaderSet(self, shader);
  return g_deviceTables.Of(self)->setVertexShader(self, shader);
}

HRESULT STDMETHODCALLTYPE DrawPrimitiveHook(IDirect3DDevice9* self, D3DPRIMITIVETYPE type,
                                            UINT start, UINT primitives) {
  if (g_listener.beforeDraw) g_listener.beforeDraw(self, primitives);
  return g_deviceTables.Of(self)->drawPrimitive(self, type, start, primitives);
}

HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveHook(IDirect3DDevice9* self, D3DPRIMITIVETYPE type,
                                                   INT baseVertex, UINT minIndex, UINT vertices,
                                                   UINT startIndex, UINT primitives) {
  if (g_listener.beforeDraw) g_listener.beforeDraw(self, primitives);
  return g_deviceTables.Of(self)->drawIndexedPrimitive(self, type, baseVertex, minIndex, vertices,
                                                       startIndex, primitives);
}

void PatchDevice(IDirect3DDevice9* device) {
  g_device = device;
  DeviceOriginals* originals = g_deviceTables.Add(device);
  if (!originals) return;  // this table is patched already
  void** vtable = *reinterpret_cast<void***>(device);
  originals->reset = reinterpret_cast<ResetFn>(
      PatchSlot(vtable, d3d9slot::kReset, reinterpret_cast<void*>(&ResetHook)));
  originals->beginScene = reinterpret_cast<BeginSceneFn>(
      PatchSlot(vtable, d3d9slot::kBeginScene, reinterpret_cast<void*>(&BeginSceneHook)));
  originals->createVertexShader = reinterpret_cast<CreateVertexShaderFn>(PatchSlot(
      vtable, d3d9slot::kCreateVertexShader, reinterpret_cast<void*>(&CreateVertexShaderHook)));
  originals->setVertexShader = reinterpret_cast<SetVertexShaderFn>(PatchSlot(
      vtable, d3d9slot::kSetVertexShader, reinterpret_cast<void*>(&SetVertexShaderHook)));
  originals->drawPrimitive = reinterpret_cast<DrawPrimitiveFn>(PatchSlot(
      vtable, d3d9slot::kDrawPrimitive, reinterpret_cast<void*>(&DrawPrimitiveHook)));
  originals->drawIndexedPrimitive = reinterpret_cast<DrawIndexedPrimitiveFn>(
      PatchSlot(vtable, d3d9slot::kDrawIndexedPrimitive,
                reinterpret_cast<void*>(&DrawIndexedPrimitiveHook)));
  originals->setVertexShaderConstantF = reinterpret_cast<SetVertexShaderConstantFFn>(
      PatchSlot(vtable, d3d9slot::kSetVertexShaderConstantF,
                reinterpret_cast<void*>(&SetVertexShaderConstantFHook)));
  originals->setVertexShaderConstantI = reinterpret_cast<SetVertexShaderConstantIFn>(
      PatchSlot(vtable, d3d9slot::kSetVertexShaderConstantI,
                reinterpret_cast<void*>(&SetVertexShaderConstantIHook)));
  PHYS_LOG("d3d9: device %p hooked (vtable %p)", static_cast<void*>(device),
           static_cast<void*>(vtable));
}

// --- Interface ----------------------------------------------------------------------------
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                   D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using CreateDeviceExFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND,
                                                     DWORD, D3DPRESENT_PARAMETERS*,
                                                     D3DDISPLAYMODEEX*, IDirect3DDevice9Ex**);
struct InterfaceOriginals {
  CreateDeviceFn createDevice;
  CreateDeviceExFn createDeviceEx;  // null for a plain IDirect3D9 table
};
Tables<InterfaceOriginals> g_interfaceTables;

HRESULT STDMETHODCALLTYPE CreateDeviceHook(IDirect3D9* self, UINT adapter, D3DDEVTYPE type,
                                           HWND window, DWORD flags,
                                           D3DPRESENT_PARAMETERS* parameters,
                                           IDirect3DDevice9** device) {
  const HRESULT result = g_interfaceTables.Of(self)->createDevice(self, adapter, type, window,
                                                                  flags, parameters, device);
  PHYS_LOG("d3d9: CreateDevice -> %08lX", static_cast<unsigned long>(result));
  if (SUCCEEDED(result) && device && *device) PatchDevice(*device);
  return result;
}

HRESULT STDMETHODCALLTYPE CreateDeviceExHook(IDirect3D9Ex* self, UINT adapter, D3DDEVTYPE type,
                                             HWND window, DWORD flags,
                                             D3DPRESENT_PARAMETERS* parameters,
                                             D3DDISPLAYMODEEX* mode, IDirect3DDevice9Ex** device) {
  const HRESULT result = g_interfaceTables.Of(self)->createDeviceEx(
      self, adapter, type, window, flags, parameters, mode, device);
  PHYS_LOG("d3d9: CreateDeviceEx -> %08lX", static_cast<unsigned long>(result));
  if (SUCCEEDED(result) && device && *device) PatchDevice(*device);
  return result;
}

void PatchInterface(IDirect3D9* object, bool ex) {
  InterfaceOriginals* originals = g_interfaceTables.Add(object);
  if (!originals) return;
  void** vtable = *reinterpret_cast<void***>(object);
  originals->createDevice = reinterpret_cast<CreateDeviceFn>(
      PatchSlot(vtable, d3d9slot::kCreateDevice, reinterpret_cast<void*>(&CreateDeviceHook)));
  if (ex)
    originals->createDeviceEx = reinterpret_cast<CreateDeviceExFn>(PatchSlot(
        vtable, d3d9slot::kCreateDeviceEx, reinterpret_cast<void*>(&CreateDeviceExHook)));
  PHYS_LOG("d3d9: interface %p hooked (vtable %p, %s)", static_cast<void*>(object),
           static_cast<void*>(vtable), ex ? "Ex" : "plain");
}

IDirect3D9* WINAPI Direct3DCreate9Hook(UINT sdkVersion) {
  IDirect3D9* object = g_create9(sdkVersion);
  if (object) PatchInterface(object, false);
  return object;
}

HRESULT WINAPI Direct3DCreate9ExHook(UINT sdkVersion, IDirect3D9Ex** object) {
  const HRESULT result = g_create9Ex(sdkVersion, object);
  // an IDirect3D9Ex table also serves the plain interface: patch both entry points
  if (SUCCEEDED(result) && object && *object) PatchInterface(*object, true);
  return result;
}

FARPROC WINAPI GetProcAddressHook(HMODULE module, LPCSTR name) {
  FARPROC function = g_getProcAddress(module, name);
  // names only (an ordinal has a zero high word), and only from d3d9.dll
  if (!function || (reinterpret_cast<uintptr_t>(name) >> 16) == 0) return function;
  if (module != GetModuleHandleA("d3d9.dll")) return function;
  if (std::strcmp(name, "Direct3DCreate9") == 0) {
    g_create9 = reinterpret_cast<Direct3DCreate9Fn>(function);
    PHYS_LOG("d3d9: the game resolved Direct3DCreate9");
    return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(&Direct3DCreate9Hook));
  }
  if (std::strcmp(name, "Direct3DCreate9Ex") == 0) {
    g_create9Ex = reinterpret_cast<Direct3DCreate9ExFn>(function);
    PHYS_LOG("d3d9: the game resolved Direct3DCreate9Ex");
    return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(&Direct3DCreate9ExHook));
  }
  return function;
}

}  // namespace

bool Install(const Listener& listener) {
  g_listener = listener;
  void** slot = iat::FindImport(GetModuleHandleA(nullptr), "kernel32.dll", "GetProcAddress");
  g_getProcAddress = reinterpret_cast<GetProcAddressFn>(
      iat::Patch(slot, reinterpret_cast<void*>(&GetProcAddressHook)));
  PHYS_LOG("d3d9: GetProcAddress import %s", g_getProcAddress ? "hooked" : "NOT FOUND");
  return g_getProcAddress != nullptr;
}

IDirect3DDevice9* Device() { return g_device; }

long SetVertexIntegerConstants(IDirect3DDevice9* device, uint32_t start, const int* data,
                               uint32_t count) {
  const DeviceOriginals* originals = device ? g_deviceTables.Of(device) : nullptr;
  if (!originals || !originals->setVertexShaderConstantI) return E_FAIL;
  return originals->setVertexShaderConstantI(device, start, data, count);
}

long CreateUnpatchedVertexShader(IDirect3DDevice9* device, const uint32_t* tokens,
                                 IDirect3DVertexShader9** shader) {
  const DeviceOriginals* originals = device ? g_deviceTables.Of(device) : nullptr;
  if (!originals || !originals->createVertexShader) return E_FAIL;
  return originals->createVertexShader(device, reinterpret_cast<const DWORD*>(tokens), shader);
}

long SetVertexConstants(IDirect3DDevice9* device, uint32_t start, const float* data,
                        uint32_t count) {
  const DeviceOriginals* originals = device ? g_deviceTables.Of(device) : nullptr;
  if (!originals || !originals->setVertexShaderConstantF) return E_FAIL;
  return originals->setVertexShaderConstantF(device, start, data, count);
}

}  // namespace phys::d3d9hook
