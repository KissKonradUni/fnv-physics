// Engine addresses and layouts (FalloutNV.exe 1.4.0.525, image base 0x00400000).
// Each entry names its source; all are recorded in docs/game-map.md. Layouts read from mod
// headers (JIP LN NVSE, xNVSE) are facts about the game, re-checked against the decomp.
#pragma once
#include <cstdint>

struct IDirect3DDevice9;

namespace phys::engine {

template <typename T>
inline T Read(uintptr_t address) {
  return *reinterpret_cast<const T*>(address);
}

// --- Menus ------------------------------------------------------------------------------------
// bool menuVisible[menuType], indexed by the menu type id itself (0x3E9..0x43C).
// xNVSE GameUI.cpp g_MenuVisibilityArray; JIP GameUI.h MENU_VISIBILITY.
inline constexpr uintptr_t kMenuVisibility = 0x011F308F;
enum MenuType : uint32_t {
  kMenuMessage = 0x3E9,  // MessageMenu (message boxes)
  kMenuLoading = 0x3EF,  // LoadingMenu
  kMenuStart = 0x3F5,    // StartMenu (main menu and pause menu)
};
inline bool MenuVisible(MenuType type) { return Read<uint8_t>(kMenuVisibility + type) != 0; }

// InterfaceManager* singleton (JIP GameUI.h InterfaceManager::GetSingleton); currentMode at
// +0x0C: 1 in gameplay, 2 while a game menu (Pip-Boy, pause menu, dialogue...) is open.
inline constexpr uintptr_t kInterfaceManagerSingleton = 0x011D8A80;
inline constexpr uintptr_t kInterfaceCurrentMode = 0x0C;
inline constexpr uint32_t kModeGameplay = 1;
inline bool GameMenuOpen() {
  const uintptr_t manager = Read<uintptr_t>(kInterfaceManagerSingleton);
  return manager && Read<uint32_t>(manager + kInterfaceCurrentMode) != kModeGameplay;
}

// --- Renderer -----------------------------------------------------------------------------------
// NiDX9Renderer* singleton (JIP netimmerse.h NiDX9Renderer::GetSingleton); the
// IDirect3DDevice9* is its member at +0x288 (JIP: NiDX9Renderer::device).
inline constexpr uintptr_t kRendererSingleton = 0x011F4748;
inline constexpr uintptr_t kRendererDevice = 0x288;
inline IDirect3DDevice9* Device() {
  const uintptr_t renderer = Read<uintptr_t>(kRendererSingleton);
  return renderer ? Read<IDirect3DDevice9*>(renderer + kRendererDevice) : nullptr;
}

// Current BSRenderPass*, set by BSBatchRenderer::RenderPassImmediately (0x00B994F0) before it
// draws a pass and not cleared afterwards (renderer project, game-map: every measured draw had
// one). The pass's geometry is at +0x00.
inline constexpr uintptr_t kCurrentRenderPass = 0x011F91E0;
inline constexpr uintptr_t kRenderPassGeometry = 0x00;

// --- Gamebryo objects ---------------------------------------------------------------------------
// NiObject virtual table: type queries that return `this` for the matching class and null
// otherwise (JIP netimmerse.h NiObject: GetNiNode /*0C*/, GetNiGeometry /*18*/).
inline constexpr uintptr_t kVtableGetNiNode = 0x0C;
inline constexpr uintptr_t kVtableGetNiGeometry = 0x18;
inline constexpr uintptr_t kVtableGetRtti = 0x08;  // NiRTTI*: {const char* name, NiRTTI* parent}

inline constexpr uintptr_t kObjectName = 0x08;  // NiObjectNET: const char* (NiFixedString)

namespace av {  // NiAVObject (JIP netimmerse.h, 0x9C bytes)
inline constexpr uintptr_t kParent = 0x18;          // NiNode*
inline constexpr uintptr_t kFlags = 0x30;           // uint32
inline constexpr uintptr_t kLocalRotate = 0x34;     // 3x3 floats, row-major
inline constexpr uintptr_t kLocalTranslate = 0x58;  // NiPoint3
inline constexpr uintptr_t kLocalScale = 0x64;      // float
inline constexpr uintptr_t kWorldRotate = 0x68;
inline constexpr uintptr_t kWorldTranslate = 0x8C;
inline constexpr uintptr_t kWorldScale = 0x98;
}  // namespace av

namespace node {  // NiNode: NiTArray<NiAVObject*> children at +0x9C (JIP Ni_types.h NiTArray)
inline constexpr uintptr_t kChildren = 0xA0;        // NiAVObject** (array data)
inline constexpr uintptr_t kChildrenUsed = 0xA6;    // uint16 firstFreeEntry: slots in use
}  // namespace node

namespace geometry {  // NiGeometry (JIP netimmerse.h, 0xC4 bytes)
inline constexpr uintptr_t kSkinInstance = 0xBC;  // NiSkinInstance*
}

namespace skin {  // NiSkinInstance (JIP), NiSkinData (decomp include/NiSkinData.h)
inline constexpr uintptr_t kInstanceData = 0x08;      // NiSkinData*
inline constexpr uintptr_t kInstanceRootParent = 0x10;  // NiNode*
inline constexpr uintptr_t kInstanceBones = 0x14;     // NiAVObject** (one per skin bone)
inline constexpr uintptr_t kDataBoneData = 0x40;      // SkinBoneData[boneCount]
inline constexpr uintptr_t kDataBoneCount = 0x44;     // uint32
inline constexpr uintptr_t kBoneDataSize = 0x4C;      // SkinBoneData: SkinTransform skinToBone
                                                      // (0x34), NiSphere (0x10), weights, count
// SkinBoneData::m_kBound: NiSphere {x, y, z, radius} of the vertices weighted to the bone, in
// bone space (decomp niskindata.cpp, NiSkinData_ComputeBoneBounds 0x00A853C0)
inline constexpr uintptr_t kBoneDataBound = 0x34;
}  // namespace skin

// NiRefObject: reference count at +0x04; the virtual at slot 0 destroys the object
// (JIP netimmerse.h NiRefObject: `virtual void Destroy(bool doFree)` /*00*/).
inline constexpr uintptr_t kRefCount = 0x04;
inline constexpr uintptr_t kVtableDestroy = 0x00;

// SceneGraph* singleton (JIP hooks.h / GameUI.cpp `ds:0x11DEB7C`); its main camera at +0xAC.
// NiCamera::worldToCam (float[4][4], row-major) at +0x9C; NiCamera::WorldToScreen uses rows
// 0, 1 and 3 for x, y and w (JIP netimmerse.cpp).
inline constexpr uintptr_t kSceneGraphSingleton = 0x011DEB7C;
inline constexpr uintptr_t kSceneGraphCamera = 0xAC;
inline constexpr uintptr_t kCameraWorldToClip = 0x9C;

// BSFadeNode: the scene root of a reference (vtable from the renderer project's measurement;
// JIP class_vtbls.h kVtbl_BSFadeNode) and its owning reference.
inline constexpr uintptr_t kBSFadeNodeVtable = 0x010A8F90;
inline constexpr uintptr_t kFadeNodeReference = 0xCC;  // TESObjectREFR*

// --- Forms and references -------------------------------------------------------------------
namespace form {  // TESForm (xNVSE/JIP GameForms.h)
inline constexpr uintptr_t kType = 0x04;   // uint8
inline constexpr uintptr_t kRefId = 0x0C;  // uint32
enum Type : uint8_t {
  kTypeNpc = 0x2A,        // TESNPC
  kTypeCreature = 0x2B,   // TESCreature
  kTypeCharacter = 0x3B,  // Character (NPC and player references)
  kTypeCreatureRef = 0x3C,
};
}  // namespace form

// The engine's form map (NiTPointerMap<uint32, TESForm*>*): bucket count at +0x04, buckets at
// +0x08; a bucket chains items {next +0x00, key +0x04, form +0x08}. Read as JIP's
// LookupFormByRefID does (jip_core.cpp), without calling into the engine.
// Not xNVSE's `LookupFormByID = 0x004F9620`: that constant is the GECK's (#elif EDITOR); in
// the game it falls inside ConstructibleObjectOperations::LoadFormReferences, and calling it
// corrupted memory (crash in an AI task thread, 2026-11-28).
inline constexpr uintptr_t kFormMap = 0x011C54C0;
namespace formMap {
inline constexpr uintptr_t kBucketCount = 0x04, kBuckets = 0x08;
inline constexpr uintptr_t kItemNext = 0x00, kItemKey = 0x04, kItemForm = 0x08;
}  // namespace formMap

namespace weapon {  // TESObjectWEAP (JIP GameForms.h)
inline constexpr uint8_t kFormType = 0x28;
inline constexpr uintptr_t kWeaponType = 0xF4;  // uint8 EWeaponType
enum Type : uint8_t {
  kHandToHandMelee = 0, kOneHandMelee = 1, kTwoHandMelee = 2,  // melee and unarmed
  kOneHandPistol = 3, kOneHandPistolEnergy = 4, kTwoHandRifle = 5, kTwoHandAutomatic = 6,
  kTwoHandRifleEnergy = 7, kTwoHandHandle = 8, kTwoHandLauncher = 9,
  kOneHandGrenade = 10, kOneHandMine = 11, kOneHandLunchboxMine = 12, kOneHandThrown = 13,
};
}  // namespace weapon

namespace actorBase {  // TESActorBase (JIP GameForms.h)
inline constexpr uintptr_t kFlags = 0x34;      // TESActorBaseData::flags (+0x30 + 0x04)
inline constexpr uint32_t kFlagFemale = 1;
inline constexpr uintptr_t kFullName = 0xD4;   // TESFullName (+0xD0) String data (+0x04)
inline constexpr uintptr_t kModelPath = 0xE0;  // TESModel (+0xDC) path String data (+0x04)
}  // namespace actorBase

namespace refr {  // TESObjectREFR / MobileObject / Actor (JIP GameObjects.h)
inline constexpr uintptr_t kBaseForm = 0x20;
inline constexpr uintptr_t kPosition = 0x30;     // NiPoint3
inline constexpr uintptr_t kRenderState = 0x64;  // RenderState*: root NiNode at +0x14
inline constexpr uintptr_t kRenderStateRoot = 0x14;
inline constexpr uintptr_t kBaseProcess = 0x68;  // BaseProcess*
}  // namespace refr

// PlayerCharacter* singleton (xNVSE g_thePlayer); third-person flag and first-person root.
inline constexpr uintptr_t kPlayerSingleton = 0x011DEA3C;
inline constexpr uintptr_t kPlayerIsThirdPerson = 0x64A;  // bool
inline constexpr uintptr_t kPlayerFirstPersonNode = 0x694;

// ProcessManager (xNVSE/JIP GameProcess.h, object at this address): the list of actors in the
// high process, tList<Actor> at +0x80 (node {Actor* data, node* next}, the first node inline).
inline constexpr uintptr_t kProcessManager = 0x011E0E80;
inline constexpr uintptr_t kHighActors = kProcessManager + 0x80;

// BaseProcess virtual IsWeaponOut (JIP GameProcess.h /*454*/).
inline constexpr uintptr_t kVtableIsWeaponOut = 0x454;

// TimeGlobal (JIP GameData.h, object at this address): Timer::secondsPassed at +0x0C, the
// game time of the last frame (0 while paused, scaled in VATS slow motion).
inline constexpr uintptr_t kTimeGlobal = 0x011F6394;
inline constexpr uintptr_t kSecondsPassed = kTimeGlobal + 0x0C;

}  // namespace phys::engine
