// fnv_physics: xNVSE plugin entry points and the message dispatcher (DESIGN.md §3).
#include <windows.h>

#include "src/census.h"
#include "src/d3d9_hooks.h"
#include "src/engine.h"
#include "src/log.h"
#include "src/nvse_api.h"
#include "src/overlay.h"
#include "src/selftest.h"
#include "src/world.h"

namespace {

constexpr char kName[] = "fnv_physics";
constexpr char kVersion[] = "0.0.1";
constexpr uint32_t kPluginVersion = 1;  // 0.0.1

HMODULE g_module = nullptr;
bool g_selftest = false;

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
  g_selftest = phys::selftest::Start(console);
  // Before the renderer starts: device creation must be seen to patch every shader (M1).
  phys::d3d9hook::Listener listener;
  if (g_selftest) {  // the M1 census runs in self-test runs only
    listener.shaderCreated = &phys::census::OnShaderCreated;
    listener.shaderSet = &phys::census::OnShaderSet;
    listener.beforeDraw = &phys::census::OnDraw;
  }
  listener.beforeBeginScene = &phys::world::AfterGameUpdate;
  listener.beforeReset = &phys::overlay::BeforeReset;
  listener.afterReset = &phys::overlay::AfterReset;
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
