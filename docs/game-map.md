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

## Measured

- **2026-11-28, M0:** the D3D9 device does not exist yet at `NVSEPlugin_Load` (renderer
  singleton or its device is null), and exists at `kMessage_DeferredInit` (first main-loop
  iteration). Shaders the game creates during startup (`Main_ShaderInit` precedes the main
  loop) are therefore created before we could patch a device vtable obtained at deferred
  init: shader patching needs a hook on device creation (DESIGN.md §5, decided in M1).

## Patched

| Site | What | When | Other mods |
| --- | --- | --- | --- |
| FalloutNV.exe import `kernel32!GetPrivateProfileIntA` | answers `[Display] iSize W/H` with `FNV_PHYSICS_SIZE` | self-test runs only, installed at plugin load (before WinMain reads the INIs; decomp `INISettingCollection::ReadSetting` `0x00C44280` reads integers through this import) | no source in `external/` patches this slot; we chain to whatever it held |
| FalloutNV.exe import `kernel32!WritePrivateProfileStringA` | drops the game's INI writes | self-test runs only | same |

## Do not touch

| Address | Owner | Why |
| --- | --- | --- |
| `0x00BE0FE0` `BSShader::CreateVertexShader`, `0x00BE1750` `CreatePixelShader` | Fallout Shader Loader (jump at entry) | we patch at the device's `CreateVertexShader`, downstream of it |
| `0x00E69470`, `0x00E69A69` (calls to `NiDX9Renderer::IsD3D9Create`) | NVTF flip model (`bUseFlipModel`, off in this profile) | device creation path; audit before any creation hook |
| `0x00FDF3FC..0x00FDF404` (D3DX texture loader imports) | NVTF `bUseDefaultPoolForTextures` | import slots |
| `0x0086B386` main-loop call | xNVSE (`kMessage_MainGameLoop`) | we use the message, not the site |
