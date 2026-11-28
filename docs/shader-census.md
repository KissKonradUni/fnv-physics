# Shader and draw census (M1)

Measured 2026-11-28 with `tests/selftest/census.txt`: main menu, then the owner's quicksave
(Kora in third person near Veronica, a brahmin, four mole rats, a caravan guard), 1920x1080,
draws traced over 120 frames. Raw output: `shaders.tsv`, `draws.tsv`, `actors.txt` of the run.

## Vertex shaders

- **467 vertex shaders**, all created before the main menu; a save load creates none.
- **129 skinned** (declare BLENDINDICES or BLENDWEIGHT), **all `vs_2_0`**, none with flow
  control. 13 of them were drawn in the measured scene.
- **Temporaries:** every skinned shader leaves at least the 3 the patch needs (of 12).
- **Constants:** the highest register read directly by a skinned shader is `c110`; bone
  palettes are read relatively from bases c14, c18, c43, c44, c52 or c64 (at most 18 bones,
  3 registers each, so up to about c118). Non-skinned shaders read at most `c45`.
  The M1 plan was c200 and up; the loop patch (M4) uses **c128 and up** (DESIGN.md §5).
- **Instruction slots, M1** (vs_2_0: 256): before the loop form, each ellipsoid cost 12
  slots and each shader got its own cap. Superseded by the loop below.

## The loop patch (re-measured 2026-11-29)

The census now runs the patcher on every stream the game creates and reports its outcome
(`shaders.tsv`: `patch`, `frame`, `new_temps`, `slots_after`, `slots_left`, `device`). Same
save and script as above.

- **All 129 skinned shaders are patched, and the device took all 129.** Up to 25 ellipsoids
  per draw in every one (c129 to c253, loop count in i0).
- **Frame corrected:** 72 the full tangent frame, 3 orthogonal tangents, 18 the normal,
  36 position only (no normal input, as in shadow and depth passes, or no room for more).
- **Slots left after the patch:** fewest 2, median 98, most 209 (of 256). The patch's slot
  cost does not grow with the ellipsoid count, so this is the whole budget.
- **Temporaries added** beyond the game's own: none for 20 shaders, 1 for 60, 2 for 16,
  3 for 24, 4 for 5, 5 for 4; all within vs_2_0's 12.

## Draws (120 frames)

| | draws |
| --- | --- |
| all | 185 536 |
| with a skinned vertex shader | 20 520 |
| ... current render pass has a skinned geometry | 16 440 (all owned by a reference) |
| ... geometry without a skin instance | 4 080 (unnamed `NiTriShape`/`NiTriStrips`: world geometry) |
| ... no render pass or no geometry | 0 |

The per-draw lookup through the current render pass (`0x011F91E0` → geometry) identifies
every actor skinned draw. The unskinned ones get no record and zero constants, for which the
patch is an exact identity.

## Actors and bones (installed skeleton: Robert's NVCS-based)

- Humans have every bone the design uses: `Bip01 Spine2` (parent `PlayerSpineTracking`)
  with `breast.L/R`, `Bip01 Pelvis` with `Bip01 L/R Buttock`, pauldrons, `Weapon`.
  Rest positions are the same on every human (e.g. `breast.L` at (3.3, 5.6, 4.4) from Spine2).
- **The player's body is not weighted to the breast bones** (`UpperBody`, 19 skin bones:
  Pelvis, Spine, Spine1, Spine2, limbs): ellipsoids are needed even with Robert's body.
  Torso meshes all list Spine2 and Pelvis, the anchors the ellipsoids resolve to.
- **Holstered weapon:** the game reparents the `Weapon` bone: under `Bip01 Spine2` while
  holstered (Kora's shotgun), under `Bip01 R ForeTwist` when drawn (Veronica's power fist).
  Its child is the weapon model's own root (`BSFadeNode` or `NiNode`), which the sway rotates.
- **Skeleton path:** a creature base form holds its skeleton (`Creatures\Brahmin\Skeleton.nif`);
  NPC base forms hold an empty path here, so humans use the default skeleton. Profiles match
  NPCs as `characters\_male\skeleton.nif` when the path is empty.
