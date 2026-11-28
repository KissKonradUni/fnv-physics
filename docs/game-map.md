# Game map

Engine addresses, layouts and patch sites this plugin relies on (FalloutNV.exe 1.4.0.525,
image base 0x00400000), with their source and what other mods do there. Constants live in
`src/engine.h`. Sources: the decomp and mod sources in the renderer project's `external/`
(see CLAUDE.md). A layout taken from a mod's headers is a fact about the game, re-checked
against the decomp; no mod code is copied.

## Read

| Address / offset | What | Source | Other mods |
| --- | --- | --- | --- |
| `0x011F308F` | `bool menuVisible[menuType]`, indexed by the menu type id (MessageMenu `0x3E9`, LoadingMenu `0x3EF`, StartMenu `0x3F5`) | xNVSE `GameUI.cpp` `g_MenuVisibilityArray`; JIP `GameUI.h`; used by the renderer's control plugin | read only |
| `0x011F4748` | `NiDX9Renderer*` singleton; `+0x288` its `IDirect3DDevice9*` | JIP `netimmerse.h` (`GetSingleton`, member `device`); renderer control plugin | read only |
| `0x011F91E0` | current `BSRenderPass*`, geometry at `+0` | renderer project game-map (`BSBatchRenderer::RenderPassImmediately` `0x00B994F0`) | read only; M1: every actor skinned draw resolves |
| NiObject vtable `+0x08/+0x0C/+0x18` | GetRTTI, GetNiNode, GetNiGeometry | JIP `netimmerse.h` | called (type queries) |
| NiAVObject `+0x18` parent, `+0x34/+0x58/+0x64` local rotate/translate/scale, `+0x68/+0x8C/+0x98` world | | JIP `netimmerse.h`; M1 values plausible | read |
| NiNode `+0x9C` children `NiTArray` (data `+0xA0`, used `+0xA6`) | | JIP `Ni_types.h` | read |
| NiGeometry `+0xBC` skin instance; NiSkinInstance `+0x08` data, `+0x14` bones; NiSkinData `+0x40` bone data (0x4C each), `+0x44` count | | JIP `netimmerse.h`, decomp `include/NiSkinData.h` | read |
| BSFadeNode vtable `0x010A8F90`, reference `+0xCC` | owner of a scene root | JIP `class_vtbls.h`; renderer project | read |
| TESForm `+0x04` type, `+0x0C` id; REFR `+0x20` base, `+0x30` position, `+0x64` render state (root `+0x14`); TESActorBase `+0x34` flags (bit 0 female), `+0xD4` name, `+0xE0` model path | | xNVSE/JIP `GameForms.h`, `GameObjects.h` | read; NPC model path empty (see shader-census.md) |
| `0x011DEA3C` player; `+0x64A` third person, `+0x694` first-person root | | xNVSE `g_thePlayer`; JIP `GameObjects.h` | read |
| `0x011E0E80` ProcessManager, `+0x80` high-process `tList<Actor>` | | JIP `GameProcess.h` | read |

## Measured

- **2026-11-28, M0:** the D3D9 device does not exist yet at `NVSEPlugin_Load` (renderer
  singleton or its device is null), and exists at `kMessage_DeferredInit` (first main-loop
  iteration). Shaders the game creates during startup (`Main_ShaderInit` precedes the main
  loop) are therefore created before we could patch a device vtable obtained at deferred
  init: shader patching needs a hook on device creation (DESIGN.md §5, decided in M1).

- **2026-11-28, M1:** the game loads `D3D9.DLL` and resolves `Direct3DCreate9Ex` and
  `Direct3DCreate9` through its `GetProcAddress` import (decomp `InitD3D9CreateFunctions`
  `0x00E69410`) at about 0.25 s, after plugin load; it creates the device with the plain
  interface. All 467 vertex shaders exist by the main menu. Census: docs/shader-census.md.

- **2026-11-28, M4:** every skinned vertex shader (129) is patched and DXVK accepts all of them;
  caps 6 to 8 ellipsoids (4 to 8 since inflate added 3 slots per ellipsoid, M5). No foreign write into c201+ was seen. On the Strip save: 14
  simulated actors, 227 skinned meshes, about 200 deformed draws and 114 constant uploads per
  frame, about 60 µs of simulation per frame.

- **2026-11-28, M5 (loop patch):** the constant window moved to c128. Statically no skinned
  shader reads c128 or above or uses integer constants (the patcher refuses any that would);
  at run time the highest float register anything else wrote, over the main menu, a load,
  first and third person and the Strip, was **c97**; nobody wrote i0. The skin bone bounds
  (`SkinBoneData +0x34`, NiSphere in bone space) cull about 65 ellipsoid-mesh pairs per frame
  on the Strip: 41 meshes get ellipsoids (was 64), 135 ellipsoids (was 196).

## Patched

| Site | What | When | Other mods |
| --- | --- | --- | --- |
| FalloutNV.exe import `kernel32!GetPrivateProfileIntA` | answers `[Display] iSize W/H` with `FNV_PHYSICS_SIZE` | self-test runs only, installed at plugin load (before WinMain reads the INIs; decomp `INISettingCollection::ReadSetting` `0x00C44280` reads integers through this import) | no source in `external/` patches this slot; we chain to whatever it held |
| FalloutNV.exe import `kernel32!WritePrivateProfileStringA` | drops the game's INI writes | self-test runs only | same |
| FalloutNV.exe import `kernel32!GetProcAddress` | returns our wrappers for `Direct3DCreate9` / `Direct3DCreate9Ex` from d3d9.dll; everything else passes | always, from plugin load | no source in `external/` patches this slot. NVTF's flip-model hook wraps the call to `0x00E69410` and still works through it |
| `IDirect3D9` vtable slot 16 `CreateDevice` (20 `CreateDeviceEx`) | patches the created device | always | DXVK's tables; chained |
| `IDirect3DDevice9` vtable slots 81, 82, 91, 92 (DrawPrimitive, DrawIndexedPrimitive, CreateVertexShader, SetVertexShader) | M4: skinned vertex shaders patched at creation; the bound shader tracked (and swapped for its original with the menu's "Original shaders"); per-draw ellipsoid constants | always (census listeners only in self-test runs) | chained. Shader Loader calls the device's CreateVertexShader after its own `0xBE0FE0` jump, so its loose shaders are patched too; no source in `external/` patches these slots |
| `IDirect3DDevice9` vtable slot 94 (SetVertexShaderConstantF) | M4: notices writes by anyone else into our range (c128+ since M5), so our cached upload is redone; records the highest register anyone else writes | always | chained; no source in `external/` patches this slot (audit 2026-11-28: JIP, Stewie's Tweaks, NVTF, Shader Loader, xNVSE, UIO, LOD flicker fix, terrain) |
| `IDirect3DDevice9` vtable slot 96 (SetVertexShaderConstantI) | M5: notices writes by anyone else to `i0`, the patch's loop count | always | chained; no source in `external/` calls or patches it (audit 2026-11-28) |

## Do not touch

| Address | Owner | Why |
| --- | --- | --- |
| `0x00BE0FE0` `BSShader::CreateVertexShader`, `0x00BE1750` `CreatePixelShader` | Fallout Shader Loader (jump at entry) | we patch at the device's `CreateVertexShader`, downstream of it |
| `0x00E69470`, `0x00E69A69` (calls to `NiDX9Renderer::IsD3D9Create`) | NVTF flip model (`bUseFlipModel`, off in this profile) | device creation path; audit before any creation hook |
| `0x00FDF3FC..0x00FDF404` (D3DX texture loader imports) | NVTF `bUseDefaultPoolForTextures` | import slots |
| `0x0086B386` main-loop call | xNVSE (`kMessage_MainGameLoop`) | we use the message, not the site |
