# Changelog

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
