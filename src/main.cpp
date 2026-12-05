// fnv_physics: xNVSE plugin entry points and the message dispatcher (DESIGN.md §3).
#include <windows.h>

#include <string>

#include "src/census.h"
#include "src/d3d9_hooks.h"
#include "src/deform.h"
#include "src/engine.h"
#include "src/log.h"
#include "src/nvse_api.h"
#include "src/overlay.h"
#include "src/selftest.h"
#include "src/store.h"
#include "src/world.h"

namespace {

constexpr char kName[] = "fnv_physics";
// The release version (CHANGELOG.md); xNVSE gets it as major * 10000 + minor * 100 + patch.
constexpr uint32_t kMajor = 1, kMinor = 0, kPatch = 1;
constexpr char kVersion[] = "1.0.1";
constexpr uint32_t kPluginVersion = kMajor * 10000 + kMinor * 100 + kPatch;

HMODULE g_module = nullptr;
bool g_selftest = false;

// Fallout Shader Loader (optional neighbour, DESIGN.md §2): its plugin name and the message it
// sends after recreating shaders (Fallout-Shader-Loader main.cpp, `SL_ShaderRefresh = 0`).
constexpr char kShaderLoaderName[] = "Shader Loader";
constexpr uint32_t kShaderLoaderRefresh = 0;

// d3d9hook callbacks: the deformation always, the M1 census in self-test runs.
void OnShaderCreated(IDirect3DVertexShader9* shader, const uint32_t* tokens, int ellipsoids) {
  phys::deform::OnShaderCreated(shader, tokens, ellipsoids);
  if (g_selftest) phys::census::OnShaderCreated(shader, tokens, ellipsoids);
}
IDirect3DVertexShader9* OnShaderSet(IDirect3DDevice9* device, IDirect3DVertexShader9* shader) {
  if (g_selftest) phys::census::OnShaderSet(shader);
  return phys::deform::OnShaderSet(device, shader);
}
void BeforeDraw(IDirect3DDevice9* device, uint32_t primitives) {
  phys::deform::BeforeDraw(device);
  if (g_selftest) phys::census::OnDraw(primitives);
}
void AfterReset(bool succeeded) {
  phys::deform::AfterReset();
  phys::overlay::AfterReset(succeeded);
}

std::string PluginFolder() {
  char path[MAX_PATH] = {};
  GetModuleFileNameA(g_module, path, sizeof path);
  std::string folder = path;
  const size_t slash = folder.find_last_of('\\');
  return slash == std::string::npos ? "." : folder.substr(0, slash);
}

void OnShaderLoaderMessage(NVSEMessagingInterface::Message* message) {
  if (message->type == kShaderLoaderRefresh) phys::deform::OnShaderRefresh();
}

void OnMessage(NVSEMessagingInterface::Message* message) {
  switch (message->type) {
    case NVSEMessagingInterface::kMessage_MainGameLoop:
      phys::world::Update();
      if (g_selftest) phys::selftest::Tick();
      break;
    case NVSEMessagingInterface::kMessage_PreLoadGame:
    case NVSEMessagingInterface::kMessage_ExitToMainMenu:
      phys::world::Forget();
      break;
    case NVSEMessagingInterface::kMessage_OnFramePresent: {
      const bool loading = message->data && *static_cast<const int*>(message->data) != 0;
      phys::g_frame = phys::g_frame + 1;
      if (g_selftest) phys::census::OnPresent();
      phys::overlay::OnPresent(loading);
      // after the overlay: its own BeginScene must not count as the next frame's first
      phys::world::FrameEnd();
      phys::deform::FrameEnd();
      // after the menu is drawn, so a self-test screenshot shows it
      if (g_selftest) phys::selftest::Present(loading);
      break;
    }
    case NVSEMessagingInterface::kMessage_DeferredInit:
      PHYS_LOG("deferred init: device %p", static_cast<void*>(phys::engine::Device()));
      break;
    case NVSEMessagingInterface::kMessage_PostLoadGame:
      PHYS_LOG("game loaded");
      break;
    case NVSEMessagingInterface::kMessage_ExitGame:
    case NVSEMessagingInterface::kMessage_ExitGame_Console:
      phys::overlay::Stop();
      phys::world::Forget();
      PHYS_LOG("exit");
      break;
    default: break;
  }
}

}  // namespace

extern "C" {

__declspec(dllexport) bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info) {
  info->infoVersion = PluginInfo::kInfoVersion;
  info->name = kName;
  info->version = kPluginVersion;
  if (nvse->isEditor) return false;
  phys::LogInit(g_module);
  PHYS_LOG("query: %s %s, xNVSE %08x, runtime %08x", kName, kVersion, nvse->nvseVersion,
           nvse->runtimeVersion);
  if (nvse->runtimeVersion != kRuntimeVersion_1_4_0_525) {
    PHYS_LOG("unsupported runtime version; not loading");
    return false;
  }
  return true;
}

__declspec(dllexport) bool NVSEPlugin_Load(const NVSEInterface* nvse) {
  const auto* console =
      static_cast<const NVSEConsoleInterface*>(nvse->QueryInterface(kInterface_Console));
  const auto* messaging =
      static_cast<const NVSEMessagingInterface*>(nvse->QueryInterface(kInterface_Messaging));
  if (!console || !messaging) {
    PHYS_LOG("missing xNVSE interfaces (console %p, messaging %p)",
             static_cast<const void*>(console), static_cast<const void*>(messaging));
    return false;
  }
  // M1 question: does the game's D3D9 device exist yet when we load?
  PHYS_LOG("load: device %p", static_cast<void*>(phys::engine::Device()));
  messaging->RegisterListener(nvse->GetPluginHandle(), "NVSE", OnMessage);
  // no harm when Shader Loader is absent: nothing is ever sent
  messaging->RegisterListener(nvse->GetPluginHandle(), kShaderLoaderName, OnShaderLoaderMessage);
  PHYS_LOG("load: shader patching %s", phys::deform::PatchingEnabled() ? "on" : "off (FNV_PHYSICS_PATCH=0)");
  g_selftest = phys::selftest::Start(console);
  // the config next to the plugin; self-test runs use their capture folder instead, so they
  // never read or write the owner's file
  phys::store::Load(g_selftest ? std::string(phys::LogDir()) : PluginFolder());
  // Before the renderer starts: device creation must be seen to patch every shader (M1).
  phys::d3d9hook::Listener listener;
  listener.patchShader = &phys::deform::PatchShader;
  listener.patchRefused = &phys::deform::OnPatchRefused;
  listener.shaderCreated = &OnShaderCreated;
  listener.shaderSet = &OnShaderSet;
  listener.beforeDraw = &BeforeDraw;
  listener.constantsSet = &phys::deform::OnConstantsSet;
  listener.integerConstantsSet = &phys::deform::OnIntegerConstantsSet;
  listener.beforeBeginScene = &phys::world::AfterGameUpdate;
  listener.beforeReset = &phys::overlay::BeforeReset;
  listener.afterReset = &AfterReset;
  phys::d3d9hook::Install(listener);
  phys::overlay::Start();
  PHYS_LOG("loaded%s", g_selftest ? " (self-test)" : "");
  return true;
}

}  // extern "C"

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_module = instance;
    DisableThreadLibraryCalls(instance);
  }
  return TRUE;
}
