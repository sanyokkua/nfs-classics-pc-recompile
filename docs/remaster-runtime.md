# Remaster rows in the shared PC runtime (2026-12-08)

What the shared runtime (`runtime/`) adds to all four games: remapping, pad hot-unplug, rumble, Glide quality rows, a
safe effects review with two presets, an FPS counter that keeps off the HUD, and a Skip Intro Movies row. Games: NFS SE
(nfs1), NFS II SE (nfs2), NFS III (nfs3), NFS4 High Stakes (nfs4). Method for every proof below: scripted races
(`NFSPC_KEYS`/`NFSPC_PAD` race-timed steps) in a throwaway HOME and player folder, Apple M1 Pro, macOS 27; the machine
was shared with other work (load average 13-40), so timing numbers are not quiet-machine numbers.

## Controls page: remap

- Every pad button, both triggers and a stick swap; every key the game uses. Rows swap: the control a row takes gives
  its old one back, so the layout is always a permutation and nothing is lost.
- Saved in `controls.ini` in the player folder (`pad.<control>=<pad control>`, `key.0x<vk>=0x<vk>`, one a line).
  Reset Controls puts the default layout back. A missing file is the default layout (identity map).
- The remap sits in the host, under the game: the game's own Controls menu still assigns actions as before.
- A key remap also moves the key in the menus (a menu key is the same key).
- Test hook: `NFSPC_CONTROLS="pad.rt=a,key.0x57=0x26"` (same items, comma separated); the log names each change.

Proof, with `NFSPC_INPUT_LOG=1` (the input the game receives, by race time):

| Game | Key: W as Up vs Up | Pad: A as gas vs RT | W without the map (negative control) |
|---|---|---|---|
| NFS SE | same input timeline | same | key 0x57 reaches the game |
| NFS II SE | same (9 events) | same | key 0x57 reaches the game; the car stays at the start |
| NFS III | same, one later key-up in the longer remapped run | same | key 0x57 reaches the game |
| NFS4 | reached the race with W as Up in menus and race | same | key 0x57 reaches the game |

The default layout is unchanged: with no `controls.ini` the base and new builds' car logs were identical (NFS II SE 16
of 16, NFS III 29 of 29 logged steps). NFS SE: the base build's run at the default layout and the new build's run with
W as Up gave the same car log, 18 of 18 lines (the base build's menus are wall-clock timed and quit under heavy load,
so only one base run reached the race). Car logs are not a good proof under load: two runs of the same binary diverge
after the first gas or steer (the game samples input on a 32 Hz wall clock), so the remap proof uses the input timeline.

## Pad hot-unplug and rumble

- Once a pad was seen, a missing pad reads as a pad at rest, still present. The game never sees it vanish, so nothing
  in the game breaks, and the pad works again when it comes back (SDL3 reopens it).
- Test hook: `NFSPC_PAD="R16:unplug:1;R18:unplug:0"`.
- Proof: in all four games the input the game receives with the pad pulled from 16 s to 18 s is identical to a run with
  the pad at rest for those 2 s, and the pad drives again after 18 s. No crash.
- DirectInput force feedback becomes SDL3 rumble (`runtime/win32/dinput.c`): constant force, ramp and slow periodic
  effects drive the low motor, fast periodic (period under 50 ms) the high motor; condition effects (spring, damper)
  play nothing. Controls > Vibration Off (`NFSPC_RUMBLE=0`) silences it; `NFSPC_FF=0` hides force feedback from the
  game; `NFSPC_RUMBLE_TRACE=1` logs each change.

| Game | Drives rumble | Seen in a 75 s race |
|---|---|---|
| NFS SE | no (force feedback only through `iforce.dll`, not loaded) | none |
| NFS II SE | yes | one hit, full low motor for 201 ms |
| NFS III | yes | about 210 changes: a weak constant 0.09 most of the race, 0.4-1.0 on bumps and hits |
| NFS4 | yes | about 400 changes, same pattern |

With Vibration Off every request is logged as "(Vibration Off)" and nothing reaches the pad (NFS III: 226 of 226).
Not verified on a real pad by hand: the trace shows what is sent to SDL, not what the motors do.

## Glide rows (NFS II SE, NFS III, NFS4)

Graphics page, all on the GPU path (`glide_add_rows()` in each game's render.c):

- Anisotropic Filtering: Off, 2x, 4x, 8x, 16x (`NFSPC_ANISO`).
- Anti-Aliasing (MSAA): Off, 2x, 4x (`NFSPC_MSAA`).
- Cut-out Edges: Original or Smooth (`NFSPC_CUTOUT_EDGES`). The games cut trees and fences out mostly with the alpha
  test on 1-bit-alpha (ARGB1555) textures; NFS II SE also uses the chroma key. Smooth tests a filtered edge instead of
  one texel: for a chroma key, each of the four bilinear texels; for 1-bit alpha, the filtered alpha at 0.5 (magnified
  textures only). With MSAA the result becomes sample coverage, so the edges are anti-aliased (alpha to coverage).

Proof: same-frame shots (frozen race) in NFS II SE, NFS III and NFS4 at the start grid: MSAA smooths the tree and fence
outlines; Smooth makes the outlines thinner and less stair-stepped; anisotropic filtering sharpens the road far ahead
slightly. NFS II SE at 4x, 60 fps target: all off 60.0 mean / 57.7 min; Anisotropic 16x + MSAA 4x + Smooth 59.7 / 53.7; all
off again 58.9 / 54.0 (load about 33). The rows only change drawing, not the game.

## Effects review and presets

Each effect at its strongest level was checked on a day track and NFS II SE's night track for banding, fonts, crushed
blacks and washed-out colour (luma, black and white share, colour, HUD gradient). Fixes (2026-12-08):

- Lens Flare: damped by how much of the picture is bright. On a bright sky it was a grey haze (NFS III day, luma +25);
  now +2.8, flares stay on small lights.
- Cinematic colour: keeps the shadows (night black share 19.5 % before, 8.3 % after, same as Original).
- Brightness and Contrast: keep black black and white white (Brightness +3 turned black grey).
- Vignette: weaker levels (0.12 / 0.22 / 0.32), so the HUD in the corners stays readable.
- Fonts stay sharp with Sharpening High and FXAA. Gamma -3, Brightness -3 and CRT darken by design.
- NFS III night (config.dat byte 0x1988 set, cockpit view, frozen at step 1000): mean luma 20, 67 % near-black. No row
  is harmful: Cinematic, Bloom, Lens Flare and the Remaster Preset keep the blacks (66.9-67.1 %) and the HUD text crisp;
  Brightness +3 and Gamma +3 lift the shadows (black 48-51 %), Contrast +3 and Gamma -3 deepen them (75-82 %), as
  chosen.

Graphics page action rows:

- Remaster Preset: Sharpening Low, Bloom Low, Debanding Low, colour Original, other effects off, Anisotropic 8x, MSAA
  4x, Cut-out Edges Smooth.
- Original Look: every effect off, Anisotropic Off, MSAA off, Cut-out Edges Original.

## FPS counter

The counter goes into a black bar when there is one (left bar if wide enough, else the bar under the picture); with no
bar it sits at the game's chosen spot (`host_set_fps_spot`, default bottom middle of the 4:3 picture). NFS SE puts it
under its top bar. Checked in 4:3 and 16:9 windows, full screen, and each game's race HUD.

## Skip Intro Movies

Display row, Off by default, applies at the next start (`NFSPC_SKIP_INTRO=1`). A game registers its intro files with
`win32_skip_intro_movies("A.MAD;B.MAD")`; opening one for reading then fails with "file not found", and the game moves
on.

| Game | Hook | Result |
|---|---|---|
| NFS SE | none | aborts: TITLE.TGV is its CD check, a missing EA.TGV stops it ("OPEN FAILED") |
| NFS II SE | titleav.dct, skipped by its own hook on the movie player (0x422830, games/nfs2/nfs2.c) before the file is opened (a missing file aborts "MOVIE FILE NOT FOUND"); no row in the other build of nfs2sea.exe (no intro) | main menu at 8 s |
| NFS III | TITLEAV.MAD | main menu at 7 s |
| NFS4 | EATUMBLE.MAD, NFSTITLE.MAD | main menu at 7 s |

NFS SE needs a code hook that skips the movie call, not a missing file (as NFS II SE has).

## Test environment variables

`NFSPC_CONTROLS`, `NFSPC_INPUT_LOG=1`, `NFSPC_PAD` with `unplug`, `NFSPC_RUMBLE=0|1`, `NFSPC_RUMBLE_TRACE=1`,
`NFSPC_FF=0`, `NFSPC_ANISO`, `NFSPC_MSAA`, `NFSPC_CUTOUT_EDGES`, `NFSPC_SKIP_INTRO`, `NFSPC_TEST_SET` with
`action=<row label>` (presses an action row), `NFSPC_KEYS` with `F<frame>` steps (frame-paced menu keys),
`NFSPC_KEYS_LOG=1`. Headless runs take every row from the environment (from 2026-12-08; before, `NFSPC_RUMBLE` was
ignored there).

## Not verified

- Frame rates on a quiet machine (all numbers above were taken at load 13-40; on 2026-12-08 evening the Mac was under
  other load of 10-67, so a quiet run was not possible).
- NFS4 night track: its night field in config.dat is not known (NFS II SE and NFS III night were shot).
- The game's own Controls menu opened and changed in a test run with a remap in place.
- Car logs identical across all items under load (runs of one binary diverge; see above). The Glide rows were not
  re-checked with car logs.
- Skip Intro Movies checked to the main menu, not through a race.
- Rumble felt on a real pad.
