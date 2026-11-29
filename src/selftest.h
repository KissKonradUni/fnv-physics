// Development self-test: runs a script inside the game, off unless $FNV_PHYSICS_SELFTEST
// names one. Results go to $FNV_PHYSICS_OUT: `result` ("ok" or "fail: ..."), shots/<name>.bmp,
// and the plugin log. The script never saves; tools/selftest.sh guards the save folder.
//
// Script lines (blank lines and lines starting with '#' are skipped):
//   waitmenu            the main menu has been up for a moment (the console works from then)
//   dismiss             close message boxes (JIP CloseActiveMenu) until 3 s pass without one
//   load <save>         load a save of the current save path by name (console `load`)
//   waitload [frames]   no loading screen and no main menu for that many frames (default 60)
//   wait <ms>           wall-clock wait
//   con <line>          a console line (no ';': it starts a comment in console scripts)
//   shot <name>         screenshot of the next presented frame
//   shaders             write shaders.tsv: every vertex shader created so far (M1 census)
//   census <frames>     trace skinned draws to geometry and actor over that many frames,
//                       then write draws.tsv
//   actors              write actors.txt: player and high-process actors, bones, skins
//   menu <mode>         open the menu in mode menu|walk|watch, or close it with `off`;
//                       `toggle` does what the hotkey does
//   hotkey <key>        set the menu hotkey ("Ctrl+F10"; src/hotkey.h names)
//   presskey <key>      the hotkey poll sees this key (and modifier) down for one frame
//   expectopen yes|no   fail unless the menu is open (closed)
//   reach <units>       simulate actors up to this distance (and up to 64 of them)
//   newprofile <bone>   a profile for the closest skeleton nearby that has none, with one
//                       ellipsoid on that bone
//   profiles creature|human  log which profile each tracked actor uses; `creature`: fail
//                       unless a creature is tracked with a region on a bone and the humans
//                       keep theirs; `human`: fail if any creature is tracked
//   expectmode <mode>   fail unless the menu is open in that mode
//   filterkey ctrl|shift|alt down|up  a key change as the input filter hands it to the menu
//   expectmods none|ctrl  fail unless the menu holds no modifier (Ctrl) as down
//   page <name>         show a menu page: body, weapons, actors, debug, settings (no fade)
//   editmode simple|advanced  the editor mode of the Body page's selected ellipsoid and of
//                       the Weapons page
//   debugview on|off    the menu's in-world debug view
//   kick <speed>        push every simulated region up by speed units/s
//   physics             log the simulation; fail on non-finite offsets or offsets outside
//                       their limit, or when no region is simulated
//   weaponswing <deg>   force the player's holstered weapon to swing (off: simulate again)
//   checkweapon         fail unless the engine carried our weapon rotation into the pose
//   deform [records|none]  log the GPU deformation (shader outcomes, last frame's draws,
//                       every simulated mesh and its bindings); fail when nothing was patched,
//                       the device refused a patched shader, someone else wrote c128+ while
//                       a patched shader was bound, or wrote i0/i1; `records`: fail without draws that got ellipsoids, `none`:
//                       fail with any
//   inflate <amount>    every region shape only with this inflate (0: simulated again)
//   upload on|off       per-draw ellipsoid constants (off: every draw gets zeros)
//   originals on|off    bind every patched shader's unpatched original instead
//   sameshot <a> <b> <pixels> <delta>
//                       fail unless shots a and b of this run differ in at most that many
//                       pixels, by at most delta per channel
//   diffshot <a> <b> <pixels>  fail unless more than that many pixels differ
//   config              save the config into the capture folder, change a setting, check the
//                       unsaved marker, revert, check it is back
//   frametime <ms>      log present-to-present times over that window (mean, median, p99)
//   quit                leave the game (console `qqq`)
// Every command has a deadline; a failure writes the result and quits.
#pragma once

struct NVSEConsoleInterface;

namespace phys::selftest {

// Reads the script named by the environment; false (and inert) when none is set.
bool Start(const NVSEConsoleInterface* console);
void Tick();                   // kMessage_MainGameLoop
void Present(bool loading);    // kMessage_OnFramePresent

}  // namespace phys::selftest
