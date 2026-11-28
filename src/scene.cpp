#include "src/scene.h"

#include <windows.h>

#include <cstring>

#include "src/engine.h"

namespace phys::scene {
namespace {

// The NiObject type queries are __thiscall virtuals returning `this` or null.
using TypeQuery = uintptr_t(__thiscall*)(uintptr_t self);

uintptr_t CallTypeQuery(uintptr_t object, uintptr_t slotOffset) {
  const uintptr_t vtable = Get<uintptr_t>(object);
  const uintptr_t function = vtable ? Get<uintptr_t>(vtable + slotOffset) : 0;
  if (!function) return 0;
  uintptr_t result = 0;
  __try {
    result = reinterpret_cast<TypeQuery>(function)(object);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    result = 0;
  }
  return result;
}

}  // namespace

bool SafeRead(uintptr_t address, void* out, size_t size) {
  if (address < 0x10000) return false;  // null and the first page are never valid objects
  __try {
    std::memcpy(out, reinterpret_cast<const void*>(address), size);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

std::string String(uintptr_t address, size_t limit) {
  std::string out;
  for (size_t i = 0; i < limit; ++i) {
    char c;
    if (!SafeRead(address + i, &c, 1) || c == 0) break;
    out += c;
  }
  return out;
}

std::string Name(uintptr_t object) {
  return String(Get<uintptr_t>(object + engine::kObjectName));
}

std::string ClassName(uintptr_t object) {
  const uintptr_t vtable = Get<uintptr_t>(object);
  if (!vtable) return {};
  using GetRtti = uintptr_t(__thiscall*)(uintptr_t self);
  const uintptr_t function = Get<uintptr_t>(vtable + engine::kVtableGetRtti);
  if (!function) return {};
  uintptr_t rtti = 0;
  __try {
    rtti = reinterpret_cast<GetRtti>(function)(object);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    rtti = 0;
  }
  return rtti ? String(Get<uintptr_t>(rtti)) : std::string();
}

bool IsNode(uintptr_t object) {
  return CallTypeQuery(object, engine::kVtableGetNiNode) == object;
}

bool IsGeometry(uintptr_t object) {
  return CallTypeQuery(object, engine::kVtableGetNiGeometry) == object;
}

std::vector<uintptr_t> Children(uintptr_t node) {
  std::vector<uintptr_t> out;
  const uintptr_t data = Get<uintptr_t>(node + engine::node::kChildren);
  const uint16_t used = Get<uint16_t>(node + engine::node::kChildrenUsed);
  for (uint16_t i = 0; data && i < used; ++i)
    if (const uintptr_t child = Get<uintptr_t>(data + i * sizeof(uintptr_t))) out.push_back(child);
  return out;
}

uintptr_t Find(uintptr_t root, const char* name, int maxNodes) {
  std::vector<uintptr_t> stack{root};
  while (!stack.empty() && maxNodes-- > 0) {
    const uintptr_t object = stack.back();
    stack.pop_back();
    if (Name(object) == name) return object;
    if (IsNode(object))
      for (uintptr_t child : Children(object)) stack.push_back(child);
  }
  return 0;
}

std::vector<uintptr_t> SkinnedGeometries(uintptr_t root, int maxNodes) {
  std::vector<uintptr_t> out, stack{root};
  while (!stack.empty() && maxNodes-- > 0) {
    const uintptr_t object = stack.back();
    stack.pop_back();
    if (IsNode(object)) {
      for (uintptr_t child : Children(object)) stack.push_back(child);
    } else if (IsGeometry(object) && Get<uintptr_t>(object + engine::geometry::kSkinInstance)) {
      out.push_back(object);
    }
  }
  return out;
}

std::vector<uintptr_t> SkinBones(uintptr_t geometry) {
  std::vector<uintptr_t> out;
  const uintptr_t instance = Get<uintptr_t>(geometry + engine::geometry::kSkinInstance);
  if (!instance) return out;
  const uintptr_t data = Get<uintptr_t>(instance + engine::skin::kInstanceData);
  const uintptr_t bones = Get<uintptr_t>(instance + engine::skin::kInstanceBones);
  const uint32_t count = data ? Get<uint32_t>(data + engine::skin::kDataBoneCount) : 0;
  constexpr uint32_t kMaxBones = 512;  // more means a wrong layout, not a real skin
  if (!bones || count > kMaxBones) return out;
  for (uint32_t i = 0; i < count; ++i) out.push_back(Get<uintptr_t>(bones + i * sizeof(uintptr_t)));
  return out;
}

uintptr_t OwnerReference(uintptr_t object) {
  constexpr int kMaxDepth = 64;
  for (int depth = 0; object && depth < kMaxDepth; ++depth) {
    if (Get<uintptr_t>(object) == engine::kBSFadeNodeVtable)
      if (const uintptr_t ref = Get<uintptr_t>(object + engine::kFadeNodeReference)) return ref;
    object = Get<uintptr_t>(object + engine::av::kParent);
  }
  return 0;
}

bool SafeWrite(uintptr_t address, void const* data, size_t size) {
  if (address < 0x10000) return false;
  __try {
    std::memcpy(reinterpret_cast<void*>(address), data, size);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void Hold(uintptr_t object) {
  if (object) InterlockedIncrement(reinterpret_cast<volatile LONG*>(object + engine::kRefCount));
}

void Release(uintptr_t object) {
  if (!object) return;
  if (InterlockedDecrement(reinterpret_cast<volatile LONG*>(object + engine::kRefCount)) != 0)
    return;
  // ours was the last reference: destroy as the engine's smart pointers do
  using Destroy = void(__thiscall*)(uintptr_t self, uint8_t free);
  const uintptr_t function = Get<uintptr_t>(Get<uintptr_t>(object) + engine::kVtableDestroy);
  if (function) reinterpret_cast<Destroy>(function)(object, 1);
}

int PropagateWorld(uintptr_t object, int maxObjects) {
  const uintptr_t parent = Get<uintptr_t>(object + engine::av::kParent);
  if (!parent) return 0;
  struct Item {
    uintptr_t object;
    Transform parentWorld;
  };
  std::vector<Item> stack{{object, Get<Transform>(parent + engine::av::kWorldRotate)}};
  int written = 0;
  while (!stack.empty() && written < maxObjects) {
    const Item item = stack.back();
    stack.pop_back();
    const Transform local = Get<Transform>(item.object + engine::av::kLocalRotate);
    const Transform world = item.parentWorld * local;
    if (!SafeWrite(item.object + engine::av::kWorldRotate, &world, sizeof world)) continue;
    ++written;
    if (IsNode(item.object))
      for (uintptr_t child : Children(item.object)) stack.push_back({child, world});
  }
  return written;
}

uintptr_t LookupForm(uint32_t formId) {
  namespace map = engine::formMap;
  const uintptr_t formMap = Get<uintptr_t>(engine::kFormMap);
  const uint32_t buckets = formMap ? Get<uint32_t>(formMap + map::kBucketCount) : 0;
  if (!buckets) return 0;
  uintptr_t item = Get<uintptr_t>(Get<uintptr_t>(formMap + map::kBuckets) +
                                  (formId % buckets) * sizeof(uintptr_t));
  constexpr int kMaxChain = 4096;  // a longer chain means a broken pointer
  for (int i = 0; item && i < kMaxChain; ++i) {
    if (Get<uint32_t>(item + map::kItemKey) == formId) return Get<uintptr_t>(item + map::kItemForm);
    item = Get<uintptr_t>(item + map::kItemNext);
  }
  return 0;
}

uint32_t FormIdInName(const std::string& name) {
  const size_t open = name.rfind('('), close = name.rfind(')');
  constexpr size_t kDigits = 8;
  if (open == std::string::npos || close != open + kDigits + 1) return 0;
  uint32_t id = 0;
  for (size_t i = open + 1; i < close; ++i) {
    const char c = name[i];
    const int digit = c >= '0' && c <= '9' ? c - '0'
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                             : -1;
    if (digit < 0) return 0;
    id = id << 4 | uint32_t(digit);
  }
  return id;
}

bool IsWeaponOut(uintptr_t actor) {
  const uintptr_t process = Get<uintptr_t>(actor + engine::refr::kBaseProcess);
  if (!process) return false;
  const uintptr_t function = Get<uintptr_t>(Get<uintptr_t>(process) + engine::kVtableIsWeaponOut);
  if (!function) return false;
  // an MSVC bool return is only defined in AL: read a byte
  using IsWeaponOutFn = uint8_t(__thiscall*)(uintptr_t self);
  uint8_t out = 0;
  __try {
    out = reinterpret_cast<IsWeaponOutFn>(function)(process);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    out = 0;
  }
  return out != 0;
}

bool CameraRows(float rows[3][4]) {
  const uintptr_t graph = Get<uintptr_t>(engine::kSceneGraphSingleton);
  const uintptr_t camera = graph ? Get<uintptr_t>(graph + engine::kSceneGraphCamera) : 0;
  if (!camera) return false;
  float matrix[4][4];
  if (!SafeRead(camera + engine::kCameraWorldToClip, matrix, sizeof matrix)) return false;
  for (int column = 0; column < 4; ++column) {
    rows[0][column] = matrix[0][column];
    rows[1][column] = matrix[1][column];
    rows[2][column] = matrix[3][column];
  }
  return true;
}

Vec3 LocalTranslate(uintptr_t object) { return Get<Vec3>(object + engine::av::kLocalTranslate); }
Vec3 WorldTranslate(uintptr_t object) { return Get<Vec3>(object + engine::av::kWorldTranslate); }

}  // namespace phys::scene
