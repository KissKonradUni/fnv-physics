// Origin: the owner's renderer project (fnv-renderer-modernization, common/nvse_api.h, GPLv3).
// Minimal view of the xNVSE plugin ABI: only the members this project calls.
// Written from the interface layout documented in xNVSE's PluginAPI.h (external/xNVSE);
// struct members are in ABI order and must not be reordered.
#pragma once
#include <cstdint>

struct CommandInfo;
class TESObjectREFR;

using PluginHandle = uint32_t;

// A `bool` returned by foreign (MSVC-built) code is only guaranteed to be zero / non-zero in AL.
// Declaring it as `bool` here lets clang assume exactly 0 or 1 and miscompile on anything else,
// so every bool crossing the ABI is a byte and is compared against 0.
using AbiBool = uint8_t;
constexpr PluginHandle kPluginHandle_Invalid = 0xFFFFFFFF;

enum NVSEInterfaceId : uint32_t {
  kInterface_Serialization = 0,
  kInterface_Console = 1,
  kInterface_Messaging = 2,
  kInterface_CommandTable = 3,
  kInterface_Script = 6,  // NVSEScriptInterface
};

struct NVSEInterface {
  uint32_t nvseVersion;
  uint32_t runtimeVersion;
  uint32_t editorVersion;
  uint32_t isEditor;
  AbiBool (*RegisterCommand)(CommandInfo* info);
  void (*SetOpcodeBase)(uint32_t opcode);
  void* (*QueryInterface)(uint32_t id);
  PluginHandle (*GetPluginHandle)();
  AbiBool (*RegisterTypedCommand)(CommandInfo* info, uint32_t returnType);
  const char* (*GetRuntimeDirectory)();
  uint32_t isNogore;
};

struct NVSEConsoleInterface {
  uint32_t version;
  AbiBool (*RunScriptLine)(const char* buf, TESObjectREFR* object);
  // version >= 3
  AbiBool (*RunScriptLine2)(const char* buf, TESObjectREFR* callingRef, bool suppressConsoleOutput);
};

struct NVSEMessagingInterface {
  struct Message {
    const char* sender;
    uint32_t type;
    uint32_t dataLen;
    void* data;
  };
  using EventCallback = void (*)(Message* msg);

  enum : uint32_t {
    kMessage_PostLoad = 0,
    kMessage_ExitGame = 1,
    kMessage_ExitToMainMenu = 2,
    kMessage_LoadGame = 3,
    kMessage_SaveGame = 4,
    kMessage_PreLoadGame = 6,
    kMessage_ExitGame_Console = 7,
    kMessage_PostLoadGame = 8,
    kMessage_PostPostLoad = 9,
    kMessage_NewGame = 14,
    kMessage_DeferredInit = 18,
    kMessage_MainGameLoop = 20,
    kMessage_OnFramePresent = 24,  // data: int* (1 while a loading screen is shown)
  };

  uint32_t version;
  AbiBool (*RegisterListener)(PluginHandle listener, const char* sender, EventCallback handler);
  AbiBool (*Dispatch)(PluginHandle sender, uint32_t messageType, void* data, uint32_t dataLen,
                      const char* receiver);
};

struct PluginInfo {
  enum { kInfoVersion = 1 };
  uint32_t infoVersion;
  const char* name;
  uint32_t version;
};

constexpr uint32_t kRuntimeVersion_1_4_0_525 = 0x040020D0;

class Script;

// NVSEArrayVarInterface::Element (PluginAPI.h): a union and a type byte. Results of
// numeric functions need no cleanup; string results are allocated by the game's heap and
// are never requested by this plugin.
struct NVSEElement {
  union {
    char* str;
    void* pointer;
    double number;
  };
  uint8_t type = 0;
};
static_assert(sizeof(NVSEElement) == 16);
enum : uint8_t { kElementInvalid = 0, kElementNumeric = 1, kElementString = 3 };

// NVSEScriptInterface (PluginAPI.h, kVersion 1). Main thread only. A compiled Script is
// owned by xNVSE and lives for the process: compile once, call many times.
struct NVSEScriptInterface {
  AbiBool (*CallFunction)(Script* function, TESObjectREFR* callingObject, TESObjectREFR* container,
                          NVSEElement* result, uint8_t numArgs, ...);
  uint32_t (*GetFunctionParams)(Script* function, uint8_t* paramTypesOut);
  void* ExtractArgsEx;
  void* ExtractFormatStringArgs;
  AbiBool (*CallFunctionAlt)(Script* function, TESObjectREFR* callingObject, uint8_t numArgs, ...);
  Script* (*CompileScript)(const char* scriptText);
  Script* (*CompileExpression)(const char* expression);
};
