# Design

Status (2026-11-29): M0 to M5 implemented, plus normal correction, and accepted by the owner
in play. M6 (polish and release) is done up to the release archive, 1.0.0; publishing on
GitHub and Nexus Mods is the owner's. Decisions and the reasons for every change since
the draft are in `docs/decisions.md`; open points are at the end.

## 1. What the mod does

- **Soft-body regions** (breasts and buttocks first) are described by **oriented ellipsoids**
  attached to skeleton bones. Each ellipsoid has a simulated particle; its lag behind the
  bone it is attached to becomes a displacement. On the GPU, every skinned vertex inside
  the ellipsoid moves by that displacement, scaled by a smooth falloff. The body, armor,
  clothing and their shadows all deform the same way, so no body or armor mod with extra
  weights is needed, and body and armor deform alike instead of clipping through each other.
- **Holstered weapons** the game already shows on the actor (rifle on the back, pistol in
  the holster) sway as a damped pendulum while holstered. Drawn weapons are left alone.
- **In-game menu** (Home): edit everything live, inspect actors and meshes, see the
  ellipsoids in the world, choose how the menu takes input from the game.
- **Profiles per skeleton:** groups are matched by the skeleton an actor uses, with an
  optional sex filter per group. The built-in profile is made for the installed skeleton
  (Robert's NVCS-based `characters\_male\skeleton.nif`); profiles for other skeletons
  (creatures) are made in the menu from a selected actor. None ship by default.

## 2. Dependencies

| Dependency | Kind | What we use |
| --- | --- | --- |
| xNVSE | required | plugin loading; messaging (`MainGameLoop`, `OnFramePresent`, load/exit); console interface (self-test); `NVSETogglePlayerControlsInterface` (input capture, not savebaked, per mod name); event manager native handlers (load, equip, unequip) to invalidate caches |
| NVCS-compatible skeleton (installed: Robert's) | required data | the bones ellipsoids attach to (`Bip01 Spine2`, `Bip01 Pelvis`, `breast.L/R`, `Bip01 L/R Buttock`, `Weapon`, ...). Missing bones are shown in the menu, and the group is inactive for that actor |
| Dear ImGui | library, pinned submodule (MIT) | the menu: core + our input glue + the stock DX9 backend |
| reflect-cpp (with its bundled yyjson) | library, pinned submodule (MIT) | config as JSON, (de)serialised from plain structs; the same structs drive the editor widgets |
| Inter 4.1 (Regular, SemiBold) | font, release files in `external/fonts/` (SIL OFL 1.1) | the menu's text, built into the DLL as resources |
| Lucide 1.83.0 icon font | font, release file in `external/fonts/` (ISC; icons from Feather MIT) | the menu's icons, merged into the text font, built into the DLL |
| the owner's renderer project | own code, GPLv3 | its DirectInput filter (`plugin/renderer/input_filter.*`), which the owner found to work well, may be reused with its origin noted |
| JIP LN NVSE | not required for now | nothing it offers is callable cheaply from C++ for the per-frame work. Its headers are a layout reference, re-verified against the decomp. Revisit if a script-facing feature (e.g. per-NPC overrides from scripts) wants its functions |
| Fallout Shader Loader (LGPL-2.1) | optional neighbour, not copied | it takes over the engine's `BSShader::CreateVertexShader` (`0xBE0FE0`, a jump at its entry): loose file or package bytecode, then a plain `device->CreateVertexShader`. We patch at that device call, downstream of it, so loose replacements are patched too. We must never hook `0xBE0FE0` ourselves. Its NVSE message `SL_ShaderRefresh` (sent when shaders are reloaded) tells us to drop our table of patched shaders. It loads packages on demand, so shaders are also created after startup |
| NVTF, Stewie's Tweaks, others | compatibility audit | NVTF touches D3DX imports and, with `bUseFlipModel` (off here), the D3D9 creation calls. Every hook of ours is audited against the load order before it is added (game-map.md) |

Not used: body mods (the sphere approach replaces their weights), kNVSE, MCM.

## 3. Frame timeline (main thread)

1. **`MainGameLoop` (xNVSE), before the game's update.** Gather actors, step the simulation
   with the previous frame's bone world transforms, compute per-mesh displacement
   constants, write holstered-weapon node rotations. The engine's own update then carries
   node changes into this frame's pose. The simulation lags by one frame, but bones and body
   never separate. Bone positions are read, not written, except for weapon sway.
2. **Game update and scene render.** For each draw with a patched shader (§5), the
   `DrawIndexedPrimitive` hook looks up the geometry being drawn and uploads its
   ellipsoid constants (or zeros).
3. **`OnFramePresent` (xNVSE), before Present.** Draw the overlay (ImGui, state block saved
   and restored), take self-test screenshots.

Time comes from the game's timer (`TimeGlobal` seconds passed): nothing moves while paused,
VATS slow motion slows the physics, and menus freeze it.

## 4. Simulation

**Particles: Verlet with a fixed step.** Default 120 Hz, accumulator over the game's frame
time, at most 8 substeps per frame, positions interpolated between the last two steps for
display. Per ellipsoid:

```
target  = anchorWorld ⊗ restCentre                      (where the region sits when rigid)
accel   = stiffness · (target − x) + gravity · down
x'      = x + (x − xPrev) · (1 − damping) + accel · dt²
x'      = target + clampToLimitEllipsoid(anchorRot⁻¹ · (x' − target)) in anchor axes
offset  = axisScale ⊙ (anchorRot⁻¹ · (x' − target)) / anchorScale   (anchor-local)
```

- **No "one bone per breast" look:** a region can have several ellipsoids (e.g. a broad,
  stiff base and a smaller, softer tip). An ellipsoid may **follow** another one: its target
  includes the followed ellipsoid's offset, which gives a short chain with a gradient. Its
  uploaded displacement is incremental (relative to the followed one), so overlapping
  falloffs add up to the right total instead of counting the base twice.
- **Stability:** a particle resets to its target on load, cell change, 3D reload, or when
  its target jumps further than a reset distance in one frame (teleport, ragdoll snap).
- **Weapon sway:** one particle at the weapon's tip (pivot + length along the weapon). The
  rotation from rest to simulated tip direction, limited to a maximum angle, is applied to
  the local rotation of the weapon model node under the `Weapon` bone. Active only while
  the weapon is holstered (base process `IsWeaponOut` is false); it eases back to rest when
  drawn. The weapon model node's transform is not driven by animation, so a value written
  before the update survives it. If M1 shows otherwise, this moves to a post-animation point.
- **Data layout:** particles in structure-of-arrays form so the step can use SSE2 (always
  present on hardware running FNV under DXVK) and later AVX with runtime dispatch. Scalar
  first.

## 5. GPU deformation

### Shader patching (at `CreateVertexShader`)

A vertex shader is patched when it declares `BLENDINDICES` or `BLENDWEIGHT` inputs
(skinned), is `vs_2_0` or later, has enough free temporaries, does not touch our constant
range, and stays within the instruction-slot limit after patching. Otherwise it is created
unchanged and counted.

The patch copies the bind-pose position `v_pos` into a free temporary right after the
declarations, displaces the copy in a static loop, and redirects every later read of `v_pos`
to it. The rest of the shader (skinning, projection, fog, the shadow-map variants) runs
unchanged, so everything downstream is consistent. Per ellipsoid, in mesh (bind) space, with
every weight taken at the undisplaced `v_pos` so overlapping ellipsoids add up independently of
their order:

```
u      = M · (v_pos, 1)              3 × dp4: unit-ellipsoid coordinates (3×4 affine, 3 registers)
t      = max(1 − u·u, 0)             1 at the origin, 0 on the surface and outside
w      = t ^ D.w                     falloff exponent (> 0): 1 is soft, higher is tighter
p.xyz += D.xyz · w                   D.xyz = strength · displacement in mesh space (1 register)
p.xyz += (v_pos − C.xyz) · C.w · w   C.xyz = centre in mesh space, C.w = inflate (1 register)
```

The body is 11 instructions (13 slots) inside `loop aL, i0` (19 slots in all, whatever the
count): `i0 = (count, 0, 5)` is set per draw and ellipsoid k is read as `c[aL + 129..133]`.
`c128 = (0, 1, 0, 0)` is the patch's own `def`. That gives **25 ellipsoids per draw**
(c129 to c253). A draw with none runs no iteration. Each instruction reads at most one
constant register (the conservative `vs_2_0` rule), and no `_sat` modifier is used. With a
count of 0, or zero constants, the result is exactly `v_pos` (native interpreter tests). The
window is safe: no skinned shader reads c128+ or integer constants (a shader that does is not
patched). Outdoors, one unpatched game shader (vs_3_0, unskinned, reading `c[20 + a0]`:
instanced geometry) gets up to c173 written by `NiD3DShaderConstantMap::ConfigureShaderConstantMap`
before each of its draws (measured 2026-11-29; the Strip had none). That is harmless: it reads
only what it was just given, and a write into c128+ marks our uploaded ellipsoids unknown, so
our next patched draw uploads again. A hook on the constant setters counts the real conflict,
a write into c128+ while a patched shader is bound; the self-test fails on it. Every one of the 129 skinned shaders is patched. Each patched
shader's original is kept and can be bound instead (menu: "Original shaders").

**Per-mesh culling:** only vertices inside an ellipsoid (at their bind position) move, so a
mesh gets only the ellipsoids that overlap one of its skin bones' vertex bounds (from the skin
data); the rest of the frame's skinned draws run zero iterations.

**Normals, tangents and binormals are corrected** for the same field, so lighting follows the
new shape (owner: inflate looked wrong without it). Per ellipsoid, with `x = D + a (v − C)` and
`∇w = −2 f (w / t) Mᵀu`, the normal takes the inverse transpose of the field's Jacobian, exact
for one ellipsoid by Sherman-Morrison: `n −= ∇w (x·n) / (1 + a w + x·∇w)`, applied ellipsoid
after ellipsoid to the running normal (overlaps: about 0.5° mean, 95% within 3.5°, measured
against a finite-difference reference). The tangent is carried by the Jacobian
(`t += t a w + x (∇w·t)`); after the loop, the normal is normalized and the tangent and
binormal are re-orthogonalized to it, in a second loop on `i1 = (count > 0)` so a draw without
ellipsoids still runs none of our code. A shader gets the most of this its inputs, registers
and slots allow (position only, normal, orthogonalized tangents, carried tangent frame).
Copies of the inputs go into the game's own temporaries when their straight-line lifetimes
allow (first written after the input's last read), scratch into the game's temporaries
(empty while our code runs). Measured: every lit deformed draw gets the full tangent frame.

**Inflate folds the surface beyond a limit:** radially `r → r (1 + a w(r))` stops increasing
for `a` above about 1 at falloff 1.5 (0.5 at falloff 1), and part of the surface turns inside
out. Left as is by the owner: the range stays ±5.

### Per-draw constants

- **Which geometry is drawn:** the engine publishes the current `BSRenderPass*` (geometry at
  `+0`) before it draws a pass (renderer project measurement: every draw had one). The
  hook maps that geometry to a record built in step 1. No record means zeros.
- **Where an ellipsoid is in a given mesh:** an ellipsoid is attached to a skeleton bone
  `B` (any bone, e.g. `breast.L` or `Bip01 Spine2`). For each skinned geometry of the actor,
  find the nearest ancestor-or-self `A` of `B` that is in the geometry's skin bone list.
  `NiSkinData` gives `A`'s skin-to-bone transform `S_A` (mesh → A space). The skeleton gives
  the rest chain `A → B`. Then `M = unitEllipsoid ∘ restChain⁻¹ ∘ S_A` and
  `D = S_A.rot⁻¹ · (chain rotation · offset) / scale`. A geometry whose skin has none of
  `B`'s ancestors gets no entry for that ellipsoid (feet, head).
- **Real bones of skinned meshes are never moved.** A body weighted to `breast.L` deforms
  only by the ellipsoids, exactly like the armor over it, so the two stay together.
  Holstered-weapon sway writes the weapon model's node, which is not a skin bone.
- **Cost:** constants are uploaded only for patched-shader draws (a few hundred per frame),
  and records are recomputed once per frame per geometry. The GPU cost is about 70 extra
  ALU instructions per vertex on skinned shaders only.

### Device access

Patching needs to see shader creation, and M1 showed that the device does not exist at
plugin load while all 467 vertex shaders are created before the main menu. The game loads
`D3D9.DLL` itself and resolves `Direct3DCreate9(Ex)` through its `GetProcAddress` import, so
we hook that import at plugin load and wrap device creation from there (src/d3d9_hooks.*).

Shader names (for the census and the menu) are not visible at the device. They come from
hashing the bytecode against the game's shader packages, read once on a worker. Not from
hooking the engine's shader creation, which belongs to Shader Loader.

Hooked device methods: `CreateVertexShader`, `SetVertexShader` (tracks whether the bound
shader is patched), `DrawIndexedPrimitive` (and `DrawPrimitive` if the census finds skinned
draws there), `Reset` (overlay resources). Present is not hooked: `OnFramePresent` serves the
overlay.

## 6. Actors and lifetime

- **Candidates:** the player in third person (the third-person body is not drawn in first
  person, shadow included, so it is skipped there) and the process manager's high-process
  actors within a distance (default 4096
  units), closest first, capped (default 16).
- **Matching:** the actor base form's skeleton path selects a profile; NPC base forms hold an
  empty path (M1), which means the default `characters\_male\skeleton.nif`. An actor whose
  skeleton has no profile is not tracked (vanilla). A group is active when its bones exist in
  that skeleton and its sex filter (if any) matches. Each tracked actor keeps the index of its
  profile; region states refer to (profile, group, region).
- **Weapon sway** is part of every profile, but runs only where the skeleton has a `Weapon`
  bone and the actor holsters a weapon; profiles made in the menu start with it off.
- **Safety:** engine objects kept across frames (bones, geometries) hold a reference
  (NiRefObject count), released on the main thread. Actors are only dereferenced when they
  come from this frame's process list. Records are invalidated by xNVSE load/equip events
  and by cheap per-frame checks (root node pointer, child counts), plus a slow periodic
  rescan. A layout or pointer that fails validation drops that actor to vanilla.

## 7. Menu and input

**ImGui, themed (M6).** ImGui with our own fonts, icons and drawing (gradients, animated
transitions through draw lists). If that is ever not enough, the fallback is **RmlUi**
(HTML/CSS-like, MIT) with a D3D9 render interface of our own. Browser engines (Ultralight,
CEF) are rejected: heavy, and they run helper processes.

- **Fonts:** Inter Regular for text, Inter SemiBold for headings, Lucide merged into both for
  icons. The TTFs are `RCDATA` resources of the DLL (the DLL and its config stay the whole
  runtime) and handed to ImGui without copying; ImGui 1.92+ rasterizes only the glyphs drawn,
  so the full icon font costs no atlas space. A resource that fails to load falls back to the
  system fonts used before M6, with text labels in place of icons.
- **Icons** are named constants (codepoints from Lucide's `codepoints.json` for the pinned
  version) in one header; every icon-only button has a tooltip.
- **Layout:**
  - Header: title, input mode (Menu / Walk / Watch as one segmented control), Save / Revert
    with an "unsaved" dot, close.
  - Sidebar pages: **Body** (soft-body profile editor), **Weapons** (holster sway),
    **Actors**, **Debug** (debug view, kick, freeze, live per-actor numbers, timings),
    **Settings** (hotkey, UI scale, default input mode, actor cap, distance, time scale,
    global enable, reset to defaults).
  - Body page: the profile picker on top (the human profile, creature profiles, "New profile
    for..." with the skeletons nearby that have none) and a "Show ellipsoids" switch (the debug
    view); then a tree of groups and ellipsoids on the left and the inspector for the selection
    on the right. The first ellipsoid is selected when nothing is; the debug view highlights the
    selection only while the Body page shows.
  - Inspector, group: name, enabled, who (everyone / women / men), add ellipsoid, duplicate,
    delete. Ellipsoid: name with duplicate, copy to the other side and delete at its end; bone,
    "Moves" (off: shape only), and the Simple / Advanced switch.
  - Weapons page: the edited profile's weapon sway (which weapon types, max angle; Simple:
    firmness and bounce; Advanced: the tip and every dynamics field) and the actors' holstered
    weapons this frame.
  - Deleting asks once more on the same button ("Really?"), which disarms after 3 s.
- **Simple and Advanced** in the inspector, Simple by default, switched per ellipsoid (the
  choice is UI state, not saved). Simple shows:
  - Size (the largest radius; all radii scale together), Amount (strength, as a percentage),
    Inflate;
  - Firmness (frequency), Bounce (damping ratio: bounce 0 is critical damping, 1 is
    damping 0.05; an overdamped value shows as 0), Movement limit (scales the limit box);
  - presets for the dynamics: Firm, Natural, Soft, Jiggly (frequency and damping only;
    starting values Natural = the built-in breast tuning, the rest for the owner to tune).

  Advanced shows every field, as before M6. Both edit the same profile values.

**Input capture modes**, switchable with buttons in the menu header (default remembered):

| Mode | Mouse | Keyboard | Game |
| --- | --- | --- | --- |
| Menu | menu | menu | movement, look, combat, Pip-Boy, POV, VATS disabled |
| Walk | menu | game (walk around to watch the physics) | look and combat disabled |
| Watch | game | game | menu visible, not interactive |

There is no world pause.

- **Blocking game input: the DirectInput filter** from the owner's renderer project. In
  play, window messages never reached that project's window procedure, while mouse look,
  Esc and `~` still reached the game through xNVSE's player controls. The filter creates
  its own DirectInput 8 object from dinput8's real export, then patches the real device
  method table (`GetDeviceState`/`GetDeviceData`, slots 9/10) underneath xNVSE's wrapper.
  While it is active and the game is in the foreground, the game, xNVSE and other mods see
  zeroed keyboard and mouse state, and buffered presses and movement are dropped. Releases
  pass, so nothing sticks; gamepads pass. Key changes and the wheel are handed to ImGui
  (keys as synthesized messages, text through `ToUnicode`).
  - Menu mode filters keyboard and mouse.
  - Walk mode filters the mouse and passes movement keys.
  - Watch mode filters nothing.
- **Cursor:** ImGui's own, positioned from the game window's cursor, because the game hides
  the system one.
- **Hotkey:** one keyboard key with an optional modifier (Ctrl, Shift or Alt), Home by
  default, saved as text (`"Home"`, `"Ctrl+F10"`). Rebinding in Settings waits for the next
  key press; Esc cancels; keys the game's own menus need (Esc, Tab, `~`) and lone modifiers
  are refused. With a modifier, the key alone does nothing; a plain hotkey also works with a
  modifier held. While waiting for the key, the keyboard reaches nobody (filter on).
- **Closing:** the hotkey toggles. The menu closes and the filter turns off on focus loss,
  load, game menus (Pip-Boy, pause menu) and exit.

**Contents:**

- **Profiles:** skeleton → groups → ellipsoids. The editor has:
  - a profile picker, and "New profile for...": an empty profile for a skeleton of the actors
    nearby that has none, weapon sway off;
  - a bone picker filled from the actor's actual skeleton (a new ellipsoid starts at its
    bone's origin; "seed from bone" was dropped, owner 2026-11-29);
  - position, rotation, radii, strength, falloff exponent, stiffness, damping, gravity,
    limit, axis scale and follow.
- **Actors:** the simulated actors with distance, skeleton and matched groups. Per mesh:
  skinned or not, shader patched or not, which anchor bone was used, active ellipsoids.
- **Debug:**
  - ellipsoid wireframes and particles in 3D for every simulated actor;
  - a "kick" impulse (up, sideways, forward) and a freeze switch (time scale 0; off restores
    the value before);
  - timings (simulation µs, patched draws, constant uploads) and shader patch counts.
- **Settings:** hotkey, UI scale, default input mode, actor cap, distance, time scale, global
  enable.
- Save / revert / reset to defaults, with an unsaved-changes marker.

## 8. Config and self-test

**Config:** `Data/NVSE/Plugins/fnv_physics.json`, through reflect-cpp (its bundled yyjson is
small and fast). The file is mostly written by the menu, so JSON having no comments does not
matter much. modlink copies `*.json` instead of linking it, so saving from the menu never
writes into the repository, and the game-written copy is kept in modlink's overwrite tree.
Proposed shape (placeholder numbers until M3/M5 tuning):

```json
{
  "general": { "hotkey": "Home", "input_mode": "walk", "max_actors": 16,
               "max_distance": 4096.0, "step_hz": 120 },
  "profiles": [{
    "skeleton": "characters\\_male\\skeleton.nif",
    "groups": [{
      "name": "Breasts", "kind": "soft_body", "sex": "female",
      "ellipsoids": [{
        "name": "L base", "bone": "breast.L",
        "position": [0, 0, 0], "rotation": [0, 0, 0], "radii": [6, 5, 5],
        "strength": 1.0, "falloff": 1.5,
        "stiffness": 120.0, "damping": 0.15, "gravity": 0.0,
        "limit": [3, 3, 3], "axis_scale": [1, 1, 1], "follow": ""
      }]
    }, {
      "name": "Holstered weapon", "kind": "weapon_sway", "bone": "Weapon",
      "length": 30.0, "max_angle": 12.0, "stiffness": 60.0, "damping": 0.2
    }]
  }]
}
```

- `bone` is any skeleton bone; per mesh it resolves to the nearest ancestor-or-self the mesh
  is skinned to.
- `position` is bone-local, in game units; `rotation` is in degrees.
- `follow` names another ellipsoid of the group.
- `sex` is optional: matching is by skeleton first.
- As built (M5, `src/config.h`), the file is `version`, `simulation`, `menu` and `profiles`.
  M6 adds `menu.hotkey` (text, see §7). The built-in human profile stays in code: a file
  without a profile for that skeleton gets it, and the owner's tuning is a file on top.

Slider ranges sit next to the struct fields, so the schema and the editor cannot drift apart.

**Self-test** (development only, off unless `FNV_PHYSICS_SELFTEST` names a script):

- Script lines: `load <save>`, `waitload`, `wait <ms>`, `con <console line>`, `shot <name>`,
  `menu <mode|off>`, `kick <ellipsoid>`, `dump`, `quit`. The script never saves.
- Default scene: the newest save of the owner's current run (`Saves\FNVPlay\`, the
  profile's `SLocalSavePath`; today `quicksave`), loaded by name.
- Screenshots are read back from the back buffer at `OnFramePresent`; logs and images go to
  `captures/<run>/`.
- `tools/selftest.sh` refuses to run while the game runs. It deploys if needed, starts
  `modlink play --headless` with a timeout, and kills the process tree on hang.

**Save guard** (owner rule: saves must never be harmed). CASM writes rotating `AUTOSAVE n`
files into the same folder, so even a script that never saves can change it.
`tools/selftest.sh` therefore:

1. copies the whole save folder and the game INIs to `captures/save-guard/<time>/`, outside
   the game, before launch, with a hash list;
2. after exit, compares every file;
3. restores any changed or removed file byte for byte from that copy, and moves files that
   did not exist before into the guard folder (never deletes);
4. reports what happened.

A run whose guard step fails stops all further runs until the owner looks.

## 9. Milestones and acceptance

Each milestone ends with a self-test run and a short entry in `docs/decisions.md`.

- **M0 Foundation.** Repo, toolchain, submodules, a plugin that loads and logs, staged tree
  deployed as a modlink `extra`, and a self-test that boots, loads a save, takes a
  screenshot and quits.
  *Accept:* clean log; `modlink undeploy` restores the install exactly.
- **M1 Census, read-only, no visual change.**
  - Device timing and the chosen hook path.
  - Shader census in `docs/shader-census.md`: skinned vertex shaders by version,
    instruction slots, highest temporary/float/integer registers, loop use.
  - Geometry identity at draw for actor meshes.
  - Actor/skeleton/bone report for the installed skeleton.

  *Accept:* the numbers fix the register range, the loop/unroll choice and the per-draw
  ellipsoid cap.
- **M2 Overlay.** Home, input modes, actor inspector, stats.
  *Accept:* the owner tries every mode, alt-tab, load and game menus, and input always
  comes back.
- **M3 Simulation + debug view + weapon sway.** Verlet particles, 3D ellipsoid view, visible
  weapon sway.
  *Accept:*
  - stable at 30–144 fps and in VATS, with no explosion on load, teleport or ragdoll;
  - the owner judges the feel.
- **M4 GPU deformation.** Patcher with native unit tests on synthetic bytecode, per-draw
  constants; body, armor and shadows follow.
  *Accept:*
  - with every ellipsoid off, self-test pictures match a run without the mod;
  - frame time delta measured and recorded.
- **M5 Config and editor.** JSON round trip, full ellipsoid editor (add, remove, duplicate,
  bone picker, copy to the other side), signed inflate/deflate per ellipsoid
  (radial from its centre, static, the simulation adds on top), shape-only ellipsoids, the
  default profile for the installed skeleton (owner's tuning).
- **M6 Polish and release** (owner, 2026-11-29), in this order, a commit after each:
  1. Census housekeeping: the M1 census reports the loop layout (count at c128, a block per
     ellipsoid) instead of the old per-ellipsoid slots. *Accept:* census self-test clean.
  2. Hotkey with optional modifier, rebound in the menu. *Accept:* config round trip test
     with hotkeys; self-test opens the menu with a rebound key; the owner tries it.
  3. Creature profiles: per-actor profile lookup and the "new profile" button.
     *Accept:* unit test of the lookup; self-test with a creature profile in the config
     shows a creature tracked and the human actors unchanged; no creature profile, no
     creature tracked.
  4. New UI (§7). *Accept:* self-test screenshots of every page at 1080p and the owner's
     resolution; the font fallback path tested by withholding the resources; the owner
     judges looks and ease of use.
  5. Release packaging, version 1.0.0: `make dist` builds the archive
     (`Data/NVSE/Plugins/fnv_physics.dll` and `Data/NVSE/Plugins/fnv_physics/` with the
     README, LICENSE and THIRD-PARTY.md, which the licences ask to go with the binary; no
     PDB, no JSON), a user README (requirements, the skeleton it is tuned for, controls,
     uninstall, source link), `THIRD-PARTY.md` with every licence, a changelog.
     Author: "Konrád with Claude". Nexus Mods and GitHub; the owner creates the remote.
     *Accept:* the archive installs through modlink as a plain mod and passes the self-tests.
- **Later:** collisions (arm/thigh capsules; perhaps not needed, owner 2026-11-28), SIMD
  step, longer chains (tails), per-NPC overrides. (Normal correction was done after M5; the
  fancy UI and creature profiles moved into M6.)

## 10. Open points

1. **Windows:** DXVK accepts more than native D3D9 validation. The patcher follows the
   bytecode specification strictly; the owner checks on Windows when convenient.
2. ~~Inflate beyond the fold limit~~: left as is (owner, 2026-11-28): the range stays ±5; a
   fold is the user's call while tuning.
