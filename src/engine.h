// Engine addresses and layouts (FalloutNV.exe 1.4.0.525, image base 0x00400000).
// Each entry names its source; all are recorded in docs/game-map.md.
#pragma once
#include <cstdint>

struct IDirect3DDevice9;

namespace phys::engine {

template <typename T>
inline T Read(uintptr_t address) {
  return *reinterpret_cast<const T*>(address);
}

// bool menuVisible[menuType], indexed by the menu type id itself (0x3E9..0x43C).
// xNVSE GameUI.cpp g_MenuVisibilityArray; JIP GameUI.h MENU_VISIBILITY.
inline constexpr uintptr_t kMenuVisibility = 0x011F308F;
enum MenuType : uint32_t {
  kMenuMessage = 0x3E9,  // MessageMenu (message boxes)
  kMenuLoading = 0x3EF,  // LoadingMenu
  kMenuStart = 0x3F5,    // StartMenu (main menu and pause menu)
};
inline bool MenuVisible(MenuType type) { return Read<uint8_t>(kMenuVisibility + type) != 0; }

// NiDX9Renderer* singleton (JIP netimmerse.h NiDX9Renderer::GetSingleton); the
// IDirect3DDevice9* is its member at +0x288 (JIP: NiDX9Renderer::device).
inline constexpr uintptr_t kRendererSingleton = 0x011F4748;
inline constexpr uintptr_t kRendererDevice = 0x288;
inline IDirect3DDevice9* Device() {
  const uintptr_t renderer = Read<uintptr_t>(kRendererSingleton);
  return renderer ? Read<IDirect3DDevice9*>(renderer + kRendererDevice) : nullptr;
}

}  // namespace phys::engine
