# Decisions

Newest last. Each entry: what was chosen, why, what was rejected.

## 2026-11-28 — Approach (owner questionnaire)

- **Scope v1:** breasts, buttocks and holstered weapons; the bone list is generic in the
  config. Actors: the player plus high-process actors within a distance, closest first,
  capped. Groups are matched **by skeleton**, with an optional sex filter per group.
- **Weapons:** only the weapons the game already shows on the actor (holstered) get sway.
  Showing extra, non-equipped weapons on the back is out of scope.
- **Deformation fully at run time on the GPU**, so nothing depends on body mods beyond the
  skeleton. Oriented ellipsoids attached to any bone, editable in the menu (bone, size,
  orientation, weight, falloff). Normal correction only if the missing correction is visible.
  Done at the D3D9 level (vertex-shader bytecode patching at creation, per-draw constants).
  Rejected:
  - a Vulkan layer: it cannot tell which actor a draw belongs to, and it would be DXVK-only;
  - an offline auto-weighter writing NIF copies: it must be re-run whenever mods change,
    and it depends on per-mesh weights again.
- **Default: bones are not moved for soft-body groups.** The body and the armor over it
  then deform by the same field and do not clip into each other. Driving the real bone
  for natively weighted meshes is an optional per-group mode.
- **Physics:** Verlet integration with a fixed step. Several ellipsoids per region, with
  "follow", avoid the rigid one-bone look. SIMD (SSE2, later AVX) after the scalar version
  works. No collisions in v1; the defaults should not move so far that they clip badly.
- **UI:** ImGui on **Home**. Buttons in the menu choose how it takes input from the game
  (menu / walk / watch, plus pause). Plain ImGui with a theme first, fancy later. If ImGui
  cannot get there, RmlUi with our own D3D9 renderer is the fallback. Browser engines are
  rejected because they run helper processes.
- **Config:** a text file next to the DLL. INI if it is enough. If not, a fast, small
  library; the owner likes reflect-cpp. No body presets: profiles per skeleton only, made
  for the installed setup. (Proposal in DESIGN.md §10: TOML via reflect-cpp from the start.)
- **Dependencies:** xNVSE required. The skeleton is a required data dependency. Other mods
  are used through their interfaces where they offer something; their code is not copied.
- **Project:** C++23, clang-cl, `git init`, GPLv3, plugin `fnv_physics`. Self-test mode
  inside the plugin, run through `modlink play --headless`. Deployment through modlink's
  `extra =` development tree.
- **Python:** the agent may use inline or one-off Python while working. Nothing in the
  build, the deployment or the running game may need it.

## 2026-11-28 — Shader Loader is a neighbour, not a source

Fallout Shader Loader (installed; LGPL-2.1) replaces the engine's shader-creation function
`0xBE0FE0` with a jump and ends in `IDirect3DDevice9::CreateVertexShader`. We patch at that
device method, so its loose shaders are patched like packaged ones. We never hook `0xBE0FE0`,
and we listen for its `SL_ShaderRefresh` message to reset our table of patched shaders. Its
code is not copied.

## 2026-11-28 — Owner answers to the design draft

- **Config is JSON through reflect-cpp** (bundled yyjson: small and fast, one dependency).
  It was chosen over TOML (needs toml++ besides reflect-cpp) and INI (cannot hold nested
  lists of ellipsoids cleanly). The file is mostly written by the menu, so missing comments
  matter little.
- **Real bones of skinned meshes are never moved**; soft-body groups act only through the
  ellipsoids. The optional "drive bone" mode was dropped.
- **Falloff:** from the ellipsoid's origin, with a strength and an exponent,
  `w = max(1 − u², 0)^falloff`. This replaces the smoothstep/hardness form.
- **Input:** the renderer project's DirectInput filter, which the owner found reliable, in
  three modes (menu / walk / watch). There is no world pause.
- **First person:** the third-person body is not drawn at all (shadow included), so the
  player is simulated only in third person.
- **Tests use the newest save of the current run** (`Saves\FNVPlay\`) and must not harm any
  save. CASM autosaves into that folder, so every self-test runs under a save guard: copy,
  hash, compare, restore.
- **Register budget and device timing** are decided by the agent from the M1 measurements.
- **Reference checkout:** the renderer project was re-cloned to
  `/mnt/hdd/Programming/CPP/fnv-renderer-modernization` (shelved, at "Shelve the renderer;
  the installation moves to modlink"). Its `external/` is not fetched yet; the older
  checkout still holds those sources.

## 2026-11-28 — M0 foundation

- **Crash reports come from CrashLogger**, which is installed: no crash handler of our own
  competes with it for the unhandled-exception filter.
- **Reused from the owner's renderer project** (origin noted in each file): the xNVSE API
  header, the line logger and file helpers (adapted), back-buffer screenshots, the menu and
  loading checks of its control plugin.
- **Self-test inside the plugin**, started by `FNV_PHYSICS_SELFTEST` (modlink starts the game
  directly through gamescope and Proton, so the environment reaches it). The renderer's
  harness (file channel + `fnvrun`) was not revived: one script file per run is enough here.
- **Save guard** (`tools/saveguard.sh`, tested by `tests/saveguard_test.sh` on a throwaway
  folder) around every launch. The owner also keeps a tarball of the save folder on the
  desktop (`FalloutNV-Saves-20261128-165629.tar.gz.bak`).
- **Game detection by argv[0]:** the game's process name is `[FNV] Main` (a mod names its
  main thread), so name matching missed the running game. `tools/gamecheck.sh` matches the
  Windows path Wine puts in argv[0].
- **HairPatcher's startup popup is off** (owner request): `ini = ... [Options] Message = 0` in
  its recipe, plus the same key in the game-written copy in modlink's overwrite tree, which
  wins at deploy (its other keys, e.g. `Mirror=1`, were left as the game wrote them).
- **`dismiss` at the main menu:** the loading-menu flag stays set until the first load, so
  only a loading screen outside the main menu counts as busy there.
- **reflect-cpp v0.27.1 + bundled yyjson** builds with clang-cl for i686 and round-trips JSON
  (`reflect_smoke`, run under a private Wine prefix by `tools/wine-run.sh`).
- Pins: ImGui v1.93.1, reflect-cpp v0.27.1 (submodules).
- Result: `tests/selftest/boot.txt` boots, loads the owner's quicksave, takes screenshots and
  quits in about 17 s; the guard reported the saves untouched.

## 2026-11-28 — Test resolution without touching the profile

Owner: previews should run at 1280x720 or 1920x1080, not the profile's 3440x1440. modlink
sizes gamescope from the INI and the game renders at `iSize W/H`. Plugins load at CRT start-up,
before WinMain reads the INIs, so in self-test runs the plugin swaps the exe's
`GetPrivateProfileIntA` import and answers `[Display] iSize W/H` (default 1920x1080,
`tools/selftest.sh --size`). It also drops the exe's `WritePrivateProfileStringA` calls for the
run, so the test size can never be written into the owner's profile INIs. Rejected: a modlink
test profile (switching redeploys, and a crash would leave the owner on it); editing the
profile INIs (the owner's files).

## 2026-11-28 — M1 census results and the choices they settle

docs/shader-census.md has the numbers.
- **Device hook:** the exe's `GetProcAddress` import, wrapping `Direct3DCreate9(Ex)`, then
  vtable slots of the interface and the device. The exe imports nothing from d3d9 but
  `D3DPERF_SetOptions`, so an import hook of `Direct3DCreate9` itself was not possible.
  Rejected: creating a throwaway device at load to find the vtable (a second Vulkan device
  under DXVK at start-up).
- **Patch form:** straight-line code (no `loop`/`rep`): every skinned shader is `vs_2_0`
  without flow control, with room for 5 to 18 ellipsoids. Per-shader cap `min(room, 8)`.
- **Constants from c200:** skinned shaders read at most up to about c118 (relative bone
  palettes from bases c14 to c64, 18 bones at most); non-skinned ones at most c45.
- **Per-draw identity through the current render pass works** for every actor skinned draw.
  Skinned-shader draws of unskinned world geometry get zeros (identity).
- **Console results are not trusted:** xNVSE returns the game's `Script::Run` result, false
  for working `load` and `ToggleFirstPerson` lines. Self-tests check effects.
- **Third person in tests through JIP LN's `ToggleFirstPerson 0`.**

## 2026-11-28 — M2 menu

- **ImGui's stock DX9 backend at xNVSE's `OnFramePresent`**, on the back buffer between our
  own BeginScene/EndScene. The backend saves and restores the device state with a state block
  (DXVK supports it), and the previous render target and viewport are put back, so the
  engine's render-state cache stays true. A device `Reset` hook releases and recreates its
  resources.
- **Input:** the renderer project's DirectInput filter, extended with a mouse-only mode:
  Menu holds back keyboard and mouse, Walk only the mouse, Watch nothing. Under Wine keyboard
  and mouse share one method table. Cursor from `GetCursorPos` scaled to the back buffer,
  buttons polled, keys synthesized from DirectInput for ImGui's Win32 backend (no input
  messages reach the window in this setup, renderer finding). xNVSE's player-controls
  interface is not needed: nothing reaches the game while filtered.
- The menu closes when a game menu opens (`InterfaceManager` mode != gameplay), and hides
  without closing while the game is in the background or a loading screen shows.
- Font: the first of Segoe UI, Tahoma, Arial in the Windows fonts folder (Wine: Tahoma),
  17 px at 1080 lines, scaled with the display height. `imgui.ini` is never written.
- The self-test checks that the menu draws in each mode; input itself is the owner's to try.

## 2026-11-28 — Menu fixes after the owner's first try

- **Watch could lock the menu:** it takes no input and Home reopened it in Watch again. Home
  now reopens in the last interactive mode (Walk by default); `tests/selftest/menu.txt`
  checks it.
- **Scale was a bit big at 3440x1440** (17 px × 1440/1080 = 23 px). Now a 16 px base scaled by
  height / 1200 (19 px at 1440 lines, 14 px at 1080), times a UI scale slider in the Status
  tab (0.6 to 2.0, session only until the config file exists in M5). ImGui 1.93 rasterizes
  fonts at any size, so one TTF load serves every scale.

## 2026-11-28 — Soft-body solver (M3, out of game)

`src/softbody.*`, tested by `tests/physics_test.cpp` (plots in `build/native/plots/`).
- **Verlet after Pezzza's VerletSFML** (MIT, read for reference, not copied): position and
  previous position, no stored velocity; constraints project the position only. The game's
  variable frame time is split into equal substeps (at most 1/240 s, at most 32), with
  time-corrected Verlet across changing step lengths; frames above 0.1 s are hitches and
  are clamped. VATS and pauses come in through the game's scaled frame time.
- **The offset from the target is simulated, not the world position:** a world-space spring
  lags `2ζv/ω` behind anything moving at constant speed. Only the target's acceleration,
  gravity and the anchor's turning drive the offset. Parameters are physical: frequency (Hz),
  damping ratio, gravity scale, inertia, lever and rotation scale, limit ellipsoid.
- **Turning (owner):** the target is a world point, so turning moves it on a circle; the offset
  is kept in world axes. A `lever` adds rotational inertia (`α × r + ω × (ω × r)`).
  Damping acts on velocity *relative to the turning body*, and the acceleration estimate is
  carried forward by the frame's rotation and low-passed in the anchor's frame. Before those
  two fixes a steady turn dragged the region sideways by 22% of its outward offset; now about
  2%, and the outward offset matches `ω²r / (ω_s² − ω²)` within 0.1%.
- **Float quantization** at world scale (0.008 units at y ≈ 1e5) turned out harmless:
  0.0015 units of noise, because the spring filters it. The acceleration low-pass (25 ms) stays
  for frame-rate consistency: the 30 fps error against a 1000 fps reference fell from 7.5% to
  1.5% (60 fps: 0.9%, jittered 25-200 fps: 1.4%).
- **The falloff is never evaluated in world space** (weights off by 0.004 there): the GPU works
  in each mesh's bind space.

## 2026-11-28 — M3 in game: regions, weapon sway, debug view

- `src/world.*` simulates the player (third person) and high-process actors within range:
  regions bound to bones by name, cached per root node, which is held by reference.
- **The game re-applies the holstered weapon model's local transform every frame**, before its
  update (measured: a rotation written at the main-loop message was gone by render). The swing
  is simulated at the main loop and applied at the frame's first BeginScene (after the game's
  update, before any draw), on top of the local rotation the game just set.
- **Calling the engine's `UpdateDownwardPass` from inside BeginScene hangs the game** (no crash
  log; one BeginScene per frame, main thread). The weapon subtree's world transforms are
  recomputed by hand instead (world = parent world ∘ local, written into the nodes; bounds not
  refreshed). Measured after the game's update: local = written, world = bone × local, a
  forced 20° swing shows as 20° from rest.
- Defaults (placeholders, gravity off): breasts on `breast.L/R` (2.2 Hz, ζ 0.2, limit 2.5),
  buttocks on `Bip01 L/R Buttock` (2.8 Hz, ζ 0.3, limit 2), weapon tip (0, 25, 0), 10° max.
- Cost: 8 to 12 µs per frame for 3 actors and 8 regions.

## 2026-11-28 — Owner's first play of M3, and a crash of ours

- **Melee and unarmed weapons spun about their grip** (power fist, machete): only firearms swing
  by default; melee/unarmed and grenades/mines/thrown are menu options. The type comes from the
  weapon form named in the model node (`Weapon WeapLaserRifle (00004336)`), looked up in the
  engine's form map. Unknown type: no swing.
- **Crash of ours:** the first lookup called xNVSE's `LookupFormByID = 0x004F9620`, which is the
  GECK's address (`#elif EDITOR`); in the game it is 0x80 bytes into
  `ConstructibleObjectOperations::LoadFormReferences`. It corrupted memory and an AI task
  thread crashed after loading the owner's new save (simulation off: no crash; weapon logic
  without the lookup: no crash). Now the form map is read directly, as JIP does. CLAUDE.md
  rule: check every called address against the decomp; prefer reading data over calling.
- **No sway with the menu open:** the menu's own BeginScene (at present) took the frame's
  "first BeginScene" and applied the swing after rendering. The frame boundary now moves after
  the menu draws; the physics self-test checks the swing with the menu open and closed.
- **Gun a bit too jiggly:** 2.8 Hz, damping 0.3, 7° (was 2.0 Hz, 0.15, 10°).
- **Breasts forward and slightly larger:** regions can place their shape along the parent
  bone's axes (default), so breast.L/R share forward (+Y of Spine2) although their own axes
  are rotated and mirrored. Default centre 2 units forward, radius 6 (was 5.5 at the origin).
- Tests: `load quicksave` picks up the owner's newest save (overwritten in play).

## 2026-11-28 — Melee weapons swing again; the holster spot decides

- Owner: excluding every melee weapon looked wrong for many of them. One- and two-handed melee
  weapons now swing by default; only unarmed (fist) weapons are off, by type (menu option).
- **Holster spot:** whatever the type, a weapon whose `Weapon` bone hangs on an arm or hand
  never swings. Walking up from the bone's parent, a torso or leg bone (`Spine`, `Pelvis`,
  `Neck`, `Thigh`, `Calf`) means a back, side or hip holster; an arm bone (`Clavicle`,
  `UpperArm`, `Forearm`, `ForeTwist`, `Hand`, `Finger`) means worn on the arm. Checked again
  whenever the parent changes. Measured: Veronica's holstered power fist sits on
  `Bip01 R ForeTwist`; rifles and shotguns on `Bip01 Spine2`.
- **Side-holstered melee weapons spun (owner).** The swing goes on top of the local rotation the
  game sets each frame, which it does for rifles on the back. When the local rotation still
  holds our previous write bit for bit, the game did not set it again, and the swing now goes
  on the remembered rest instead of on our own write (which compounded every frame). The
  physics self-test logs which case each holstered weapon is in.

## 2026-11-28 — M4 GPU deformation, first in game (work in progress)

- `src/patch.*` (tests/patch_test.cpp, with an SM2/3 interpreter): weights are taken at the bind
  position (the input register), so overlapping ellipsoids add up independently of order;
  `c200` is the shader's own `def (0, 1, 0, 0)` and never uploaded. Zero constants give
  bit-identical outputs; with ellipsoids the output equals the original fed p + Σ D·w(p) exactly.
- `src/deform.*`: lock-free shader table (pointer -> cap, overwritten on each creation, so
  Shader Loader refreshes need no reset); per-draw lookup through the current render pass;
  constants uploaded only when they change; `SetVertexShaderConstantF` (slot 94) is hooked to
  detect foreign writes into c201+ (none measured).
- Measured (tests/selftest/deform.txt): 129 of 129 skinned shaders patched and accepted by DXVK,
  caps 6 to 8, 112 shader-model-1 shaders left alone; 14 records on the player's and Veronica's
  torso, body and armor meshes; 46 uploads per frame; 6.94 ms mean frame time headless
  (no unpatched baseline yet).

## 2026-11-28 — Owner's first play of M4, and the next features

- **It works and looks good in play; performance is fine on the Strip.** The owner keeps the
  effect subtle (the existing geometry limits what looks right). Collisions may not be needed:
  the current regions work without them. They stay on the "later" list, not planned.
- **Defaults from the owner's tuning** (menu screenshots; nothing was saved, the config file is
  M5). Breasts: centre 2 forward, radius 8, falloff 1.5, 3.5 Hz, damping 0.2, limit 1.5, no
  gravity. Buttocks: radius 8, falloff 1.5, 2.8 Hz, damping 0.3, gravity 0.3, limit 1. The two
  sides had drifted apart by accident (falloff 1.0, gravity 0.29); the owner confirmed 1.5 and
  0.3 for both.
- **The full editor is planned (M5):** add, remove and duplicate groups and ellipsoids anywhere,
  a bone picker from the selected actor's skeleton, seed from bone, save / revert / reset.
  Decided for it (owner, or the recommended default where the owner did not object):
  - **Inflate / deflate:** one signed amount per ellipsoid, radial from its centre:
    `p += (p − c) · amount · w`, with the same falloff weight. Static (not simulated); the
    simulated displacement adds on top. About 3 more shader slots and 1 more constant register
    per ellipsoid. Rejected: along the vertex normal (shadow shaders often have no normal, so
    shadows would not match); per-axis amounts (3× the shader cost) for now.
  - **Shape-only ellipsoids:** a "Simulate" switch per ellipsoid; off means inflate/deflate only.
  - **Copy to other side** for left/right pairs (mirrors centre and rotation).
  - Profiles per skeleton only; per-NPC overrides later. Placement by numbers with the selected
    ellipsoid highlighted in the debug view; dragging in 3D later.
- **Order:** finish M4's checks, the debug-view camera fix (spheres misaligned in first person,
  deformation unaffected) and a live acceleration readout (dancers on the Strip barely move:
  probably the subtle limits, to be measured), then M5 config, then the editor with inflate.

## 2026-11-28 — M4 done

- **Identity in game:** patched shaders with zero constants draw what the unpatched originals
  draw (tests/selftest/identity.txt: the world frozen with `sgtm 0`, shots in alternating
  modes; the difference stays at the frame-to-frame noise, at most a few dozen pixels by one
  level, while the kicked regions change about 7000 pixels). The owner then asked to stop
  pixel-exact checks: it looks right in play. The script stays for regressions.
- **Original shaders on demand:** each patched shader's bytecode is kept and its unpatched
  original created on first use, bound instead when the menu's "Original shaders" is on.
- **Frame time:** the headless run is capped at 144 fps (6.95 ms either way), so it shows no
  cost; the owner finds performance fine on the Strip. No unpatched baseline was taken.
- **Debug view in first person:** it projected with the camera as it is at frame present,
  which the engine has by then set up for the first-person model's field of view. The camera
  is now taken at the frame's first BeginScene.
- **Dancers:** the Live list shows each region's offset and its target's acceleration, so an
  animation that drives (or fails to drive) a region can be seen in play.

## 2026-11-28 — M5 config file

- **`<plugin folder>\fnv_physics.json`**, JSON through reflect-cpp (`src/config.*`, native round
  trip in tests/config_test.cpp). The file mirrors the live structs: field names in snake_case
  (`CamelCaseToSnakeCase`), vectors as `[x, y, z]`, the sex filter as a word, and missing
  fields keep their defaults (`DefaultIfMissing`), so older files still load. It holds the
  simulation settings, the menu's scale and opening mode, and a list of profiles (the one for
  the installed skeleton is used today). This differs from the draft in DESIGN.md §8 in shape
  only (the draft predates the region/group structs).
- **Saving is explicit:** Save, Revert and Defaults (with a confirmation) in the menu header,
  with an "unsaved changes" marker (checked four times a second at 60 fps, as it serializes
  everything). The owner did not know whether anything auto-saved; now the header says so.
  No file means the built-in defaults; a broken file is logged, shown in red and left alone.
- **Nothing is shipped:** with no file the built-in defaults (the owner's tuning) apply; the
  first Save creates it in the game's plugin folder, and modlink keeps the game-written copy
  in its overwrite tree.
- **Self-test runs read and write the config in their capture folder**, never the owner's;
  `config` checks save, the unsaved marker and revert in game.
- The built-in profile moved to `src/profile_defaults.cpp` (platform independent) for the test.

## 2026-11-28 — M5 editor and inflate

- **Physics tab editor:** add, rename, duplicate and delete groups and ellipsoids; a bone picker
  with a filter, listing the reference actor's skeleton (the player, else the nearest simulated
  actor); "Simulate" and "Parent bone's axes" switches; an Inflate slider (−1 to 1). Deleting
  asks once more. List changes are applied after the widgets are drawn, and every lookup from
  live state to its definition is bounds-checked (`world::FindDef`), so an edit can never leave
  an index dangling until the next update rebinds.
- **Inflate / deflate in the shader:** a fifth register per ellipsoid (centre in mesh space,
  amount), `add`, `mul`, `mad`: 13 slots per ellipsoid, caps now 4 to 8 (still above the four
  default regions per mesh). Zero constants stay an exact identity (native interpreter test).
  The records keep an ellipsoid when it moves or inflates; the sort key is the larger of its
  displacement and the inflate's peak (0.385 · amount · radius).
- **Shape only:** "Simulate" off resets the particle and skips the step; the debug view draws
  such ellipsoids in blue, the selected one bright, the others dim.
- **Copy to other side:** the counterpart bone by name (`.L/.R`, ` L / R `, `Left/Right`,
  `_L/_R`). Along the parent's axes, the centre and rotation are mirrored across the axis on
  which the two bones' translations differ in sign in the actual skeleton (Biped's Z when no
  actor shows both), i.e. the rotation becomes S·R·S; along a bone's own axes the values are
  copied. An existing region on the other bone is overwritten, keeping its name. The naming
  and mirroring are platform independent and tested natively.
- Not done: "seed from bone" (an ellipsoid's centre is already relative to its bone; a new one
  starts there), "follow" chains, dragging in 3D, per-NPC overrides.

## 2026-11-28 — Inflate stays radial, with wider limits

- Owner: inflate looked small and depended on where the centre sits. Pushing along normals was
  considered (cracks at hard edges and armor seams) and a fixed-distance push from the centre
  (still needs the centre inside the body, which is not always possible); the owner kept the
  current form and asked for more range: inflate ±5 (was ±1), radii up to 80 (was 40).
- Open, explained to the owner: a loop form of the patch with a per-draw ellipsoid count and
  CPU culling per mesh, and moving the constant window from c201 to c128.

## 2026-11-28 — Loop patch, c128 window, per-mesh culling

- **Owner's questions:** what "slots" are, how constants compare to GL uniforms, packing,
  `vs_3_0`, a compute pre-pass. Answers: slots are the vs_2_0 program-length limit (256) that
  the game's skinning already mostly fills; constant registers are D3D9's uniforms and cheap to
  set; packing (quaternions) would trade scarce slots for registers; `vs_3_0` needs `ps_3_0`
  pixel shaders (every skinned material converted, fog rewritten); D3D9 has no compute or
  stream-out, and a DXVK/Vulkan pass would need per-actor vertex buffer copies (the D3D11
  layer was scrapped for that kind of cost). Owner: try the loop, be careful with registers,
  check c128 for sure, no packing.
- **Loop form:** the ellipsoid code once inside `loop aL, i0`; the count is set per draw with
  SetVertexShaderConstantI (hooked too, to notice anyone else writing i0). 19 slots in all
  instead of 13 per ellipsoid; 25 ellipsoids per draw instead of 4 to 8. Patched shaders that
  draw something without ellipsoids run no iteration (the unrolled form ran every block on
  every vertex).
- **c128 checked:** none of the game's vertex shaders reads c128+ or uses integer constants
  (the patcher refuses one that does), and over a run (main menu, load, first and third
  person, the Strip) the highest register anything else wrote was c97. The deform self-test
  fails if anything else writes c128+ or i0.
- **Per-mesh culling** by the skin bones' vertex bounds (bone-space spheres in the skin data,
  carried into mesh space at scan time). On the Strip: 41 meshes get ellipsoids instead of 64,
  135 ellipsoids per frame instead of 196, 35 float uploads and 44 count uploads per frame.
- Rejected: `vs_3_0` (pixel shaders and fog), compute/stream-out (not in D3D9), packing.

## 2026-11-28 — What is left, owner's priorities

- **Normal correction: needed**, because inflate visibly changes shapes while the lighting still
  uses the original normals. Next after closing M5.
- **Dropped or back burner:** per-NPC overrides (not needed for now), collisions (not needed),
  "follow" chains (no use case seen).
- The weapon tip is already editable ("Tip (model units)") and saved in the config.
- Closing M5: refresh an actor's meshes when its equipment changes (cheap per-frame check
  instead of the 30-frame rescan), mesh detail in the Actors tab, DESIGN.md status.
- **Equipment refresh:** each frame a hash of the root's children and grandchildren pointers;
  a change rescans that actor's meshes at once, and a full rescan still runs every 120 frames
  for anything attached deeper (DESIGN.md §6's "cheap per-frame checks plus a slow rescan").
  Measured stable on the Strip (no rescans while nothing changes). xNVSE's equip events were
  not needed: the model is attached frames after the event anyway.
- **Actors tab:** a Deformation table for a simulated actor: per mesh, the ellipsoids active
  this frame and the skin bone each region resolves to.
- Measured for normal correction (deform self-test): of 129 skinned shaders 93 read NORMAL0,
  75 also TANGENT0 and BINORMAL0 (the rest are shadow/depth variants); 44 leave only 3
  temporaries free; the fewest free instruction slots is 65.

## 2026-11-28 — Normal correction

- **Exact for one ellipsoid, sequential for overlaps:** the normal takes the inverse transpose
  of the field's Jacobian by Sherman-Morrison (`n −= ∇w (x·n)/(1 + a w + x·∇w)`); the
  first-order form `n − Jᵀ-part` was rejected: for inflate its error is large (x·∇w is about
  −a). Overlapping ellipsoids are applied one after the other to the running normal (measured
  slightly better than summing against the original). Carrying the full 3×3 Jacobian through
  the loop would be exact for overlaps too but costs about 78 slots (the tightest shader has
  65 free) and 3 more registers; rejected for a 0.5° mean error.
- **The tangent is carried by J** (Gram-Schmidt alone was 20° off where the field shears in
  the surface's plane); the binormal is re-orthogonalized to the normal and the tangent.
- **A second loop on i1 = (count > 0)** normalizes, so a draw without ellipsoids runs none of
  our code and stays bit-identical (native test).
- **Registers:** scratch in the game's own temporaries (empty while our prologue runs); the
  copies of the inputs in game temporaries first written after the input's last read (the
  shaders are straight-line), else in new ones. Without that, 32 normal-mapped shaders had
  only the normal corrected; with it every lit deformed draw gets the full frame (87 of them
  on the Strip; the 52 others are shadow and depth passes, position only).
- **Inflate folds:** the radial map `r(1 + a w(r))` is not monotonic for `a` above about 1 at
  falloff 1.5 (0.5 at falloff 1): part of the surface turns inside out. This is a likely cause
  of the "weird" look the owner saw, and the new ±5 range makes it more likely. Open point.
- Each instruction reads at most one input register too (vs_2_0's input read port).

## 2026-11-28 — Inflate folds: left as is

- The owner keeps inflate as it is, ±5, no clamp and no warning: folding is visible while
  tuning and is the user's call. Performance in play: "surprisingly minimal" impact.

## 2026-11-29 — Owner play test

- The owner played with the finished mod: it works well, with no issues, no crashes and no
  odd physics. This closes the owner's part of the M2, M3 and M5 acceptance (input modes,
  feel, tuning). Windows (open point 1) is still unchecked.

## 2026-11-29 — M6 plan: polish and release

- The owner chose all five follow-ups: census housekeeping, hotkey rebind, creature profiles,
  a new UI and release packaging (DESIGN.md §9 M6, in that order).
- **Fonts as release files, not submodules:** Inter 4.1 (OFL 1.1) and the Lucide 1.83.0 icon
  font (ISC, with Feather's MIT for part of the icons). Neither project's repository holds the
  built TTFs (Inter builds through Python fontmake, Lucide through Node), so the release files
  live in `external/fonts/` with their licences and the archives' SHA-256. Static Inter
  weights, because ImGui's stb_truetype draws only a variable font's default instance.
  Rejected: drawing our own icons (owner: use an existing icon set), loading fonts from files
  next to the DLL (the DLL and its config are the whole runtime).
- **Hotkey:** keyboard only, one key with an optional modifier (owner).
- **No creature profiles ship** (owner: none come to mind); the menu makes them.
- **Release:** Nexus Mods and GitHub, author "Konrád with Claude"; the owner creates the
  remote. The archive holds the DLL only: the defaults live in code and the owner's own
  config is a file on top, so an update never overwrites a user's tuning.

## 2026-11-29 — Hotkey

- **Virtual keys, polled:** the toggle still polls `GetAsyncKeyState` (the only input that
  reaches us in this setup, M2), now for the configured key and its modifier (generic
  `VK_CONTROL`/`VK_SHIFT`/`VK_MENU`, either side). The names and the allowed set live in a
  platform-independent `src/hotkey.*` with native tests.
- **Bindable keys:** letters, digits, F1–F12, navigation keys, numpad, Pause, Scroll Lock,
  Backspace, Enter, Space. Punctuation is left out (its key depends on the layout); Esc, Tab
  and `~` are refused (the game's menus and console). Rejected: modifiers as the key itself,
  more than one modifier (owner: one optional modifier).
- **Rebinding** turns the keyboard filter on while it waits, so the key pressed does nothing
  in the game, and suppresses the toggle until the new key is released (otherwise binding
  the key would close the menu at once). An unknown key in the file falls back to Home and
  logs once.
- **Self-test:** `hotkey`, `presskey` (an injected key state for one poll, so the toggle's
  modifier logic runs as in play) and `expectopen`. Real key presses are the owner's to try.

## 2026-11-29 — Creature profiles

- **One profile per skeleton, looked up per actor:** an actor keeps the index of the profile
  for its base form's skeleton path (normalized: lower case, backslashes, empty = the default
  human skeleton). No profile, no tracking: creatures stay vanilla until a profile exists.
  The lookup is a string compare per candidate per frame (at most 16 actors, a few profiles).
- **Made from what is nearby:** the menu offers "New profile for..." with the skeletons of
  this frame's candidates that have no profile (name, closest actor, distance), instead of a
  file picker or a typed path. A new profile is empty and has weapon sway off; the human
  profile cannot be deleted. Nothing ships for creatures (owner).
- **Config:** every profile is saved (before, only the human one was written back, so other
  profiles in the file were lost on save). Profiles have a `name`; files from before get it
  from the skeleton's folder. A file without a human profile gets the built-in one first.
- **Self-test** (`tests/selftest/profiles.txt`): with `reach 16384`, no creature is tracked;
  after `newprofile Bip01 Spine` four Mister Gutsies are, with their region bound, and the
  eight humans keep their 28 regions.
- **The physics check scaled the wrong way:** the limit holds in world units, the logged
  offset is in the bone's frame divided by its scale, so smaller actors (Mini Boomers) seemed
  out of their limit. The check now scales the offset back. Test-only.
- **Foreign constant writes are not a conflict by themselves:** the new save is outdoors
  (Nellis), where an unpatched instanced vs_3_0 shader gets c20 up to c173 written by
  `NiD3DShaderConstantMap::ConfigureShaderConstantMap` (0x00E826D0) before each of its draws.
  Harmless (DESIGN.md §5); the self-test now fails only on writes into c128+ while a patched
  shader is bound (none). Found with a temporary log of the writer, the bound shader and its
  parsed header; removed after.
- **identity.txt's last step needs a visible actor:** in this save the third-person camera
  shows no actor, so the deformed shot cannot differ from the rigid one. The identity checks
  themselves (patched with zeros = originals) still pass.

## 2026-11-29 — New UI

- **Fonts from resources:** Inter Regular, Inter SemiBold and Lucide are `RCDATA` in the DLL
  (about 3 MB) and handed to ImGui with `FontDataOwnedByAtlas = false`, so the atlas reads the
  mapped resource and nothing is copied. Lucide is merged into both Inter fonts over its
  private-use range. A missing resource (or `FNV_PHYSICS_DEBUG=nofonts`, for the self-test)
  falls back to the system fonts of M2 with no icons: icon buttons then show their text.
- **Inter's private-use glyphs are excluded:** Inter 4.1 has 745 glyphs of its own in
  U+E000–U+F6C3, over Lucide's range, and the first font of a merge wins, so the first
  screenshots showed letters and digits for half the icons. Inter's source now excludes
  Lucide's range (`GlyphExcludeRanges`, ImGui 1.92+). Found by reading both fonts' `cmap`.
- **Slider grabs are the dim accent:** ImGui draws the value over the grab, and light text on
  the bright accent was unreadable.
- **Widgets of our own over plain ImGui** (`src/ui_widgets.*`): label-left rows, an animated
  switch, a segmented control with a sliding pill, icon buttons with tooltips, a two-step
  delete ("Really?", disarms after 3 s), sidebar entries, cards. Animations keep their state in
  ImGui's per-window storage. Rejected: RmlUi for now (DESIGN.md §7: the fallback if ImGui is
  ever not enough).
- **Pages instead of tabs:** a sidebar (Body, Weapons, Actors, Debug, Settings) with a short
  fade and slide on a page change; the header holds the input mode, Save / Revert and the save
  state. The Body page is a tree and an inspector; the first ellipsoid is selected when nothing
  is, so the inspector is never empty, and the debug view dims the others only while the Body
  page shows (elsewhere every ellipsoid is drawn alike).
- **Simple mapping:** Size is the largest radius and scales all three; Amount is strength as a
  percentage; Bounce is linear between critical damping (0) and a ratio of 0.05 (100%), with an
  overdamped ratio reading 0; Movement limit scales the limit box like Size. Weapons get
  firmness and bounce in Simple; the tip and the rest in Advanced. The mode is kept per
  (profile, group, ellipsoid) in the menu only; duplicates and mirrors inherit it.
- **Presets** set frequency and damping only: Firm 5.0 Hz / 0.45, Natural 3.5 / 0.2 (the
  built-in breast tuning), Soft 2.5 / 0.25, Jiggly 2.0 / 0.1. The one matching the current
  values is highlighted. Starting values: the owner tunes them.
- **Freeze is a switch** over the time scale (0 while on, the old value back when off); the
  time scale is a saved setting, so saving while frozen saves 0.
- **Self-test verbs** `page <name>` (no fade, so the shot shows the page) and
  `editmode simple|advanced`; `tests/selftest/ui.txt` shoots every page and both editor modes.

## 2026-11-29 — Menu keys after the keyboard leaves the menu

- **Owner:** with Ctrl+Home as the hotkey, the menu's input broke. Cause: closing the menu
  turns the keyboard filter off at once, so ImGui never heard Ctrl's release and kept it held;
  on the next open every click was a Ctrl+click (a slider turns into a text field). A plain
  Home left only Home held, which does nothing visible. The same happens when Walk mode or a
  game menu takes the keyboard.
- **Fix:** whenever the keyboard starts or stops reaching the menu, ImGui's keys are cleared
  (`ClearInputKeys`); keys held when it comes back count as up (the filter primes its state).
  Keys are now submitted to ImGui directly, with the modifiers from the filter's own key state:
  the Win32 backend's message handler read them from `GetKeyState`, which does not follow the
  keyboard here.
- **Self-test:** `filterkey` hands the menu a key change as the filter would and `expectmods`
  checks the menu's modifiers; `menu.txt` holds Ctrl, closes and reopens (and goes through
  Walk) and expects none. With the clearing disabled it fails at that check.
- **Look (owner):** icon buttons have a frame like the other buttons (only the window's close
  button stays flat), and the sidebar's "<key> closes" sits on the entries' icon and text
  columns.

## 2026-11-29 — Release packaging (M6 step 5)

- **Version 1.0.0** (owner). xNVSE gets `major * 10000 + minor * 100 + patch`, so 10000.
- **The archive carries the licences** (owner): the DLL holds MIT code (ImGui, reflect-cpp,
  yyjson, enchantum) and ISC icons (Lucide), whose notices must go with every copy, and GPLv3
  asks for its text with the binary. So besides `Data/NVSE/Plugins/fnv_physics.dll` the
  archive has `Data/NVSE/Plugins/fnv_physics/` with the README, `LICENSE.txt`,
  `THIRD-PARTY.md` and the changelog (xNVSE loads only DLLs from the folder's top level).
  Still no PDB and no JSON. Rejected: DLL only (falls short of the licences), notices as DLL
  resources shown in the menu (larger change, GPL's "accompany" less clear).
- **THIRD-PARTY.md is made from the licence files themselves** (verbatim). reflect-cpp also
  compiles in enchantum (MIT; its copyright line is from upstream, the bundled copy has no
  licence file) and CTRE (Apache-2.0 with LLVM exceptions, which waive the notice conditions
  for object code; listed anyway).
- **No local paths in the DLL:** it named its PDB with the full build path; `/PDBALTPATH:%_PDB%`
  keeps only the file name, and `tools/dist.sh` refuses a DLL that contains the repository's
  path. The archive is reproducible (fixed timestamps and order, the last commit's time).
- **`make dist`** checks that `CHANGELOG.md` has the version the plugin reports, and writes
  `dist/fnv_physics-<version>.zip` with its SHA-256.
- **Install test:** `modlink add` took the archive as a plain "Data folder" mod (recipe
  `fnv-physics`, map `Data -> game/Data`, nothing written by hand). With the `extra` line for
  `stage/` commented out, `tools/selftest.sh --release fnv-physics` checks that the game's DLL
  is a link into that recipe's staged tree before it runs a script.
- **Performance in the README** is what was measured: about 50 µs of simulation per frame for 5
  actors and 16 ellipsoids (Ryzen 5 5600X, Proton, two samples). The GPU cost has no uncapped
  baseline yet and is marked TODO.
- **Published** (owner's request) at https://github.com/KissKonradUni/fnv-physics, public,
  default branch `master`. Release `v1.0.0` (tag on `c00d31e`, the commit the archive was built
  from) carries `fnv_physics-1.0.0.zip`, SHA-256
  `3859ca93436e4cc9baea0960b962d8694025151d3e81713e6b2a14c241066c8d`. Pushed over HTTPS with
  `gh` as the credential helper for the command only: the SSH key was refused.

## 2026-12-05 — Menu pointer (1.0.1)

Two players on Windows saw no cursor in the menu (Nexus comments), with
`io.MouseDrawCursor` on. The owner, on Proton, saw the pointer stick to the top of the screen
after Alt+Tab.

- **The overlay draws its own pointer** on ImGui's foreground draw list; ImGui's software
  cursor stays off. Why ImGui's did not show on Windows is not known; ours does not depend on
  it. The arrow is three filled shapes (shadow, dark arrow, light arrow inset by the rim width).
  Rejected: an anti-aliased fill with a polyline outline (broke up at the tip and looked
  muddy, owner), pixel art (does not fit the menu, owner).
- **The pointer's position is ours.** Reading the system cursor each frame failed after
  Alt+Tab under Wine on Wayland: `GetCursorPos` stopped changing while DirectInput still
  reported movement. The input filter now passes the mouse movement it holds back to the
  overlay. Each frame, per axis, the pointer takes the system cursor's move when there is one
  (the system's speed and acceleration, the compositor's under Wine), else the DirectInput
  counts times a pixels-per-count ratio learned from frames where both moved. Before enough
  is learned, the ratio is Windows' pointer speed setting (`SPI_GETMOUSESPEED`, without the
  "Enhance pointer precision" curve). The pointer starts in the middle when it appears (menu
  opened, game in front again, a game menu closed) and is clamped to the screen. Rejected:
  moving the system cursor to the middle with `SetCursorPos` (did not help after Alt+Tab),
  DirectInput counts at a fixed speed (did not match the system's, owner), only
  `SPI_GETMOUSESPEED` (under Wine it reports Wine's default, not the desktop's). Untested: a
  game that warps the system cursor every frame on Windows would feed this nonsense moves.
- **Icon buttons use square frame padding.** The theme's horizontal padding left a label area
  narrower than the one-em glyph, and ImGui left-aligns a label that does not fit, so every
  icon sat about 5 px right of centre. The close button is also centred on the title's line.
- **Published** release `v1.0.1` (tag on `aff4cd7`, the commit the archive was built from)
  with `fnv_physics-1.0.1.zip`, SHA-256
  `469b836c0771e644c76664e1ea511524c1b27a107509d350e4d872ec8a57532e`. The known-issue line was
  corrected after the archive was built (the archive's CHANGELOG has the first wording).
