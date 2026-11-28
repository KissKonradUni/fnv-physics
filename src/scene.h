// Guarded reads of the engine's scene graph (layouts in src/engine.h). Every read goes through
// SafeRead: a wrong pointer or offset gives an empty value, never a crash. Main thread only.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "src/math.h"

namespace phys::scene {

// Copies `size` bytes from `address`; false when the memory cannot be read.
bool SafeRead(uintptr_t address, void* out, size_t size);

template <typename T>
T Get(uintptr_t address, T fallback = T{}) {
  T value;
  return SafeRead(address, &value, sizeof value) ? value : fallback;
}

// A C string of at most `limit` characters at `address` (empty when unreadable).
std::string String(uintptr_t address, size_t limit = 128);

std::string Name(uintptr_t object);         // NiObjectNET name
std::string ClassName(uintptr_t object);    // NiRTTI name
bool IsNode(uintptr_t object);              // NiNode or subclass
bool IsGeometry(uintptr_t object);          // NiGeometry or subclass

// Children of a node (non-null entries).
std::vector<uintptr_t> Children(uintptr_t node);

// Depth-first search below `root` (inclusive) for an object with this name; 0 when absent.
uintptr_t Find(uintptr_t root, const char* name, int maxNodes = 4096);

// Every skinned geometry below `root`.
std::vector<uintptr_t> SkinnedGeometries(uintptr_t root, int maxNodes = 4096);

// The skin bones of a skinned geometry, in skin order (null entries kept as 0).
std::vector<uintptr_t> SkinBones(uintptr_t geometry);

// The reference whose BSFadeNode is an ancestor of `object`, or 0.
uintptr_t OwnerReference(uintptr_t object);

using phys::Vec3;
Vec3 LocalTranslate(uintptr_t object);
Vec3 WorldTranslate(uintptr_t object);

// Writes `size` bytes to `address`; false when the memory cannot be written.
bool SafeWrite(uintptr_t address, const void* data, size_t size);

// Gamebryo reference counting: Hold keeps an object alive while we point at it across frames;
// Release gives the reference back and destroys the object if it was the last (main thread).
void Hold(uintptr_t object);
void Release(uintptr_t object);

// Recomputes the world transforms of `object` and everything below it from their local
// transforms and the parent's world transform: plain math and memory writes, no engine call
// (the engine's own UpdateDownwardPass hangs when called from inside BeginScene). Bounds are
// not refreshed. Returns the number of objects written.
int PropagateWorld(uintptr_t object, int maxObjects = 256);

// The form with this id, or 0.
uintptr_t LookupForm(uint32_t formId);
// The form id in a node name such as "Weapon WeapPreordCaravanShotgun (001735E3)", or 0.
uint32_t FormIdInName(const std::string& name);

// BaseProcess::IsWeaponOut of an actor reference (false when it has no process).
bool IsWeaponOut(uintptr_t actor);

// The main camera's world-to-clip rows (x, y, w), or false when there is no camera.
bool CameraRows(float rows[3][4]);

}  // namespace phys::scene
