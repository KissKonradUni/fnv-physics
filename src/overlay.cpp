// See overlay.h. Input follows the owner's renderer project (plugin/renderer/overlay.cpp,
// GPLv3): in this setup no input messages reach the game window, so the cursor comes from
// GetCursorPos scaled to the back buffer, buttons are polled, and keys come from the
// DirectInput filter's sink as synthesized key messages for ImGui's Win32 backend.
#include "src/overlay.h"

#include <windows.h>

#define DIRECTINPUT_VERSION 0x0800
#include <d3d9.h>
#include <dinput.h>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>

#include "src/d3d9_hooks.h"
#include "src/engine.h"
#include "src/hotkey.h"
#include "src/icons.h"
#include "src/input_filter.h"
#include "src/log.h"
#include "src/resources.h"
#include "src/ui.h"
#include "src/ui_widgets.h"

// The Win32 backend's key map (exported, undocumented). Keys are submitted here, not through its
// message handler: that one reads the modifiers from GetKeyState, which does not follow the
// keyboard in this setup (no input messages reach the game's window).
ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM wParam, LPARAM lParam);

namespace phys::overlay {
namespace {

constexpr SHORT kKeyDownNow = SHORT(0x8000);  // GetAsyncKeyState: key is down
// UI sizes are designed for this display height (owner: 17 px at 1080 lines scaled to 1440
// lines was a bit big); the user's scale slider multiplies the result.
constexpr float kBaseHeight = 1200.0f;
constexpr float kBaseFontPixels = 16.0f;
// Fallback fonts, tried in order from the Windows fonts folder (Wine's prefix has Tahoma and
// Arial), when the built-in ones cannot be loaded.
constexpr const char* kFonts[] = {"segoeui.ttf", "tahoma.ttf", "arial.ttf"};
// The icon font is drawn on the text's grid: one em wide, nudged down to sit on the baseline
// like a capital (Lucide's glyphs fill the em box; measured on screenshots).
constexpr float kIconBaselineShift = 0.12f;  // of the font size

enum class State { kIdle, kReady, kFailed };
State g_state = State::kIdle;
bool g_open = false;
bool g_visible = false;  // drawn this frame (open, game in front, no game menu)
InputMode g_mode = InputMode::kWalk;
InputMode g_lastInteractive = InputMode::kWalk;  // reopening never lands in Watch
float g_displayScale = 1.0f, g_appliedScale = 0.0f;
bool g_filter = false;
HWND g_window = nullptr;
IDirect3DDevice9* g_device = nullptr;
SIZE g_backBuffer{};
LARGE_INTEGER g_frequency{}, g_lastFrame{};
float g_frameMs = 0;
BYTE g_vkState[256] = {};  // virtual-key state built from DirectInput, for ToAscii
constexpr BYTE kVkDown = 0x80;  // a key's byte in that state (and ToAscii's) when down
// Whether the keyboard went to the menu at the last present; a change clears ImGui's keys.
bool g_menuKeyboard = false;

// The hotkey (config `menu.hotkey`) and its rebinding (DESIGN.md §7).
hotkey::Hotkey g_hotkey = hotkey::Default();
bool g_capturing = false;
bool g_captureFresh = false;    // the capture's first poll: record which keys are already down
bool g_suppressToggle = false;  // the key just bound is still down: no toggle until released
std::string g_captureMessage;
// Self-test: a key state that replaces the real one for one poll (selftest `presskey`).
std::optional<hotkey::Hotkey> g_injected;

bool GameForeground() {
  DWORD process = 0;
  const HWND foreground = GetForegroundWindow();
  return foreground && GetWindowThreadProcessId(foreground, &process) &&
         process == GetCurrentProcessId();
}

bool BackBufferSize(IDirect3DDevice9* device, SIZE& size) {
  IDirect3DSurface9* surface = nullptr;
  if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &surface)) || !surface)
    return false;
  D3DSURFACE_DESC desc{};
  surface->GetDesc(&desc);
  surface->Release();
  size = {LONG(desc.Width), LONG(desc.Height)};
  return true;
}

ImVec2 ToBackBuffer(LONG x, LONG y) {
  RECT client{};
  if (!GetClientRect(g_window, &client) || client.right <= 0 || client.bottom <= 0)
    return ImVec2(float(x), float(y));
  return ImVec2(float(x) * float(g_backBuffer.cx) / float(client.right),
                float(y) * float(g_backBuffer.cy) / float(client.bottom));
}

// --- Keys from the input filter (main thread) ------------------------------------------

// DirectInput scan code (DIK_*) to virtual key. Codes from 0x80 are E0-prefixed keys, which
// MapVirtualKey does not translate from the plain code.
UINT VirtualKey(uint32_t scan) {
  switch (scan) {
    case DIK_UP: return VK_UP;
    case DIK_DOWN: return VK_DOWN;
    case DIK_LEFT: return VK_LEFT;
    case DIK_RIGHT: return VK_RIGHT;
    case DIK_HOME: return VK_HOME;
    case DIK_END: return VK_END;
    case DIK_PRIOR: return VK_PRIOR;
    case DIK_NEXT: return VK_NEXT;
    case DIK_INSERT: return VK_INSERT;
    case DIK_DELETE: return VK_DELETE;
    case DIK_NUMPADENTER: return VK_RETURN;
    case DIK_DIVIDE: return VK_DIVIDE;
    case DIK_RCONTROL: return VK_RCONTROL;
    case DIK_RMENU: return VK_RMENU;
    case DIK_LWIN: return VK_LWIN;
    case DIK_RWIN: return VK_RWIN;
    default: return MapVirtualKeyA(scan, MAPVK_VSC_TO_VK_EX);
  }
}

void OnFilteredKey(uint32_t scan, bool down) {
  const UINT vk = VirtualKey(scan);
  if (!vk || g_state != State::kReady || !g_visible) return;
  g_vkState[vk] = down ? kVkDown : 0;
  for (auto [generic, left, right] :
       {std::tuple{VK_SHIFT, VK_LSHIFT, VK_RSHIFT},
        std::tuple{VK_CONTROL, VK_LCONTROL, VK_RCONTROL}, std::tuple{VK_MENU, VK_LMENU, VK_RMENU}})
    g_vkState[generic] = BYTE(g_vkState[left] | g_vkState[right]);
  // the modifiers from our own state, then the key; lParam as Windows builds it for a key
  // message (scan code in bits 16-23, extended key bit 24: keypad Enter)
  ImGuiIO& io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiMod_Ctrl, g_vkState[VK_CONTROL] & kVkDown);
  io.AddKeyEvent(ImGuiMod_Shift, g_vkState[VK_SHIFT] & kVkDown);
  io.AddKeyEvent(ImGuiMod_Alt, g_vkState[VK_MENU] & kVkDown);
  io.AddKeyEvent(ImGuiMod_Super, (g_vkState[VK_LWIN] | g_vkState[VK_RWIN]) & kVkDown);
  LPARAM lParam = 1 | LPARAM(scan & 0x7F) << 16;
  if (scan & 0x80) lParam |= LPARAM(1) << 24;
  const ImGuiKey key = ImGui_ImplWin32_KeyEventToImGuiKey(vk, lParam);
  if (key != ImGuiKey_None) {
    io.AddKeyEvent(key, down);
    io.SetKeyEventNativeData(key, int(vk), int(scan & 0x7F));
  }
  WORD text = 0;
  if (down && !(g_vkState[VK_CONTROL] & kVkDown) &&
      ToAscii(vk, scan & 0x7F, g_vkState, &text, 0) == 1 && BYTE(text) >= 0x20) {
    const char narrow = char(text);
    wchar_t wide = 0;
    if (MultiByteToWideChar(CP_ACP, 0, &narrow, 1, &wide, 1) == 1)
      io.AddInputCharacterUTF16(wide);
  }
}

void OnFilteredWheel(float notches) {
  if (g_state == State::kReady && g_visible) ImGui::GetIO().AddMouseWheelEvent(0.0f, notches);
}

// --- ImGui lifetime ---------------------------------------------------------------------------

// A file built into the DLL (src/resources.rc); false when it is missing.
// RT_RCDATA (winuser.h) as its number: the macro's type follows UNICODE, the call is ANSI.
constexpr WORD kResourceTypeRcData = 10;

bool Resource(int id, void*& data, int& size) {
  HMODULE module = nullptr;
  if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCSTR>(&Resource), &module))
    return false;
  const HRSRC found = FindResourceA(module, MAKEINTRESOURCEA(id), MAKEINTRESOURCEA(kResourceTypeRcData));
  const HGLOBAL loaded = found ? LoadResource(module, found) : nullptr;
  data = loaded ? LockResource(loaded) : nullptr;
  size = found ? int(SizeofResource(module, found)) : 0;
  return data && size > 0;
}

// A built-in font with the icons merged in; null when a resource is missing. ImGui reads the
// resource memory in place (it stays mapped while the DLL is loaded).
ImFont* AddBuiltInFont(ImGuiIO& io, int id, float pixels, bool& icons) {
  void* data = nullptr;
  int size = 0;
  if (!Resource(id, data, size)) return nullptr;
  ImFontConfig text;
  // Inter has glyphs of its own in the private-use area (745 of them, U+E000 to U+F6C3) where
  // Lucide's icons are: without this, Inter's win and some icons show as letters or digits
  static constexpr ImWchar kTextExclude[] = {ImWchar(icon::kFirst), ImWchar(icon::kLast), 0};
  text.GlyphExcludeRanges = kTextExclude;
  text.FontDataOwnedByAtlas = false;
  ImFont* font = io.Fonts->AddFontFromMemoryTTF(data, size, pixels, &text);
  if (!font) return nullptr;
  void* iconData = nullptr;
  int iconSize = 0;
  icons = Resource(FNV_PHYSICS_FONT_ICONS, iconData, iconSize);
  if (icons) {
    static constexpr ImWchar kIconRange[] = {ImWchar(icon::kFirst), ImWchar(icon::kLast), 0};
    ImFontConfig merge;
    merge.FontDataOwnedByAtlas = false;
    merge.MergeMode = true;
    merge.GlyphMinAdvanceX = pixels;
    merge.GlyphOffset = ImVec2(0, pixels * kIconBaselineShift);
    icons = io.Fonts->AddFontFromMemoryTTF(iconData, iconSize, pixels, &merge, kIconRange) != nullptr;
  }
  return font;
}

void LoadFont(ImGuiIO& io, float pixels) {
  // the built-in fonts (DESIGN.md §7); FNV_PHYSICS_DEBUG=nofonts tests the fallback
  char debug[64] = {};
  const bool withhold = GetEnvironmentVariableA("FNV_PHYSICS_DEBUG", debug, sizeof debug) &&
                        std::strstr(debug, "nofonts");
  bool icons = false, headingIcons = false;
  ImFont* text = withhold ? nullptr : AddBuiltInFont(io, FNV_PHYSICS_FONT_TEXT, pixels, icons);
  ImFont* heading = text ? AddBuiltInFont(io, FNV_PHYSICS_FONT_HEADING, pixels, headingIcons) : nullptr;
  if (text) {
    io.FontDefault = text;
    ui::SetFonts(heading, icons && (headingIcons || !heading));
    PHYS_LOG("overlay: built-in fonts (Inter%s, icons %s) at %.0f px", heading ? " and Inter SemiBold" : "",
             icons ? "on" : "off", pixels);
    return;
  }
  ui::SetFonts(nullptr, false);
  PHYS_LOG(withhold ? "overlay: the built-in fonts withheld (FNV_PHYSICS_DEBUG=nofonts); system fonts"
                    : "overlay: the built-in fonts could not be loaded; system fonts");
  char windows[MAX_PATH] = {};
  if (GetWindowsDirectoryA(windows, sizeof windows))
    for (const char* name : kFonts) {
      const std::string path = std::string(windows) + "\\Fonts\\" + name;
      if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
      if (io.Fonts->AddFontFromFileTTF(path.c_str(), pixels)) {
        PHYS_LOG("overlay: font %s at %.0f px", path.c_str(), pixels);
        return;
      }
    }
  ImFontConfig config;
  config.SizePixels = pixels;
  io.Fonts->AddFontDefault(&config);
  PHYS_LOG("overlay: no system font found; ImGui's default font");
}

bool Init(IDirect3DDevice9* device) {
  D3DDEVICE_CREATION_PARAMETERS creation{};
  if (FAILED(device->GetCreationParameters(&creation)) || !creation.hFocusWindow ||
      !BackBufferSize(device, g_backBuffer)) {
    PHYS_LOG("overlay: no window or back buffer; no menu this session");
    return false;
  }
  g_window = creation.hFocusWindow;
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // nothing is written into the game folder
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  g_displayScale = float(g_backBuffer.cy) / kBaseHeight;
  LoadFont(io, kBaseFontPixels);  // ImGui 1.92+ rasterizes any size on demand
  ImGui::GetStyle().FontSizeBase = kBaseFontPixels;
  g_appliedScale = 0.0f;  // the first frame applies theme and scale
  // The Win32 backend only translates the key messages synthesized from DirectInput.
  const bool win32 = ImGui_ImplWin32_Init(g_window);
  const bool dx9 = win32 && ImGui_ImplDX9_Init(device);
  if (!dx9 || !ImGui_ImplDX9_CreateDeviceObjects()) {
    PHYS_LOG("overlay: ImGui initialization failed (win32 %d, dx9 %d); no menu this session",
             win32, dx9);
    if (dx9) ImGui_ImplDX9_Shutdown();
    if (win32) ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return false;
  }
  g_device = device;
  PHYS_LOG("overlay: ImGui %s ready on %ldx%ld (display scale %.2f)", IMGUI_VERSION,
           g_backBuffer.cx, g_backBuffer.cy, g_displayScale);
  return true;
}

void Shutdown() {
  if (g_state != State::kReady) return;
  ImGui_ImplDX9_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  g_state = State::kIdle;
  g_device = nullptr;
}

// --- Frame --------------------------------------------------------------------------------

void Render(IDirect3DDevice9* device) {
  IDirect3DSurface9* backBuffer = nullptr;
  if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)) || !backBuffer)
    return;
  D3DSURFACE_DESC desc{};
  backBuffer->GetDesc(&desc);
  g_backBuffer = {LONG(desc.Width), LONG(desc.Height)};

  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(float(desc.Width), float(desc.Height));
  io.DeltaTime = std::clamp(g_frameMs / 1000.0f, 1e-4f, 0.25f);
  const bool interactive = g_mode != InputMode::kWatch;
  POINT cursor{};
  if (interactive && GetCursorPos(&cursor) && ScreenToClient(g_window, &cursor)) {
    const ImVec2 at = ToBackBuffer(cursor.x, cursor.y);
    io.AddMousePosEvent(at.x, at.y);
  } else {
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
  }
  static constexpr int kButtons[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
  for (int i = 0; i < 3; ++i)
    io.AddMouseButtonEvent(i, interactive && (GetAsyncKeyState(kButtons[i]) & kKeyDownNow) != 0);
  io.MouseDrawCursor = interactive;  // the game hides the system cursor

  // Theme and sizes follow the display and the user's slider; re-applied only on change.
  g_displayScale = float(desc.Height) / kBaseHeight;
  const float scale = std::clamp(g_displayScale * ui::UserScale(), 0.5f, 4.0f);
  if (scale != g_appliedScale) {
    ui::ApplyTheme(scale);
    ImGui::GetStyle().FontScaleMain = scale;
    g_appliedScale = scale;
  }
  ImGui_ImplDX9_NewFrame();
  ImGui::NewFrame();
  ui::Status status;
  status.deviceHooked = d3d9hook::Device() != nullptr;
  status.inputFilter = g_filter;
  status.displayWidth = desc.Width;
  status.displayHeight = desc.Height;
  status.frameMs = g_frameMs;
  if (!ui::Draw(g_mode, status)) {
    g_open = false;
    PHYS_LOG("overlay: closed (window button)");
  }
  if (g_mode != InputMode::kWatch) g_lastInteractive = g_mode;
  ImGui::Render();

  // Draw onto the back buffer; the backend saves and restores every other device state with a
  // state block, so the engine's render-state cache stays true.
  IDirect3DSurface9* previousTarget = nullptr;
  device->GetRenderTarget(0, &previousTarget);
  D3DVIEWPORT9 viewport{};
  device->GetViewport(&viewport);
  const bool scene = SUCCEEDED(device->BeginScene());
  device->SetRenderTarget(0, backBuffer);
  ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
  if (previousTarget) {
    device->SetRenderTarget(0, previousTarget);
    previousTarget->Release();
  }
  device->SetViewport(&viewport);
  if (scene) device->EndScene();
  backBuffer->Release();

  static bool logged = false;
  if (!logged) {
    logged = true;
    const ImDrawData* data = ImGui::GetDrawData();
    PHYS_LOG("overlay: first frame drawn: %d draw lists, %d vertices", data->CmdLists.Size,
             data->TotalVtxCount);
  }
}

bool KeyDown(int key) { return (GetAsyncKeyState(key) & kKeyDownNow) != 0; }

// The hotkey is down: its key, and its modifier when it has one. A modifier the hotkey does
// not name is not checked, so a plain hotkey also works while Shift is held.
bool HotkeyDown() {
  if (g_injected) {
    const hotkey::Hotkey pressed = *g_injected;
    g_injected.reset();
    return pressed.key == g_hotkey.key &&
           (g_hotkey.modifier == hotkey::Modifier::kNone || pressed.modifier == g_hotkey.modifier);
  }
  if (!KeyDown(g_hotkey.key)) return false;
  const uint8_t modifier = hotkey::ModifierKey(g_hotkey.modifier);
  return !modifier || KeyDown(modifier);
}

hotkey::Modifier HeldModifier() {
  for (hotkey::Modifier modifier :
       {hotkey::Modifier::kCtrl, hotkey::Modifier::kShift, hotkey::Modifier::kAlt})
    if (KeyDown(hotkey::ModifierKey(modifier))) return modifier;
  return hotkey::Modifier::kNone;
}

// Rebinding: the first named key pressed after the capture starts (keys already down then
// count only once released). Esc cancels; refused keys say why and keep waiting.
void PollCapture() {
  static bool downBefore[256] = {};
  int count = 0;
  const hotkey::NamedKey* keys = hotkey::NamedKeys(count);
  if (g_captureFresh) {
    for (int i = 0; i < count; ++i) downBefore[keys[i].key] = KeyDown(keys[i].key);
    g_captureFresh = false;
    return;
  }
  for (int i = 0; i < count; ++i) {
    const uint8_t key = keys[i].key;
    const bool down = KeyDown(key);
    const bool pressed = down && !downBefore[key];
    downBefore[key] = down;
    if (!pressed) continue;
    const hotkey::Verdict verdict = hotkey::Check(key);
    if (verdict == hotkey::Verdict::kModifier) continue;  // wait for the key that goes with it
    if (key == VK_ESCAPE) {
      g_capturing = false;
      g_captureMessage.clear();
      PHYS_LOG("overlay: hotkey rebinding cancelled");
      return;
    }
    if (verdict != hotkey::Verdict::kAllowed) {
      g_captureMessage = std::string(keys[i].name) + ": " + hotkey::Describe(verdict);
      continue;
    }
    g_hotkey = {key, HeldModifier()};
    g_capturing = false;
    g_suppressToggle = true;
    g_captureMessage.clear();
    PHYS_LOG("overlay: hotkey is now %s", hotkey::Format(g_hotkey).c_str());
    return;
  }
}

void PollToggle() {
  static bool wasDown = false;
  if (g_capturing) {
    PollCapture();
    wasDown = true;
    return;
  }
  const bool down = HotkeyDown();
  if (g_suppressToggle) {
    g_suppressToggle = down;
    wasDown = down;
    return;
  }
  if (down && !wasDown && GameForeground() && !engine::GameMenuOpen()) {
    g_open = !g_open;
    // Watch takes no input, so its only way out is the hotkey: reopening restores the last
    // interactive mode instead of locking the menu again (owner, 2026-11-28).
    if (g_open && g_mode == InputMode::kWatch) g_mode = g_lastInteractive;
    if (!g_open) ui::Forget();
    PHYS_LOG("overlay: %s (%s)", g_open ? "opened" : "closed", hotkey::Format(g_hotkey).c_str());
  }
  wasDown = down;
}

input_filter::Mode FilterMode(InputMode mode) {
  switch (mode) {
    case InputMode::kMenu: return input_filter::Mode::kAll;
    case InputMode::kWalk: return input_filter::Mode::kMouse;
    case InputMode::kWatch: return input_filter::Mode::kOff;
  }
  return input_filter::Mode::kOff;
}

}  // namespace

void Start() {
  QueryPerformanceFrequency(&g_frequency);
  g_filter = input_filter::Install({OnFilteredKey, OnFilteredWheel});
}

void OnPresent(bool loadingScreen) {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  if (g_lastFrame.QuadPart)
    g_frameMs = float(double(now.QuadPart - g_lastFrame.QuadPart) * 1000.0 /
                      double(g_frequency.QuadPart));
  g_lastFrame = now;

  PollToggle();
  const bool gameMenu = engine::GameMenuOpen();
  if (g_open && gameMenu) {
    g_open = false;
    ui::Forget();
    PHYS_LOG("overlay: closed (a game menu opened)");
  }
  g_visible = g_open && GameForeground() && !loadingScreen &&
              !engine::MenuVisible(engine::kMenuLoading) && !engine::MenuVisible(engine::kMenuStart);
  if (g_capturing && !g_visible) g_capturing = false;  // closed while waiting: give up
  // while rebinding, the keyboard goes to nobody, so the key pressed does nothing in the game
  const input_filter::Mode filter = g_capturing ? input_filter::Mode::kAll : FilterMode(g_mode);
  input_filter::SetMode(g_filter && g_visible ? filter : input_filter::Mode::kOff);
  // ImGui keeps a key down until it hears the release. When the keyboard stops reaching the
  // menu (closed, Walk, a game menu) the releases go elsewhere: Ctrl of a Ctrl+Home that
  // closed the menu stayed held, and every click became a Ctrl+click (owner). Keys held when
  // the keyboard comes back count as up (the filter primes its state).
  const bool menuKeyboard = g_filter && g_visible && filter == input_filter::Mode::kAll;
  if (menuKeyboard != g_menuKeyboard) {
    g_menuKeyboard = menuKeyboard;
    std::memset(g_vkState, 0, sizeof g_vkState);
    if (g_state == State::kReady) ImGui::GetIO().ClearInputKeys();
  }
  if (!g_visible || g_state == State::kFailed) return;

  IDirect3DDevice9* device = d3d9hook::Device() ? d3d9hook::Device() : engine::Device();
  if (!device) return;
  if (g_state == State::kReady && device != g_device) {
    PHYS_LOG("overlay: the D3D9 device changed; recreating ImGui");
    Shutdown();
  }
  if (g_state == State::kIdle) g_state = Init(device) ? State::kReady : State::kFailed;
  if (g_state == State::kReady) Render(device);
}

void BeforeReset() {
  if (g_state == State::kReady) ImGui_ImplDX9_InvalidateDeviceObjects();
}

void AfterReset(bool succeeded) {
  if (g_state == State::kReady && succeeded) ImGui_ImplDX9_CreateDeviceObjects();
}

void SetOpen(bool open, InputMode mode) {
  g_open = open;
  g_mode = mode;
  if (mode != InputMode::kWatch) g_lastInteractive = mode;
  if (!open) ui::Forget();
  PHYS_LOG("overlay: %s by the self-test", open ? "opened" : "closed");
}

bool IsOpen() { return g_open; }

void ToggleForTest() {
  g_open = !g_open;
  if (g_open && g_mode == InputMode::kWatch) g_mode = g_lastInteractive;
  PHYS_LOG("overlay: %s (self-test toggle, mode %d)", g_open ? "opened" : "closed", int(g_mode));
}

InputMode Mode() { return g_mode; }

const hotkey::Hotkey& Hotkey() { return g_hotkey; }
void SetHotkey(const hotkey::Hotkey& key) { g_hotkey = key; }
void StartHotkeyCapture() {
  g_capturing = true;
  g_captureFresh = true;
  g_captureMessage.clear();
  PHYS_LOG("overlay: waiting for a new hotkey");
}
void CancelHotkeyCapture() { g_capturing = false; }
bool CapturingHotkey() { return g_capturing; }
const std::string& HotkeyCaptureMessage() { return g_captureMessage; }
void PressForTest(const hotkey::Hotkey& pressed) { g_injected = pressed; }
void FilteredKeyForTest(uint32_t scanCode, bool down) { OnFilteredKey(scanCode, down); }
int MenuModifiersForTest() { return g_state == State::kReady ? int(ImGui::GetIO().KeyMods) : 0; }

InputMode ReopenMode() { return g_lastInteractive; }

void SetReopenMode(InputMode mode) {
  if (mode == InputMode::kWatch) return;
  g_lastInteractive = mode;
  if (!g_open) g_mode = mode;
}

void Stop() {
  g_open = false;
  g_visible = false;
  input_filter::SetMode(input_filter::Mode::kOff);
  Shutdown();
}

}  // namespace phys::overlay
