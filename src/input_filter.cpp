// See input_filter.h. Origin: the owner's renderer project, plugin/renderer/input_filter.cpp.
#define DIRECTINPUT_VERSION 0x0800
#include "src/input_filter.h"

#include <windows.h>

#include <dinput.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "src/log.h"

namespace phys::input_filter {
namespace {

// IDirectInputDevice8A method slots (dinput.h order: IUnknown 0-2, GetCapabilities 3,
// EnumObjects 4, GetProperty 5, SetProperty 6, Acquire 7, Unacquire 8, ...).
constexpr int kSlotGetDeviceState = 9;
constexpr int kSlotGetDeviceData = 10;
constexpr DWORD kKeyboardStateSize = 256;  // c_dfDIKeyboard: one byte per DIK_* code
constexpr BYTE kPressed = 0x80;            // high bit of a key/button byte or event datum

using GetDeviceStateFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPVOID);
using GetDeviceDataFn = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD,
                                                    LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);

// Keyboard and mouse may share one method table (Wine) or not (Windows): up to two.
struct Table {
  void** methods = nullptr;
  GetDeviceStateFn state = nullptr;
  GetDeviceDataFn data = nullptr;
};
Table g_tables[2];
int g_tableCount = 0;

std::atomic<Mode> g_mode{Mode::kOff};
bool KeyboardHeld() { return g_mode.load(std::memory_order_acquire) == Mode::kAll; }
bool MouseHeld() { return g_mode.load(std::memory_order_acquire) != Mode::kOff; }
std::atomic<bool> g_fresh{false};  // the next keyboard state only primes g_keys
// The game polls the mouse's state: its movement comes from there, and buffered movement
// events (which would count it twice) are not reported.
std::atomic<bool> g_mouseStateSeen{false};
Sink g_sink{};
BYTE g_keys[kKeyboardStateSize];  // keyboard state last seen while active (input thread)

const Table* TableOf(IDirectInputDevice8A* device) {
  void** methods = *reinterpret_cast<void***>(device);
  for (int i = 0; i < g_tableCount; ++i)
    if (g_tables[i].methods == methods) return &g_tables[i];
  return nullptr;
}

enum class Kind { Keyboard, Mouse, Other };

// Device kind for buffered reads, which carry no size hint. Cached per device object.
Kind KindOf(IDirectInputDevice8A* device) {
  static std::mutex mutex;
  static std::unordered_map<IDirectInputDevice8A*, Kind> kinds;
  std::lock_guard lock(mutex);
  auto it = kinds.find(device);
  if (it != kinds.end()) return it->second;
  DIDEVICEINSTANCEA info{};
  info.dwSize = sizeof info;
  Kind kind = Kind::Other;
  if (SUCCEEDED(device->GetDeviceInfo(&info))) {
    const DWORD type = GET_DIDEVICE_TYPE(info.dwDevType);
    kind = type == DI8DEVTYPE_KEYBOARD ? Kind::Keyboard
           : type == DI8DEVTYPE_MOUSE  ? Kind::Mouse
                                       : Kind::Other;
  }
  kinds[device] = kind;
  return kind;
}

HRESULT STDMETHODCALLTYPE FilteredState(IDirectInputDevice8A* self, DWORD size, LPVOID data) {
  const Table* table = TableOf(self);
  if (!table) return DIERR_GENERIC;  // cannot happen: only patched tables call here
  const HRESULT hr = table->state(self, size, data);
  if (FAILED(hr) || !data) return hr;
  if (size == kKeyboardStateSize) {
    if (!KeyboardHeld()) return hr;
    auto* keys = static_cast<BYTE*>(data);
    const bool prime = g_fresh.exchange(false);
    for (DWORD k = 0; k < kKeyboardStateSize; ++k) {
      const bool down = keys[k] & kPressed;
      if (!prime && down != bool(g_keys[k] & kPressed) && g_sink.key) g_sink.key(k, down);
      g_keys[k] = keys[k];
    }
    std::memset(keys, 0, size);
  } else if ((size == sizeof(DIMOUSESTATE) || size == sizeof(DIMOUSESTATE2)) && MouseHeld()) {
    auto* mouse = static_cast<DIMOUSESTATE*>(data);
    g_mouseStateSeen = true;
    if (mouse->lZ && g_sink.wheel) g_sink.wheel(float(mouse->lZ) / float(WHEEL_DELTA));
    if ((mouse->lX || mouse->lY) && g_sink.move) g_sink.move(mouse->lX, mouse->lY);
    std::memset(data, 0, size);
  }
  return hr;
}

bool KeepWhileActive(Kind kind, const DIDEVICEOBJECTDATA& event) {
  const bool release = !(event.dwData & kPressed);
  if (kind == Kind::Keyboard) return release;
  // Mouse: button releases only; movement and wheel never reach the game.
  return release && event.dwOfs >= DIMOFS_BUTTON0 && event.dwOfs <= DIMOFS_BUTTON7;
}

HRESULT STDMETHODCALLTYPE FilteredData(IDirectInputDevice8A* self, DWORD itemSize,
                                       LPDIDEVICEOBJECTDATA items, LPDWORD count, DWORD flags) {
  const Table* table = TableOf(self);
  if (!table) return DIERR_GENERIC;
  const HRESULT hr = table->data(self, itemSize, items, count, flags);
  if (FAILED(hr) || !items || !count || !*count || itemSize < sizeof(DIDEVICEOBJECTDATA))
    return hr;
  const Kind kind = KindOf(self);
  if (kind == Kind::Other || (kind == Kind::Keyboard && !KeyboardHeld()) ||
      (kind == Kind::Mouse && !MouseHeld()))
    return hr;
  auto* bytes = reinterpret_cast<BYTE*>(items);
  DWORD kept = 0;
  for (DWORD i = 0; i < *count; ++i) {
    const auto* event = reinterpret_cast<const DIDEVICEOBJECTDATA*>(bytes + size_t(i) * itemSize);
    if (kind == Kind::Mouse && !g_mouseStateSeen && g_sink.move) {
      // an axis event's data is the signed relative movement
      if (event->dwOfs == DIMOFS_X) g_sink.move(LONG(event->dwData), 0);
      if (event->dwOfs == DIMOFS_Y) g_sink.move(0, LONG(event->dwData));
    }
    if (!KeepWhileActive(kind, *event)) continue;
    if (kept != i) std::memmove(bytes + size_t(kept) * itemSize, event, itemSize);
    ++kept;
  }
  *count = kept;
  return hr;
}

bool Patch(IDirectInputDevice8A* device) {
  void** methods = *reinterpret_cast<void***>(device);
  for (int i = 0; i < g_tableCount; ++i)
    if (g_tables[i].methods == methods) return true;
  if (g_tableCount == 2) return false;
  Table& t = g_tables[g_tableCount];
  t.methods = methods;
  t.state = reinterpret_cast<GetDeviceStateFn>(methods[kSlotGetDeviceState]);
  t.data = reinterpret_cast<GetDeviceDataFn>(methods[kSlotGetDeviceData]);
  DWORD old = 0;
  void** first = &methods[kSlotGetDeviceState];
  if (!VirtualProtect(first, 2 * sizeof(void*), PAGE_READWRITE, &old)) return false;
  ++g_tableCount;  // published before the slots point at code that looks it up
  InterlockedExchangePointer(&methods[kSlotGetDeviceState],
                             reinterpret_cast<void*>(&FilteredState));
  InterlockedExchangePointer(&methods[kSlotGetDeviceData], reinterpret_cast<void*>(&FilteredData));
  VirtualProtect(first, 2 * sizeof(void*), old, &old);
  return true;
}

}  // namespace

bool Install(const Sink& sink) {
  static int result = -1;  // once
  if (result >= 0) return result == 1;
  g_sink = sink;
  result = 0;
  // The real DirectInput8Create: xNVSE replaces the game's import, not the export.
  HMODULE module = GetModuleHandleA("dinput8.dll");
  using Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
  auto create = module ? reinterpret_cast<Create>(
                             reinterpret_cast<void*>(GetProcAddress(module, "DirectInput8Create")))
                       : nullptr;
  IDirectInput8A* input = nullptr;
  if (!create || FAILED(create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A,
                               reinterpret_cast<LPVOID*>(&input), nullptr))) {
    PHYS_LOG(
        "input filter: DirectInput unavailable; the game keeps its input while the menu is "
        "open");
    return false;
  }
  int patched = 0;
  for (const GUID* guid : {&GUID_SysKeyboard, &GUID_SysMouse}) {
    IDirectInputDevice8A* device = nullptr;
    if (FAILED(input->CreateDevice(*guid, &device, nullptr))) continue;
    patched += Patch(device);
    device->Release();
  }
  input->Release();
  result = patched == 2 ? 1 : 0;
  PHYS_LOG("input filter: %s (%d device method table%s)",
          result ? "installed" : "incomplete, not used", g_tableCount,
          g_tableCount == 1 ? "" : "s");
  return result == 1;
}

void SetMode(Mode mode) {
  const Mode previous = g_mode.load();
  if (mode == previous) return;
  // the first keyboard state after the keyboard is taken only primes the change detection
  if (mode == Mode::kAll) g_fresh = true;
  g_mode = mode;
  static constexpr const char* kNames[] = {"off", "mouse held back", "keyboard and mouse held back"};
  PHYS_LOG("input filter: %s", kNames[int(mode)]);
}

Mode GetMode() { return g_mode.load(); }

}  // namespace phys::input_filter
