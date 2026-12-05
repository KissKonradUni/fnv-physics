# Changelog

## 1.0.1 — 2026-12-05

Fixes from the first round of comments on Nexus.

- The menu draws its own mouse pointer. ImGui's software cursor did not show for players on
  Windows, so the menu could only be used blind.
- The pointer follows the system cursor, so it keeps the system's speed and acceleration.
  When the system cursor stops following the mouse (after Alt+Tab under Wine on Wayland, or
  at the edge of the screen), it moves by the raw mouse movement at the same speed instead.
  It starts in the middle of the screen whenever the menu appears, and it stays on screen.
- Icons sat about 5 px right of the middle of their buttons, and the close button sat higher
  than the title next to it.

Known issue: on native Windows, some players get patched shaders but no deformed draws. A
Direct3D 9 wrapper (DXEX) fixed it for one player but not for another. Not fixed yet.

## 1.0.0 — 2026-11-29

First release.

- Soft-body ellipsoids on skeleton bones, simulated with Verlet integration at a fixed
  substep, deform every skinned mesh near them on the GPU (bodies, armour, clothing and
  shadows). Shaders are patched as the game creates them; an unknown shader stays vanilla.
- Built-in profile for the NVCS-based skeleton of Robert's body replacers: breasts and
  buttocks, with signed inflate and shape-only ellipsoids.
- Holstered weapons sway as a damped pendulum; weapons holstered on an arm or a hand do not.
- One profile per skeleton; creature profiles are made in the menu from the creatures nearby.
- In-game menu (Home, rebindable with an optional Ctrl, Shift or Alt): Body, Weapons, Actors,
  Debug and Settings pages, a Simple and an Advanced editor, motion presets, a view of the
  ellipsoids in the world, and Menu, Walk and Watch input modes.
- Settings in `Data/NVSE/Plugins/fnv_physics.json`, written only on Save; the defaults live
  in the DLL.
