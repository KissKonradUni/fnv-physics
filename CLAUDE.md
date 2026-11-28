# FNV bone physics — agent brief

> Design and milestones: `DESIGN.md`. Reasons behind choices: `docs/decisions.md`.
> Engine addresses and layouts we rely on: `docs/game-map.md`.

An xNVSE plugin for Fallout: New Vegas (Steam, 1.4.0.525, 32-bit) that adds simple,
customizable soft-body and attachment physics: oriented ellipsoids attached to skeleton
bones, simulated with Verlet integration, that deform **every** skinned mesh near them
(bodies and armor alike) on the GPU, plus sway for holstered weapons. Tuned in game through
a dedicated ImGui menu (Home). Developed on Arch Linux, run under Proton with DXVK.
Read this whole file before doing anything.

## Goal

One 32-bit Windows DLL, `fnv_physics.dll` (i686, MSVC ABI), loaded by xNVSE:

- CPU: particle simulation (Verlet, fixed step) for ellipsoids anchored to bones, and node
  sway for holstered weapons the game already shows.
- GPU: skinned vertex shaders are patched as the game creates them, so each vertex is
  displaced by the ellipsoids around it before skinning. Armor needs no extra weights.
- UI: ImGui overlay on Home with live editing, inspection and selectable input capture.
- Config: per-skeleton profiles in a text file the menu reads and writes.

The game executable is never modified on disk. All changes are runtime hooks or engine
data we read.

## Hard constraints

- **Dependencies, not copies.** Build on the community mods the owner runs (xNVSE, the
  installed NVCS-compatible skeleton, and others where they offer what we need) through
  their public interfaces. Do not copy code from mods. Reading their sources for reference
  is fine; engine layouts learned from them are re-verified against the decomp and recorded
  in `docs/game-map.md` with their source.
- **Prefer engine-facing APIs over addresses:** use an xNVSE interface (messaging, console,
  player controls, event manager) where it offers the operation; raw addresses only
  otherwise, and on the per-frame hot path where calls would be too slow.
- **Before patching or detouring anything,** check whether a mod in the owner's load order
  patches the same function, vtable slot or import (sources in
  `/mnt/hdd/Programming/CPP/fallout_nv_mod/external/`). Record the audit in game-map.md.
- **Fail to vanilla.** Any unknown shader, unexpected layout, missing bone or failed hook
  leaves that object unchanged and logs once. Never crash, never hide geometry.
- **Nothing extra runs with the game.** No Python, no helper process, no external service.
  The DLL and its config file are the whole runtime.
- **Legal:** never commit or embed any part of the game or of a mod: no executable bytes,
  meshes, textures, shader bytecode dumps, captures or screenshots. Read licences before
  using third-party code; libraries we depend on are pinned submodules with their licences.
- **Install hygiene:** never write into the game install or the prefix by hand. Everything
  reaches them through **modlink** (`~/.local/bin/modlink-bin`, collection `falloutnv`):
  our staged tree is listed as an `extra =` development tree in the collection's
  `local.conf`, then `modlink deploy`. `modlink undeploy` must restore the install exactly.
- **Never harm the owner's saves.** Tests load the newest save of the current run
  (`Saves\FNVPlay\`) and never save. Every self-test goes through the save guard in
  `tools/selftest.sh` (copy, hash, compare, restore; DESIGN.md §8), because mods such as
  CASM autosave on their own. Never delete, rename or overwrite a save by hand. If the guard
  reports a change it could not undo, stop and tell the owner.
- **Target what is installed.** Profiles and defaults are made for the owner's current
  setup (Robert's NVCS-based skeleton). No body-mod presets unless the owner asks.

## Reference sources (read-only)

The owner's renderer project, current checkout `/mnt/hdd/Programming/CPP/fnv-renderer-modernization`
(shelved; the install moved to modlink). Its `external/` submodules are not fetched there
yet; until they are, the same sources are in the older checkout
`/mnt/hdd/Programming/CPP/fallout_nv_mod/external/`. That older checkout is otherwise stale:
do not use its `d3d9/` code or its fnvlink tooling. The game runs on DXVK's d3d9.

The renderer project's own code (GPLv3, same owner) may be reused, with its origin noted in
the file and in decisions.md. Its DirectInput filter (`plugin/renderer/input_filter.*`) is
the owner's proven way to keep input from the game while a menu is open.

Reference sources in `external/`:

- `fnv_decomp/` — matching decompilation of 1.4.0.525. `build/units.json` maps addresses to
  functions. Placeholder names are common; the address is the identifier; comments can be
  wrong, the code is the authority.
- `xNVSE/` (plugin API: `nvse/nvse/PluginAPI.h`), `JIP-LN-NVSE/`, `lStewieAl-Tweaks/`,
  `NVTF/`, `Fallout-Shader-Loader/`, `imgui/` — for the plugin API, for layouts, and for the
  list of what each patches.

## Environment (host: Arch Linux, KDE, RX 9070 on RADV)

- **Language:** C++23. **Toolchain:** clang-cl + lld-link + llvm-rc, MSVC SDK/CRT from
  `xwin` (x86) in `~/.xwin`, CMake (Unix Makefiles) with `cmake/clang-cl-x86.cmake`, driven
  by `make`. Static CRT (`/MT`), PDBs always (`/Z7` + `/DEBUG`). MinGW is not acceptable
  (engine classes use MSVC layouts, vtables and `__thiscall`).
- **Runtime:** Steam running (DRM, app 22490 PCR; detect, never hard-code, global 22380 must
  also work), Proton-GE, DXVK d3d9. The game starts through `nvse_loader.exe`
  (`modlink play`, `modlink play --headless` for automated checks).
- **Scripts:** bash for tooling in the repository; C++ for anything non-trivial. The agent
  may use inline or one-off Python for its own analysis while working, but nothing in the
  build, the deployment or the game may require it.

## Repository layout

```
CLAUDE.md          this file
DESIGN.md          architecture, data model, milestones and acceptance
cmake/             toolchain file
external/          pinned third-party libraries (git submodules, with licences)
src/               the plugin
tools/             bash: build staging, deploy, self-test runs
tests/             native unit tests (math, Verlet, shader patcher, config round trip)
docs/              decisions.md, game-map.md, shader-census.md
stage/             build output as a modlink source tree (gitignored)
captures/          self-test screenshots and logs (gitignored)
```

## Dev loop

1. `make` builds the DLL (and native tests) and refreshes `stage/` (symlinks into `build/`).
2. Before every `make` or deploy, check the game is not running: `tools/gamecheck.sh` (`make`
   runs it). The owner may be playing at any time.
3. Our `stage/` is deployed as `extra = .../stage` in the collection's `local.conf`. Its files
   are links into `build/`, so a rebuild needs no redeploy; a changed file list needs
   `modlink deploy`. `modlink status` checks the deployment.
4. Self-test: `tools/selftest.sh <script>` (scripts in `tests/selftest/`, commands in
   `src/selftest.h`). It runs `modlink play --headless` with the script, under the save guard
   and a timeout that kills the whole launch session. Output in `captures/selftest-*/`:
   `result`, `fnv_physics.log`, `launch.log`, `shots/*.png`, `saveguard.txt`. Test runs render
   at 1920x1080 (`--size WxH`, or `--size profile` for the owner's 3440x1440): the plugin
   answers the game's INI read in memory and drops the game's INI writes for the run.
5. Win32 unit tests run under system Wine in a private prefix: `tools/wine-run.sh <exe>`.
   Never use the game's prefix for that.
6. Logs: `fnv_physics.log` with a per-frame counter. Crash reports come from the installed
   CrashLogger mod.

## Working style

- Small, verifiable steps; a self-test or unit test after each meaningful change.
- **No magic numbers:** engine addresses, offsets, vtable slots, register indices, enum
  values and limits are named constants with a comment saying what they are and where they
  come from (engine layouts live in one header). No one-letter names for such values.
- Keep `docs/decisions.md` current: what was chosen, why, what was rejected.
- When stuck on an environment issue for more than a few attempts, stop and write down
  what was tried instead of trying random variations.
- **Visual and feel tests are the owner's.** Physics needs motion, so still screenshots show
  little: the agent's self-tests verify numbers and invariants (census counts, particle
  offsets and limits, zero-displacement identity, clean logs) and use screenshots only as a
  sanity check that nothing broke. Hand every visible change to the owner to try in play.
  Ask before anything that changes how the game looks outside the mod's own effect.
- Use the owner's writing style for docs and commit messages (commits: English, past tense,
  sentence case, ending with a full stop, specific).
- Commit at least once per milestone, after its checks pass. A `Co-Authored-By` trailer is
  fine; never put a remote session link or id in a commit.

## Things that will bite you

- **ABI bools:** a `bool` returned by MSVC-built engine or plugin code is only reliable in
  AL; declare such returns as a byte type and compare against zero.
- **Argument evaluation order:** MSVC evaluates arguments right to left;
  `Helper(obj->Get(&p), p)` reads `p` before it is filled.
- **Console script lines** sent through xNVSE are compiled as scripts: `;` starts a comment
  even inside quotes. The call's result is the game's `Script::Run` result and means nothing
  (true on a failed compile, false on working commands such as `load`): check effects.
- **Locale:** the host uses a decimal comma (hu_HU). Use `LC_ALL=C` when a script parses
  numbers from `stat`, `time`, `$EPOCHREALTIME` and the like.
- **Headless runs are fast** (hundreds of fps): waits that must cover animations are in
  milliseconds, not frames.
- **Check every engine address you call against the decomp** (`build/units.json`: it must be a
  function's entry for this runtime). Mod headers mix runtime and GECK constants (`#if
  RUNTIME` / `#elif EDITOR`): xNVSE's `LookupFormByID = 0x004F9620` is the GECK's and lands
  mid-function in the game, which corrupted memory. Prefer reading engine data over calling.
- **The game's process name is `[FNV] Main`**, not `FalloutNV.exe` (a mod names the main
  thread). Detect the game by the Windows path in argv[0] (`tools/gamecheck.sh`).
- **Mod INIs the game rewrites** (e.g. `Data/config/*.ini`) live in modlink's overwrite
  tree, which wins over the staged copy at deploy. Change a key there and in the recipe
  (`ini = ...`), never in the game folder.
- **Sandboxed process lists** can miss Steam; check in the host context before concluding
  Steam is not running.
- **Undeploy archives runtime files** (logs, files the game created) into modlink's
  overwrite/strays trees; saves are never touched. Never deploy or undeploy while the game
  runs.
