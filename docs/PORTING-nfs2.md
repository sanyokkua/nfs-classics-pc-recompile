# Need for Speed II: Special Edition (PC): how the port works

The 3Dfx build of NFS II SE (`NFS2SEA.EXE`) as a native Mac app by static recompilation. The lifter, the Windows layer, the Glide layer (drawn with Metal), the Mac host and the settings menu are the porting kit's shared code (`kit.lock`); the game's own code is in `games/nfs2/`. Every number is measured on an M1 Pro (8 performance cores); unverified items say so. Research: [RESEARCH-nfs2.md](RESEARCH-nfs2.md). Settings: [settings-audit-nfs2.md](settings-audit-nfs2.md).

The 3Dfx build was chosen over the software build `NFS2SEN.EXE`: its renderer is a list of Glide calls (triangles with perspective-correct texture, fog table, alpha blending), which can be drawn at any resolution; the software build draws 640 x 480 pixels itself.

| What | Where | Pin |
|---|---|---|
| Lifter | `tools/recomp/`: `pe.py`, `x86scan.py`, `x86lift.py` | `kit.lock` |
| Windows layer, Glide, host | `engine/pc` (`x86`, `win32`, `glide`, `host`) | `kit.lock` |
| Decoder | capstone 5.0.9 (BSD-3-Clause) | |
| Game | `NFS2SEA.EXE` 975,360 B, SHA-1 `b71687d01966171bcdd5d653a9beaaf028fc1e2d`; `EACSND.DLL` 9,216 B, SHA-1 `1d46eac05c8a474d40b3d2db3c60852e45432f29` | `games/nfs2/game.json` |

## 1. Lift and boot

`NFS2SEA.EXE`: 3,387 functions lifted, none refused. `EACSND.DLL` (13 functions) is lifted as a second module at 0x10800000 (its own base relocations applied, its exports in its own dispatch table; `win32_load_module`). Instructions the lifter leaves to the runtime, on paths not reached so far: MMX (`movq` 102, `movd` 83, `por` 31, `paddsw` 32, ... in the software-rendering and video code), `lsl` 11, `fnsave`/`frstor` 1.

| Symptom | Cause | Fix |
|---|---|---|
| Intro movie decoded to noise | capstone gives `fxch st(i)` and the D8/DC/DE register forms of x87 arithmetic with wrong operands | `x86lift.py` decodes these forms from the bytes; `engine/pc/tests/x87_difftest.py`: 162 forms against Unicorn, clean |
| Divide error at 0x43b766 while loading a track | Watcom's `rep movsd` is `F2 A5`; capstone drops the F2 prefix before `movsd`, so 169 copies moved 4 bytes | the repeat prefix of string instructions is read from the bytes (F3 rep/repe, F2 repne; only scas/cmps stop on the flag) |
| Race loading went black | `GameData\TmpTrk\` could not be created in the save folder (copy-on-write) | CreateFileA creates the save folder's subfolders |
| `no lifted function at 0x10` | a `config.dat` written by a run with a faulty lift | start from a fresh save folder after a lifter change |
| `fist` results wrong for large values | overflow must store the integer indefinite (0x80000000) | `fint_ok` in `engine/pc/x86/x87.h` |

**Two busy threads.** The sound thread mixes in a loop beside the game thread. The guest lock is handed over after a 1 ms slice (`x86_poll`), not at every loop back-edge, and waits are made without the lock.

## 2. Start-up, sound, pad, movies

**`install.win`.** The game reads it from the current folder: line 1 the language, line 2 `local`, then one line per data folder (an install level digit, two flags, the folder). The port writes it into the save folder at start when it is missing (`games/nfs2/nfs2.c`). The whole disc is in the game folder, so every folder is written as installed.

**Sound.** `EACSND.DLL` (lifted) mixes into a DirectSound streaming buffer. Not checked by ear in every scene.

**Pad.** The game reads joysticks only through DirectInput 5 buffered data (`GetDeviceData`) and probes axes and buttons with `GetObjectInfo` (`engine/pc/win32/dinput.c`: state differences reported as `DIDEVICEOBJECTDATA` events; 6 axes, 10 buttons, the d-pad as the hat). The game keeps its controls in `config.dat` (684 bytes, in memory at 0x510b70; player 1's ten controls at +0x6c: left, right, gas, brake, look behind, camera, handbrake, horn, shift up, shift down; entry `04 sc 00 ch` key, `02 btn 00 00` button, `01 full thr axis` axis, axes X 0, Y 1, Z 2, Rz 3). The disc's `CONFIG.DAT` (676 bytes) is refused by the game, so the pad is set in memory: the hook on the config loader (0x408720) writes, only when no `config.dat` exists yet and a pad is present, left stick X steering, RT gas, LT brake and six buttons (the bytes the game's own Controls > Setup writes), and clears the three ramp flags (+0x36, +0x38, +0x39). The game then saves it as its own, so Controls > Setup keeps working. The written `config.dat` equals the one the game writes after the same mapping is made by hand (except its first word, a check that changes on every save).

In the menus A is Enter, B and Start are Esc (Start also pauses a race), the d-pad is the arrows (`host_pad_key`). The Controls section of the settings menu can move each of them.

| Symptom | Cause | Fix |
|---|---|---|
| Moving down a menu entered sub-menus | the d-pad was reported as joystick buttons 10-13 as well as arrow keys, and the menus take a held joystick button as "select" | the d-pad is the POV hat only, 10 buttons |

With 16 or more buttons the game's mappings break: while listing them (0x4203d5) it builds a bit mask that other code uses as a count. The pad here always has 10, so the mask is 1023.

**Vibration.** The game's DirectInput force feedback becomes pad rumble. It is felt with a PS4 controller over Bluetooth.

**Movies.** All 15 `.DCT` movies are 304 x 224, 15 fps, EA ADPCM. The game draws a movie 2x in its 640 x 480 frame (608 x 448, centred); at 3x that is 1824 x 1344, 4:3 in the middle in 16:9. Every movie played to its end at its own length against ffmpeg's decode (intro 117.35 s against 117.40); not measured again on 0.2.0. Each movie's playing time is logged (`[nfs2] movie ...`). The car showcase entry is greyed in this build's player menu; `NFSPC_TEST_MOVIES` plays the car movies through the same player.

**Skip Logo Movies.** The front end's first run plays `titleav.dct` (0x4081e8..0x4081f7: free the menu music's buffer, play, make it again). With a missing file the game stops ("MOVIE FILE NOT FOUND"), so with Skip Logo Movies On the hook on the movie player (0x422830) returns at once for that file only. The demos and car movies are not touched.

## 3. Picture

**Glide layer** (`engine/pc/glide`). The game's calls are recorded per frame into a display list and drawn at `grBufferSwap` into a framebuffer of 480 x Resolution Scale lines (4x 16:9: 3414 x 1920). The game keeps its 640 x 480 coordinates. Vertex x/y are read like the Voodoo's signed 12.4 fixed point, after the game's snap bias (786432.0).

- **Metal** (`glide_metal.mm`): a colour and 32-bit float depth framebuffer kept between frames, then a pass that applies the game's gamma. The pixel arithmetic is `glide_raster.c`'s. Depth is stored as 1/(1+w) (z-buffer: 1 - z/65536), so Glide's compare is mirrored. Pipelines are made before the menu; this game's settings are listed in `games/nfs2/glide_settings.h`. A missing one is made on the spot and logged ("not made ahead"). Linear frame buffer writes become textured quads; `grLfbLock` reads the framebuffer back.
- **CPU** (`glide_raster.c`, tests only: `NFSPC_GLIDE_CPU=1` or no window): 64 x 64 tiles in parallel on a worker thread.

**Drawing does not hold up the game.** `grBufferSwap` hands the frame over and returns. A frame that starts with a full clear replaces a waiting one; a frame that builds on the last picture waits. This matters: when frames are slower than the race steps, the game's race loop drops physics steps (measured at 27 and 13 fps: at 4x the car's position at step 313 equals step 312).

**Textures** are cached in hash buckets by start address (a race selects thousands a frame); a paletted texture with an old palette is replaced.

**16:9 and 16:10** (`games/nfs2/render.c`). Races only. The main view's projection (0x431e20; called with 0, 0, 640 x 480) gets its centre moved right by EXT = (480 x width / height - 640) / 2 (the float at 0x4d30b8) and its clip rectangle (0x431f50) widened to 640 + 2 EXT, because the game's clipping treats every negative x as outside. Glide moves the perspective vertices (1/w != 1) back by EXT; 2D (1/w = 1: HUD, mirror frame, map, menus) stays in the 4:3 middle. The integer projection centre (0x4d8a38 = 0x4d8a30 + 0x4d8a28) gets the same shift. The start lights (0x479de0: three shaded spheres at fixed screen x 250, 320, 390, drawn with perspective vertices) are drawn without it. Focal lengths are not touched: the vertical view is the 4:3 one. The HUD top bar at 16:9 and 16:10 equals the 4:3 one moved by EXT (mean difference 0.00); the 16:10 picture's middle 640 columns equal the 4:3 picture except the race clock's digits and one raindrop.

The game draws in 640 x 480 units at every Resolution Scale (`grSstWinOpen 640 x 480`), so a pixel limit in the game's code sees the same numbers at every scale.

**Defaults:** Resolution Scale 3x, Aspect Ratio 16:9. With Picture in the window at Keep Shape (the default), 16:10 fills a MacBook screen with no bars.

**Cut-out Edges, Smooth.** Trees and fences are cut out by a colour key (0x00ff00) on bilinear textures, and by the alpha test on 1-bit-alpha textures, so their edges are blocky as on a Voodoo. Smooth filters them. It applies to the alpha test only where the test really cuts holes, so half transparent draws (the pause menu's texts, tyre smoke) stay.

**Effects.** Bloom takes only what is brighter than 0.8 (knee 0.15): a lower limit veils a day sky over the whole picture. Vivid lifts colour only, with no contrast step: contrast around mid-grey darkens the night tracks. Every effect is off by default.

## 4. Race clock, pictures a second, pause

The race loop (0x470070) runs one simulation step per tick of [0x51080c] (the 130 Hz timer / 4 = 32.5 Hz) and counts them in [0x53ed1c]. The world it draws advances in **half-steps** on the 65 Hz count ([0x50fc28], set by the timer callback 0x451d00 every second tick; the loop counts them in [0x53ed04] toward [0x53ed00]). Each half-step moves every car's drawn position (car +0x9c..+0xa4) and wheels (+0x1ac..+0x1d8); the orientation (+0xc4..+0xe4, three 16.16 rows) and the simulation position (+0x08) change once a step. The controls are sampled in the timer (0x45a060) into a ring of 32 input words (0x510618), one per tick.

The race picture (0x46dc90) is drawn once per half-step, and each one is new: a race shows 65 different pictures a second (median 63.9 measured). They are unevenly spaced on a 60 or 120 Hz screen. There is no frame rate setting.

**Menus and the pause** draw as fast as they can (hundreds of pictures a second). `glide_pace` holds swaps to 60 a second, as a Voodoo on a 60 Hz screen. It is on outside races, and in a race for a picture whose half-step equals the one before (the pause).

| Symptom | Cause | Fix |
|---|---|---|
| The pause's camera turned too fast | the paused race draws the same half-step as fast as it can, and the orbiting camera turns 2.1 degrees a picture | the pause draws at most 60 pictures a second (`simtest.c`): 59.9 measured; without the cap 106.4, 224 degrees a second |

Not verified: the pause on a 60 Hz screen (by calculation 126 degrees a second).

## 5. The game's race keys as settings rows

In a race the timer turns the key table into one action word per tick (0x45a060: a ring of 32 at 0x510618, bit n = the binding at 0x510700 + 4 n); each step tests a bit against the step before (0x459e90) and runs that key's handler (0x4702d1..0x470399). `games/nfs2/switches.c` shows each value as a row under Tweaks. A change sets the key's bit in the newest tick's word, waits for that step, and repeats until the game has the chosen value (F3, F5 and F10 step through their values). F1 opens the settings menu, so the row is the way to switch rain.

| Row (key) | Action bit | The game's value |
|---|---|---|
| Rain (F1) | 0x0b | 0x4d3118 (1 on; only on a track with rain, [0x508674]) |
| Car Detail (F2) | 0x0a | 0x510018 (0 high, 1 low) |
| View Distance (F3) | 0x0d | 0x50f570 (0 far, 1, 2 near: 500 -> 275 units at 0x50be18) |
| Horizon (F4) | 0x0e | 0x4ec9b8 bit 0 (0 on) |
| HUD (F5) | 0x12 | 0x50fde0 shown, 0x50fdb0 full |
| Rear-View Mirror (F7) | 0x11 | 0x50fe24 (1 on; not in the cockpit view or split screen) |
| Music (F8) | 0x16 | 0x4d3834 (1 on) |
| Sound Effects (F9) | 0x15 | 0x4d3835 (1 on) |
| Game Brightness (F10) | 0x09 | 0x4d2b34, the Glide gamma, 1.0 to 2.3 in steps of 0.1 |

F6 (player 2's HUD, split screen) changes 0x50fde4 and has no row. The game turns rain, HUD, mirror, music and sound effects on again when a race starts. Car detail, view distance and horizon are copied into its options at the race's end (0x470b9e: 0x510ca0..0x510ca2, `config.dat`) and stay. These rows are not in `settings.ini`. Each handler writes only the value above; the car log with the rows changed has not been compared (section 11).

The game's own Options > graphics are the same values: car detail, view distance, horizon, brightness (6 = 1.5; changing it calls `grGammaCorrectionValue` at once). The Brightness and Gamma rows of the settings menu act on the finished picture on top.

## 6. Checked, not port bugs

- **Terrain missing at a side** (seen at 4x 16:10, Mediterraneo lap 1 near 1:39.5: sky between two hills, View Distance Middle). It is the game's distance cull (0x444ad0, scaled by [0x50f570] with the factors at 0x4d3a60). The 16:10 widening changes neither what is culled nor where it is drawn inside the 4:3 part. Not verified at that exact place with Far. No "draw farther" row: more than Far needs the game's track-section buffers checked.
- **View Distance** defaults to Far, the game's highest.
- **Movie thread start** (SilentPatchNFS90s replaces the handshake; idea read, no code taken): the stream reader (0x48e40c) makes an auto-reset event (0x48e4c4), starts its thread suspended (0x487f50) and waits on the event (0x48e4fd); the thread (0x48eeb8) signals it first. Here an early signal stays set (`waitable_signal`), so the wake-up cannot be lost.
- **Speedometer** is a bar and digits: there is no needle to scale in wide pictures.

## 7. Installer and builds

The kit's installer finds the game by the SHA-1 of its program at the top level of the disc image or folder. `games/nfs2/game.json` lists `EACSND.DLL` under `modules`; `mac/build_game.sh` checks it by SHA-1 and lifts it into `gen/mod_eacsnd/`. `tools/make_dmg.sh` builds the DMG; `tests/dmg_no_game_code.py` checks that it holds no game code or data.

**Another known build** of `nfs2sea.exe` (SHA-1 `e7e03d8a945607fe825dff3a4571d91100ac3247`) is the disc's program with 7 bytes changed; it never plays the intro movie (0x4081e6 `jne` made `jmp`). Same sections and addresses, all hooks unchanged. `game.json` `variants` names it with the define `NFS2_NO_INTRO` (no Skip Logo Movies row); `mac/game_variant.py` picks it by SHA-1. The extra files beside it (a Glide wrapper, another `glide2x.dll`, Windows compatibility databases) are not used. It lifts to 3,387 functions and starts without the intro. A test script for it leaves out the Esc taps that skip the intro.

## 8. Metal against the CPU rasterizer

The game stands still at one race step (`NFSPC_TEST_FREEZE`), drawn once by Metal and once by the CPU, 2x 4:3, a window of the same 1,280 x 960 pixels, 465 pipelines, none missing:

| Step | Pixels that differ | By more than 8 | Largest |
|---|---|---|---|
| 100 | 176 of 1,228,800 (0.014 %) | 3 | 40 |
| 600 | 201 (0.016 %) | 21 | 107 |
| 600, rain off | 189 (0.015 %) | 21 | 107 |
| 1,200, rain off | 496 (0.040 %) | 6 | 167 |

The largest differences are single pixels on edges (the map's line, the dashboard's outline, far lane markings thinner than a pixel). With rain, step 1,200 gives no number: streaks and drops are random (two runs of one renderer differ by 4.2 % to 4.6 %). Compare renderers with rain off (`NFSPC_TEST_SWITCH="5:rain=0"`).

## 9. Same race steps as 0.1.2; earlier settings and saves

The kit's lifter gives the same C as 0.1.2's for `NFS2SEA.EXE` and `EACSND.DLL`. One scripted race with gas, turns and brake, 1,500 steps, compares every car's place and orientation and the player's place in every step (`NFSPC_TEST_LOCKSTEP=1`, `NFSPC_SIMLOG=2`, `tests/sim_compare.py`). 1,500 of 1,500 steps equal 0.1.2 in: two plain runs, one at 16:9 2x, a run driven by a scripted pad, and the other build of the program. The hash of the player's whole record (0x690 bytes) differs in some steps: two words, +0x664 and +0x668, differ between two runs of one version too; what they are is not known. With the other build the hash differs from step 0; why is not known.

**Settings.** A `settings.ini` of 0.1.2 is taken over at the first start (29 values tried; a second start leaves the file the same). A saved `race_fps` is ignored.

**Saves.** A `config.dat` written by 0.1.2 loads: Mirrored (byte 0x1b) stays on, the first 59 steps are equal, and the same 684 bytes are written back. Records, tournaments and the controls page were not tried.

In an installed copy four pauses and resumes in one race worked; the pause menu is silent and the sound comes back.

## 10. Test switches

- Picture: `NFSPC_SCALE=1..4`, `NFSPC_WIDE=0|1|2` (4:3, 16:9, 16:10), `NFSPC_GLIDE_CPU=1`, `NFSPC_GLIDE_STATS=1` (frames and drawing time every 2 s), `NFSPC_GLIDE_TRACE=1|2|3`, `NFSPC_FPS_LOG=1`, `NFSPC_SHOT`, `NFSPC_OVERLAY_SHOT`, `NFSPC_TEST_SET`.
- Race: `NFSPC_SIMLOG=1|2` (the car every 100 steps / every step; 2 also all cars), `NFSPC_SIMDUMP=<steps>` (the game's data and heap), `NFSPC_TEST_FREEZE=<step>` (a still picture), `NFSPC_TEST_SWITCH="<race s>:<row>=<choice>;..."` (rows rain detail view horizon hud mirror music sfx brightness), `NFSPC_TEST_LOCKSTEP=1`.
- Input and the rest: `NFSPC_KEYS` (`R<seconds>` is race time), `NFSPC_PAD`, `NFSPC_INPUT_LOG`, `NFSPC_RUMBLE_TRACE`, `NFSPC_WAV`, `NFSPC_HEADLESS=1`, `NFSPC_SKIP_INTRO=1`, `NFSPC_TEST_MOVIES="<file>,..."`, `NFSPC_LOCK_STATS=1`, `NFSPC_TIMER_TRACE=1`.

**The test clock** (`NFSPC_TEST_LOCKSTEP=1`, `simtest.c`). Without it two runs of one scripted race can part on a busy Mac: the race loop catches up with a timer, so steps and half-steps come in another order when it is late. With it the timer stands still in a race; after each picture the game thread does the timer's work of one half-step (the counts at 0x50fc24 to 0x50fc30, and every second time the tick thread's two calls, 0x45a060 and 0x459fe0). The counts start in the same phase. The game takes keys from window messages in another thread, so the game thread waits 0.2 s after a scripted key. The test proves the simulation, not the pacing.

## 11. Open

- Records and tournaments; the whole championship. A race driven to its end (with the gas held and no steering the car is in lap 3 of 4 after 12,000 steps).
- Speed while driving; fps on a quiet machine with the Glide rows on. The CPU rasterizer's speed.
- Anisotropic Filtering, MSAA and Cut-out Edges are not proven by a comparison of pictures; Bloom and Lens Flare are not measured in a bright scene ([settings-audit-nfs2.md](settings-audit-nfs2.md)).
- The car log with the race key rows changed.
- Missing terrain at the reported place with View Distance Far (section 6).
- The words that differ in the player's record (section 9).
- Movie lengths on 0.2.0; an external display.
- Network, serial and modem play; force feedback other than rumble; the PowerVR (`sgl.dll`) path; the software build `NFS2SEN.EXE`.
