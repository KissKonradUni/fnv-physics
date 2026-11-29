# FNV Physics

An xNVSE plugin for Fallout: New Vegas that adds soft-body and holstered-weapon physics.
Oriented ellipsoids follow skeleton bones and are simulated as damped springs. Every skinned
mesh near them (bodies, armour, clothing and their shadows) moves with them on the GPU, so no
body or armour mod with extra weights is needed. Holstered weapons sway as the actor moves.
Everything is tuned live in an in-game menu.

Version 1.0.0. Author: Konrád with Claude. Source: https://github.com/KissKonradUni/fnv-physics

## Features

- **Soft bodies:** breasts and buttocks out of the box, as ellipsoids on the skeleton's own
  bones. Body and armour deform alike, so they do not clip through each other.
- **Holstered weapons** the game already shows (rifles on the back, pistols in the holster)
  swing a little. Drawn weapons are left alone, and weapons holstered on an arm or a hand
  never swing.
- **In-game menu** (Home): profiles, groups and ellipsoids with a Simple and an Advanced
  editor, motion presets, a view of the ellipsoids in the world, and a list of the actors and
  meshes the mod works on.
- **Creature profiles:** each skeleton has its own profile. None ship for creatures; the menu
  makes one for any creature nearby.
- **Fail to vanilla:** a shader, bone or mesh the mod does not understand is left unchanged.

## Requirements

- Fallout: New Vegas 1.4.0.525 (the current Steam release).
- [xNVSE](https://github.com/xNVSE/NVSE) (tested with 6.4.9).
- A skeleton with `breast.L`/`breast.R` and `Bip01 L Buttock`/`Bip01 R Buttock` bones for the
  built-in profile. The defaults are tuned for the NVCS-based skeleton of Robert's body
  replacers ([Robert S](https://www.nexusmods.com/newvegas/mods/75788),
  [Robert F](https://www.nexusmods.com/newvegas/mods/81263)). With another skeleton, an
  ellipsoid whose bone is missing does nothing for that actor (the Actors page shows which
  bones were found).

Tested on Linux with Proton and DXVK. Native Windows has not been tested yet.

## Installation

Install the archive with a mod manager, or copy its `Data` folder into the game's `Data`
folder. The archive holds `Data/NVSE/Plugins/fnv_physics.dll` and the
`Data/NVSE/Plugins/fnv_physics/` folder (this README, the licence and the third-party
notices).

**Uninstall:** remove `fnv_physics.dll` and the `fnv_physics` folder from
`Data/NVSE/Plugins/`, and `fnv_physics.json` there if you saved settings (a mod manager may
keep it in its overwrite folder). Nothing is stored in saves.

## Controls

- **Home** opens and closes the menu. Settings > Menu key binds another key, optionally with
  Ctrl, Shift or Alt (Esc, Tab and `~` belong to the game).
- The header switches how the menu takes input:
  - **Menu:** keyboard and mouse go to the menu.
  - **Walk:** the mouse goes to the menu, the keyboard to the game, so you can walk around
    while tuning.
  - **Watch:** the menu stays on screen and takes no input.
- The menu closes when the Pip-Boy or the pause menu opens, and hides during loading screens
  and while the game is in the background.

## The menu

| Page | What it does |
| --- | --- |
| Body | The profile picker, a tree of groups and ellipsoids, and an editor for the selection. Simple mode has size, amount, inflate, firmness, bounce, movement limit and four presets (Firm, Natural, Soft, Jiggly); Advanced mode has every value. "Show ellipsoids" draws them on the actors. |
| Weapons | Which holstered weapons sway, how far, and how firmly. Lists the holstered weapons nearby. |
| Actors | The loaded actors, their skeleton bones and meshes, and which ellipsoids reach each mesh. |
| Debug | Kick and freeze the simulation, live numbers per actor, shader and draw statistics. |
| Settings | Simulation on or off, actor count and distance, time scale, menu key, UI scale, reset to defaults. |

**Save** writes `Data/NVSE/Plugins/fnv_physics.json`; **Revert** goes back to it. Without
that file the built-in defaults apply, and an update of the mod never overwrites it.

**Creature profiles:** stand near the creature, then Body > "New profile for..." lists the
skeletons nearby that have no profile. The new profile is empty: add a group, then
ellipsoids on the creature's bones. Actors without a profile stay vanilla.

## Compatibility

- Shaders are patched as the game creates them (after Fallout Shader Loader, so its loose
  shader replacements are patched too). A shader the patcher does not understand is left as
  it is, and its meshes stay rigid.
- Up to 25 ellipsoids reach one draw.
- Inflate values above about 1 can fold part of a surface inside out. The range is left open
  on purpose: the fold is visible while tuning.

## Performance

The simulation took about 50 µs per frame for 5 actors with 16 ellipsoids (Ryzen 5 5600X,
Proton; two samples from the physics self-test). The GPU cost has not been measured against
an unmodded baseline yet (TODO: measure).

## Licence

GPLv3 (`LICENSE`). The DLL contains third-party code and fonts under their own licences:
see `THIRD-PARTY.md`.
