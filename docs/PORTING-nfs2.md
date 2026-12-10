# Need for Speed II: Special Edition (PC): port log

The 3Dfx build of NFS II SE (`NFS2SEA.EXE`) as a native Mac app by static recompilation, on this repo's own x86 lifter and
Win32 runtime (the same as NFS SE), with Glide 2.x drawn on the GPU (Vulkan; section 3c) or the CPU. Every number is measured on an M1 Pro (8 performance
cores); unverified items say so. Dossier: [RESEARCH-nfs2.md](RESEARCH-nfs2.md). Status (2026-12-07): races play with keyboard
and gamepad, sound, 1x-4x, 4:3 and 16:9; installer option in place. Defaults: 3x, 16:9, Race frame rate Original since 2026-12-08 (60 and 120 fps rebuilt, section 3b; the car log is open).

## Sources (pinned)

| What | Where | Pin |
|---|---|---|
| Lifter | own: `recomp/pe.py`, `recomp/x86scan.py`, `recomp/x86lift.py` | this repo |
| Runtime | own: `runtime/x86`, `runtime/win32`, `runtime/glide`, `runtime/host` | this repo |
| Decoder | capstone 5.0.x (BSD-3-Clause) | as NFS SE |
| Game | `NFS2SEA.EXE` 975,360 B, SHA-1 `b71687d01966171bcdd5d653a9beaaf028fc1e2d`; `EACSND.DLL` 9,216 B, SHA-1 `1d46eac05c8a474d40b3d2db3c60852e45432f29` (the disc's) | `games/nfs2/game.json` |

The 3Dfx build was chosen over the software build `NFS2SEN.EXE`: its renderer is a list of Glide calls (triangles with
perspective-correct texture, fog table, alpha blending), which a runtime can draw at any resolution; the software build
draws 640 x 480 pixels itself.

## 1. Lift and boot (2026-12-06)

`NFS2SEA.EXE`: 3,387 functions lifted, none refused. Runtime stops (instructions the lifter leaves to the runtime, on paths
not taken so far): MMX (`movq` 102, `movd` 83, `por` 31, `paddsw` 32, ... in the software-rendering and video code), `lsl` 11,
`rdtsc` 2, `cpuid` 1, `fnsave`/`frstor` 1. `EACSND.DLL`: 13 functions, lifted as a second module at 0x10800000 (its own base
relocations applied, its exports in its own dispatch table; `win32_load_module`).

| Symptom | Cause | Fix |
|---|---|---|
| Intro movie decoded to noise | capstone gives `fxch st(i)` and the D8/DC/DE register forms of x87 arithmetic with wrong operands | `recomp/x86lift.py` decodes these forms from the bytes; `tests/x87_difftest.py`: 162 forms against Unicorn, clean |
| Divide error at 0x43b766 while loading a track | Watcom's `rep movsd` is `F2 A5`; capstone drops the F2 prefix before `movsd`, so 169 copies moved 4 bytes | the repeat prefix of string instructions is read from the bytes (F3 rep/repe, F2 repne; only scas/cmps stop on the flag) |
| Race loading went black | `GameData\TmpTrk\` could not be created in the save folder (copy-on-write) | CreateFileA creates the save folder's subfolders |
| `no lifted function at 0x10` | a `config.dat` written by a run with the buggy lifter | always start from a fresh save folder after a lifter change |
| `fist` results wrong for large values | overflow must store the integer indefinite (0x80000000) | `fint_ok` in `runtime/x86/x87.h` |

Reached: EA logo, intro movie, menus, Single Race, a race on Proving Grounds with the HUD, rear-view mirror, rain and the
map; keyboard driving (112 mph seen).

## 2. Sound, gamepad, settings

**Sound:** `EACSND.DLL` (lifted) mixes into a DirectSound streaming buffer. A WAV capture (`NFSPC_WAV`) of a race has RMS
about 6000 (16-bit samples); not checked by ear in every scene.

**Gamepad from the first run:** the game reads joysticks only through DirectInput 5 buffered data (`GetDeviceData`) and
probes axes and buttons with `GetObjectInfo`; both are implemented (`runtime/win32/dinput.c`: state differences reported as
`DIDEVICEOBJECTDATA` events; 6 axes, 10 buttons, the d-pad as the hat; section 6). The game keeps its controls in `config.dat` (684 bytes, in memory
at 0x510b70; player 1's ten controls at +0x6c: left, right, gas, brake, look behind, camera, handbrake, horn, shift up,
shift down; entry `04 sc 00 ch` key, `02 btn 00 00` button, `01 full thr axis` axis). The disc's `CONFIG.DAT` (676 bytes) is
refused by the game, so the pad is set in memory: a hook on the config loader (0x408720) writes, only when no `config.dat`
exists yet and a pad is present, left stick X steering, RT gas, LT brake and six buttons (the bytes the game's own Controls >
Setup writes when each control is re-mapped on the pad), and clears
the three ramp flags (+0x36, +0x38, +0x39). The game then saves it as its own. Verified: the written `config.dat` equals the
one the game writes after the same mapping is made in Options > Controls (except its first word, which changes on every
save). A pad drives from the first run (RT accelerates, the stick steers) and navigates the menus (A Enter, B/Start Esc,
d-pad arrows). Changing the controls in the game's menu keeps working (the hook only fills a missing file).

**Settings overlay** (Graphics page, `settings.ini` keys `picture_scale`, `picture_aspect`; plain `aspect` is the host's Aspect Ratio row): Resolution 1x-4x (default 3x; 2x before section 6) and Aspect 4:3/16:9 (default 16:9; 4:3 before), each
also settable by `NFSPC_SCALE` / `NFSPC_WIDE` for tests.

## 3. Picture: resolution, 16:9, frame rate

**Glide on the CPU** (`runtime/glide`): calls are recorded into a display list per frame and drawn at `grBufferSwap` into a
framebuffer of 480 x scale lines, in 64 x 64 tiles in parallel. Vertex x/y are snapped like the Voodoo (12.4 fixed point after
the game's snap bias 786432.0).

**16:9** (`games/nfs2/render.c`): the main view's projection (0x431e20; called with 0, 0, 640 x 480) gets its centre moved
right by EXT = (853.3 - 640) / 2 and its clip rectangle (0x431f50) widened to 640 + 2 EXT, because the game's clipping
treats every negative x as outside. Glide moves the perspective vertices (1/w != 1) back by EXT; 2D (1/w = 1: HUD, mirror
frame, map, menus) stays in the 4:3 middle. The integer projection centre (0x4d8a38) gets the same shift. The start lights
(0x479de0: three shaded spheres at fixed screen x 250, 320, 390, drawn with perspective vertices) are drawn without the
shift. Focal lengths are untouched: the vertical view is the 4:3 one.

| Check (2x, race on Proving Grounds) | Before | After |
|---|---|---|
| sides of the 16:9 picture | black bars | road, buildings and hills to both edges |
| start lights | 107 px left of centre (their screen x went through the shift) | centred (red pixels x 336-498 of 854 at 1x 16:9) |
| HUD, mirror, map | | in the 4:3 middle, unchanged |

**Drawing speed.** The game's loop draws up to 65 pictures a second (it draws whenever a 65 Hz count advances): the
race loop (0x470070) runs one simulation step per 4 ticks of its 130 Hz timer and draws each step twice (a trace of
0x46dc90: two pictures at steps 51, 52, ... 15 ms apart), and both are new pictures: the cars' drawn positions move
each half-step (section 3b, found 2026-12-08). So the drawing has to keep up
(this table), and smooth 60 fps needs pictures between the steps (section 3b).

| Change | Race frame rate |
|---|---|
| start (linear texture cache) | 6 fps at 1x |
| textures in hash buckets; a paletted texture with an old palette is replaced | about 30 fps at 1x |
| guest lock: a 1 ms slice in `x86_poll` (the sound thread and the game thread swapped it at every loop back-edge), waits without the lock | 1x 64 fps, 2x 4:3 61 fps, 2x 16:9 38 fps (22 ms to draw) |
| rasterizer fast paths (below) | 2x 16:9: 64 fps (9.5-11 ms to draw), 3x 16:9 27 fps (27-32 ms) |
| drawing on a worker thread | the game loop no longer waits for the picture (section 4) |
| the worker keeps the newest frame waiting instead of dropping it | 2x 16:9: 64 fps presented (was 51: 21 of 64 frames a second were dropped because they came while the worker was still drawing) |

The rasterizer fast paths keep the arithmetic: a check run drew every 10th frame of a race with the old and the new
rasterizer: 0 pixels differ. Two state combinations cover 98 % of the race's pixels (texture times vertex colour, or vertex
colour; src-alpha blending; fog table; w-buffer); they skip the general combine functions, the state is copied per triangle
(its byte fields could alias the framebuffer stores), and the mip level and fog entry come from the exponent bits.

## 3b. 60 and 120 fps (race frame rate)

**Rebuilt 2026-12-08** (`games/nfs2/fps60.c`) after the owner's play-test: at 60 fps the camera's pitch alternated on
Mediterraneo's bridge, about 150 out-of-line pictures a minute.

What the game does: the race loop (0x470070) runs the simulation in steps of 4 ticks of its 130 Hz timer (32.5 a second,
[0x53ed1c]), but the world it draws advances in **half-steps** on the timer's 65 Hz count ([0x50fc28], set by the timer
callback 0x451d00 every second tick; the loop counts them in [0x53ed04] toward [0x53ed00]). Each half-step moves every
car's drawn position (car +0x9c..+0xa4) and wheels (+0x1ac..+0x1d8); the orientation (+0xc4..+0xe4, three 16.16 rows)
and the simulation position (+0x08) change once a step. The race picture (0x46dc90) is drawn once per half-step: Original
shows 65 different pictures a second, unevenly on a 60 or 120 Hz screen (the owner's video: 53.5 distinct pictures a
second). The 2026-12-07 design blended memory words over whole steps; the half-step writes landed between its blends,
so a picture mixed blended and unblended words: the out-of-line pictures.

The new design interpolates transforms only, between the last two half-steps:
- every car of the race's draw list ([0x50f918], [0x50fc0c] of them): drawn position, orientation (each row interpolated
  and scaled to its interpolated length, which keeps the game's own slightly non-orthogonal 16.16 rows) and wheels;
- the camera: the view the game builds for a picture (0x449d40, eax camera, edx out, ebx view number: position, 3x3 matrix,
  translation and transpose) is recorded at each half-step's own picture; in a picture between it is replaced by the
  interpolated one. The camera records are at 0x4d3a90 + 0x110 n, the view at 0x5200ac.
- A car or a camera that jumped (more than 8 units; the camera 16) or turned (a row's cosine below 0.87) in one half-step
  is drawn at the newest half-step (a cut). Everything else (track, HUD, smoke, mirror contents) is the newest half-step.

The game's own picture of each half-step is still drawn, hidden (`glide_hide`). Until the next half-step is due, pictures
are drawn at a fixed 1/60 or 1/120 s, alpha = time since the 65 Hz count changed / 15.38 ms (one half-step of delay).
A half-step drawn after 3/4 of its time, 8 of them in a second, or pictures between that take more than 80 % of the
period on average (32 pictures), switch to the game's own pictures for at least a second (hysteresis). After each picture
between the car records and the whole data section (0x4c6000-0x5b9000) are put back and the game's threads and callbacks
were held: a check (`NFSPC_FPS60_CHECK=1`) found 0 data words changed after 1,300 pictures between (before the data
roll-back: 7,585 words, among them per-picture counters 0x4d7750, 0x4d7754 and 0x4ea410). The drawing's heap scratch
(about 28,000 words a picture, 0x20197c40-0x219b3f64) is rewritten by the next picture and stays. Races upload no
textures (a Glide trace of a race: 6,007 palette uploads, 0 `grTexDownloadMipMap`), so the roll-back cannot leave the
game's texture bookkeeping out of step with Glide.

Results (2026-12-08/09, Apple M1 Pro, headless CPU drawing, the Mac under other load of 35-95; out-of-line: a
picture whose camera position, forward vector or player car is off the line between its neighbours, `NFSPC_FPS60_TRACE=2`
and a script over every three consecutive pictures between):

| Track (the scripted drive) | Rate | Pictures between | Off their two half-steps (direction > 0.05 deg / worst) | Camera or player car off the line of their neighbours |
|---|---|---|---|---|
| the first track (night) | 60 / 120 | 3,510 / 4,696 | 0 / 0.005 deg, 0 / 0.001 deg | 0 / 0 |
| two to the right (coast town) | 60 / 120 | 1,810 / 1,899 | 0 / 0.005 deg, 0 / 0.002 deg | 0 / 0 |
| Mediterraneo (the bridge) | 60 / 120 | 604 / 1,817 | 0 / 0.001 deg, 0 / 0.002 deg | 0 / 0 |

"Off their two half-steps": each picture between against the game's own views of the two half-steps it lies between
(`[fps60] key` lines); before the row interpolation was changed from Gram-Schmidt to each row scaled to its interpolated
length, 818 of 2,507 pictures were off by up to 0.16 degrees (the game's 16.16 rows are not exactly orthogonal). The
forward vector's direction still reverses 5-13 times a race between three consecutive pictures: the game's own
half-step views reverse 10-11 times a race by the same test (bumps), so these follow the game. At this load the
pictures between fell back to the game's own for part of each race (0.4-0.9 pictures between a half-step at 60 fps,
0.8-1.4 at 120; without fallback about 0.9 and 1.8).

The car log (`NFSPC_SIMLOG=1`) could not be compared at this load: two Original runs differ from each other from step
300 (the game adds half-steps when its loop falls behind), and the 60 and 120 fps runs agree with both Original runs up to
step 200. Open until a quiet machine; until then the default is **Original**.

**The pause** (2026-12-08). Esc in a race: the race loop goes on drawing the same half-step ([0x53ed04] does not move) as
fast as it can, outside any pacing (simtest.c sets `glide_pace` off in races), and the pause's orbiting camera turns
2.1 degrees per picture: its speed was the picture rate (headless 106 pictures a second, 224 degrees a second; on a 120 Hz
screen the display's rate, the owner's "too fast"; the 2026-12-08 video's pause at 95-110 fps). Now a race picture whose
half-step equals the one before is drawn with `glide_pace` on, and `glide_pace` (runtime/glide) holds swaps to 60 a second
(as a Voodoo on a 60 Hz screen), besides waiting for the screen on the GPU:

| Pause, same race, headless | pictures a second | orbit (degrees a second) |
|---|---|---|
| before | 106.4 | 224.0 |
| Original | 58.6 | 124.1 |
| 60 fps | 60.0 | 127.0 |
| 120 fps | 60.0 | 124.5 |

On a 60 Hz screen the GPU wait gives 60 a second as well: the same 2.1 degrees a picture, 126 degrees a second
(inferred, no 60 Hz screen at hand). Before: the owner's 2026-12-08 video shows the pause at 95-110 fps on a 120 Hz screen
(section 6b); its out-of-line pictures at 60 fps, about 150 a minute, are from the play-test notes (the old code was not
re-run with the new test). The menus go through the same cap (a 30 s menu run: 1,373 pictures, 46 a second
with the loading). The 2026-12-07 60 fps mode showed the pause at about 61 fps: its "same step again" path drew the paused
state through its own 1/60 s picture loop, not at the display's rate (read from the old code, not re-run).

### The 2026-12-07 design (replaced)

`games/nfs2/fps60.c` had the design of NFS SE's `games/nfs1/fps60.c` with NFS2's addresses: the game's data and heap kept at
the last three steps, every word (else 16-bit half) that moved smoothly over both steps blended, about 50 words a step.

Found on the way (2026-12-07):

| Symptom | Cause | Fix |
|---|---|---|
| no blended pictures after the first | the loop draws each step twice; the second call looked like a restart | the same step again draws blended pictures until the deadline, then waits for the step |
| crash, a loader thread calls a null pointer (0x4a375f: `call [edi+0xdb8]`), in 4 of 4 runs | NFS SE's "drawn words" rule (words the drawing wrote near blended ones are set back to the step's value for each picture) caught the job pointers of NFS2's loader threads (0x481cf4 loop; 0x5a62d0 is written by the drawing); bisected with `NFSPC_FPS60_RANGE` / `SKIP` and a watch on the word | rule dropped for NFS2 (pictures at a fixed alpha 0.5 show the car, sparks and HUD as Original); other guest threads do not run during a picture (`x86_hold_threads`) |
| races 6-7 % slow at 60 fps (ticks 500-1000: 16.6 s, Original 15.6 s), the simulation the same | the timer callback (winmm, 128 a second) wakes the game's timer thread (0x481cf4) with an auto-reset event (SetEvent); the runtime kept the event set until that thread ran, so two callbacks close together (callbacks are held during a blended picture, `x86_hold_callbacks`, then run back to back) counted once and a tick was lost. Found by logging each SetEvent on an already-set event: 731 a race at 60 fps, 202 at Original | kernel32: as on Windows, SetEvent releases a waiting thread at once and leaves the event unset; winmm: a callback first lets the threads an earlier one released take the lock (at most 4 ms). Ticks 500-1000 now 15.63 s in both modes |

Results (2026-12-07, Apple M1 Pro, headless, the scripted race, 62 s; presented pictures a second from the Glide worker
over race seconds 16-48; race clock: wall time of race ticks 500-1000, nominal 15.38 s at 32.5 Hz, the game's own timer
arithmetic gives 15.6; car log: the player's car every 100 steps against the 1x 4:3 Original reference):

| Race resolution | Original | 60 fps | 120 fps | Car log | Race clock (Original / 60 / 120) |
|---|---|---|---|---|---|
| 1x 4:3 | not run | 60.3 | 120.2 | same | - / 15.63 / 15.62 s |
| 1x 16:9 | 64.4 | 60.3 | 120.3 | same | 15.63 / 15.62 / 15.63 s |
| 2x 16:9 | 64.3 | 60.2 | 78.1 | same | 15.63 / 15.62 / 15.62 s |
| 3x 4:3 | 46.1 | 47.0 | - | same | 15.65 / 15.61 s |
| 3x 16:9 | 35.9 | 36.9 | 36.5 | same | 15.62 / 15.63 / 15.62 s |
| 4x 4:3 | 26.5 | 26.9 | - | same | 15.65 / 15.63 s |
| 4x 16:9 | 20.3 | 20.8 | 20.5 | see below | 15.67 / 15.63 / 15.63 s |

At 3x and 4x a picture takes longer than half a step (19-44 ms to draw), so steps are shown as the game draws them and the
rate is the drawing's own. At 4x 16:9 the car log read one checkpoint one step behind in two runs (60 and 120 fps); logging
every step (`NFSPC_SIMLOG=2`, three 60 fps runs and two Original runs at 4x 16:9) showed the same in Original (3 of 1,506
steps in one run): every differing reading equals the reference's previous step (33 of 33 at 60 fps, 3 of 3 in Original)
and the next steps agree again. The log's moment, not the simulation, differs when frames are this slow.

## 3c. Glide on the GPU (2026-12-07)

The CPU rasterizer could not hold 60 fps above 2x (owner's video: 3x 16:9 at 15-29 fps, 4x 4:3 at 12-16 fps).
`runtime/glide/glide_vk.cpp` draws the same display list with the host's Vulkan device (MoltenVK) on the host's main
thread, inside each refresh (`vkr_set_scene` in `runtime/host/host_vk.h`): a persistent RGBA8 colour + 32-bit float depth
framebuffer at the chosen size, then a resolve pass applies the game's gamma, and the host's post passes take that picture.
The fragment shader (`runtime/glide/shaders/glide_tri.frag`) is `glide_raster.c`'s arithmetic: combine units, chroma key,
alpha test, fog table by w, the mip level per pixel from the derivatives, bilinear with 8-bit weights, wrap or clamp.
Depth is stored as 1/(1+w) (z-buffer: 1 - z/65536), so Glide's compare is mirrored; blending and masks are pipeline state
(one pipeline per combination, made when first used). Triangles are culled on the CPU as there. A texture gets a GPU
image the first time a frame uses it and is freed with its `GTex` once the GPU is done with the frames that used it;
linear frame buffer writes become textured quads; `grLfbLock` reads the framebuffer back (one refresh later). Headless
runs (the car-log tests) and `NFSPC_GLIDE_CPU=1` keep the CPU rasterizer.

| Symptom | Cause | Fix |
|---|---|---|
| GPU frames without the HUD, the mirror's picture, the map and smoke (all drawn after the mirror's clear) | MoltenVK draws `vkCmdClearAttachments` with a pipeline of its own; the renderer skipped re-binding its pipeline, scissor and descriptor sets it thought were still bound (found by dumping the frame's batches: everything was in the list; toggling depth test, alpha test and fog changed nothing) | after a clear everything is bound again |
| menus drawn at 300-435 frames a second (a core busy; the video's 191-203 fps pause screen) | the game's menu loop draws as fast as it can; a Voodoo's swap waited for the display | `glide_pace`: outside races `grBufferSwap` waits until the frame before was taken for the screen (at most 50 ms); menu swaps in 14 s: 4,198 -> 1,376 |

Results (2026-12-07, M1 Pro, the scripted race, windowed 2000 x 1240 on a 120 Hz display, the Mac under other
load; median and lowest of `NFSPC_FPS_LOG` over race seconds 22-32; the frame rate is the game's pictures shown):

| Resolution | Aspect | GPU Original | GPU 60 fps | GPU 120 fps | CPU 60 fps |
|---|---|---|---|---|---|
| 1x | 4:3 | 63.9 / 62.0 | 60.0 / 58.0 | 119.9 / 115.9 | |
| 1x | 16:9 | 63.9 / 60.0 | 60.0 / 59.0 | 114.0 / 91.9 | 59.9 / 58.8 |
| 2x | 4:3 | 63.0 / 41.4 | 60.0 / 55.9 | 118.0 / 104.0 | 59.2 / 52.9 |
| 2x | 16:9 | 51.9 / 7.9 * | 60.0 / 57.9 | 92.5 / 51.8 | 52.8 / 35.6 |
| 3x | 4:3 | 60.5 / 51.6 | 60.0 / 58.1 | 101.9 / 91.9 | |
| 3x | 16:9 (default) | 62.9 / 55.9 | 60.0 / 59.0 ** | 111.9 / 73.4 | 27.8 / 21.3 |
| 4x | 4:3 | 63.1 / 59.1 | 60.0 / 57.1 | 95.8 / 62.0 | |
| 4x | 16:9 | 62.9 / 52.0 | 57.6-59.0 / 48.4 | 92.5 / 68.9 | 15.9 / 9.8 |

\* one run while the machine was loaded; \*\* 46.0 / 21.7 in the matrix run, then 60.0 / 59.0 and 60.0 / 55.1 in two
reruns; with the defaults in a fresh home: 60.0 / 56.0. Recording a frame takes 0.12-0.15 ms on the CPU (1.5 ms while
about 100 textures a frame are uploaded on the way into a race); 4x 16:9 (3414 x 1920) is limited by the GPU. 120 fps is
reached at 1x and nearly at 2x 4:3; above that the refresh and the post passes leave about 90-110.

Pictures: a menu drawn on both paths differs by 0.6 on average (max channel), 2 % of pixels by more than 12 (the animated
cursor); race pictures match by eye (HUD, mirror, fog, rain, sparks, smoke; mean brightness 40.0 CPU / 40.25 GPU at the
same moment). The car log is unchanged (section 6).

## 4. The simulation is the same in every setting

The race loop (0x470070) runs one simulation step per tick of [0x51080c] (130 Hz timer / 4 = 32.5 Hz) and counts them in
[0x53ed1c]. The controls are sampled in the timer (0x45a060) into a ring of 32 input words (0x510618), one per tick. Test
hooks (`games/nfs2/simtest.c`): scripted keys written `R<seconds>` are applied when the timer samples the tick they belong to,
and `NFSPC_SIMLOG=1` logs the player's car (pointer [0x508a60]; position x, y, z at +0x08 in 16.16, six orientation words at
+0x58) every 100 steps. Script: gas from R6 s, left 14-16 s, right 20-21.5 s, brake 30-32 s with gas released, gas again.

Found: when frames are slower than the steps (3x and 4x before the worker thread: 27 and 13 fps), the game's race loop drops
physics steps by itself (at 4x the car's position at step 313 equals step 312): the race differs from step 277 (3x 4:3) or 310
(3x 16:9). Drawing on a worker thread fixes it: `grBufferSwap` hands the frame over and returns; a frame that starts with a
full clear is dropped when the worker is still busy (frames that build on the last picture wait).

Result after the fix (2026-12-07, one headless run per setting, 66 s each; the run's time limit cut the slower starts one
checkpoint earlier):

| Setting | Checkpoints compared (every 100th step) | Player's car (position and orientation) |
|---|---|---|
| 1x 4:3 (reference), run twice | 0-1600 | the same in both runs |
| 1x 16:9, 2x 4:3, 2x 16:9, 3x 4:3 | 0-1600 | identical to the reference |
| 3x 16:9, 4x 4:3, 4x 16:9 | 0-1500 | identical to the reference |

Before the fix, step by step (`NFSPC_SIMLOG=2`): 2x 16:9 identical; 3x 4:3 differed from step 277, 3x 16:9 from 310, 4x 16:9
from 313.

## 5. Installer

`games/nfs2/game.json` adds NFS II SE to the shared installer: the game is found by the SHA-1 of `NFS2SEA.EXE` at the top level
of the disc or folder (`mac/import_disc.py`, unchanged: it reads the disc's ISO 9660 directly), and `modules` lists
`EACSND.DLL`, which `mac/build_game.sh` checks by SHA-1 and lifts into `gen/mod_eacsnd/` next to the game. Verified: the
importer copies the disc image (`Need for Speed II SE.iso`, 1,543 files) to the same files as the reference extract
(`diff -r` clean) and prints `game=nfs2`.

Unpacked copy: the downloaded "unpacked" NFS II SE folder (read and hashed only, never run) has `nfs2sea.exe` with
SHA-1 `e7e03d8a945607fe825dff3a4571d91100ac3247`, the disc's file with 7 bytes changed: another build of `NFS2SEA.EXE`. Supported since
2026-12-08 as a variant (section 7).

DMG install (2026-12-07): `NFSPC_BUILD_DIR=<scratch> tools/make_dmg.sh` (deps linked from a finished build) made a
6.0 MB DMG; `tests/dmg_no_game_code.sh` passes against the NFS2 and NFS SE game folders (116 files, 2,625 known hashes,
119 code windows from 2 executables). The installer from that DMG, in a throwaway HOME with no dialogs
(`NFSPC_NO_UI=1 NFSPC_IMPORT_ISO=<the disc image> NFSPC_INSTALL_DIR=...`), imported the disc, lifted the game (3,387
functions) and `EACSND.DLL` (13) and assembled `Need for Speed II SE.app` in 51 s, exit 0. The installed app's scripted
race gives the same player's car as the dev build at every checkpoint, Original and 60 fps, 0 fatal. The same installer
built NFS SE from its disc folder.

## 6. The owner's video and the fixes (2026-12-07)

A 357 s screen recording of the owner playing (menus, Proving Grounds, Mediterraneo; host Aspect Ratio Stretch, then
Integer Scale, 4:3; effects FXAA, Sharpen High, Bloom High and Vivid on, then off). What it shows, at seconds into the
recording, and what was done:

| When | Seen | Cause | Now |
|---|---|---|---|
| owner's report | "the d-pad works as Enter": moving down a menu enters sub-menus | DirectInput's default joystick reported the d-pad as buttons 10-13 as well as the arrow keys; NFS II SE's menus take a held joystick button as select. Reproduced with `NFSPC_PAD` (d-pad down held 0.5 s: location > track > track info); a held keyboard arrow does not | `runtime/win32/dinput.c`: the d-pad is the POV hat only, 10 buttons (A B X Y LB RB Back Start, stick presses). Held d-pad down moves one row, up back, A enters, B returns to the main menu (`NFSPC_PAD`: down and up on the main menu, A into player one, down inside it, B back to the main menu; shots before and after). NFS III uses the same default profile; NFS SE reads joysticks through winmm |
| 8-46 | race at 24-36 fps, the 4:3 picture stretched to the window (HUD wide) | CPU rasterizer at 2x 16:9; host Aspect Ratio "Stretch" (the row's first choice read "4:3" while it already keeps a 16:9 picture's shape) | GPU path (section 3c): 60 fps; the row's first choice is "Keep Shape" with a help text that says so; the game's Aspect defaults to 16:9 |
| 84-130 | Mediterraneo at 3x 16:9: 15.7, then 25-29 fps | CPU rasterizer | 3x 16:9 at 60 fps is the default |
| 130-140, 205-225 | 2x 4:3 / 1x at 58-64 fps | | unchanged or better |
| 170-190 | Integer Scale gives a small centred picture | the largest whole multiple of the game's mode that fits | by design; Keep Shape fills the window's height |
| 191-203, 345 | pause screen at 191-203 fps | the game loop draws as fast as it can outside the race loop | menus paced to the display (`glide_pace`) |
| 230-250 | 4x 4:3 at 12-16 fps | CPU rasterizer | 60 fps on the GPU |
| 250-345 | 2x and caves at 45-67 fps with dips to 50 | CPU rasterizer (jungle and caves draw more) | 60 on the GPU |
| 0-8, 50-80 | menus at 50-59 fps, uneven | menu frames dropped by the CPU worker | 112-119 fps on a 120 Hz display, paced |
| 6-7, loads | 0 fps | loading | normal |

**Defaults** (`games/nfs2/render.c`, `fps60.c`): Resolution 3x, Aspect 16:9, Race frame rate 60 fps: the highest setting
that holds 60 fps on the GPU path. Saved settings keep their values. (Since 2026-12-08 the Race frame rate defaults to
Original until the rebuilt 60 / 120 fps has its car log, section 3b.)

**The game's own graphics options** (Options > graphics: car detail F2, brightness F10, view distance F3, horizon F4,
all at their highest by default) need no patch and do not clash with the overlay: brightness is the Glide gamma (6 = 1.5,
steps of 0.1, 2.3 at the top; changing it in the menu calls `grGammaCorrectionValue` at once), which the GPU resolve
applies; the overlay's Brightness/Gamma rows adjust the finished picture on top. Car detail off draws the opponents
simpler (seen in a frozen race picture). Resolution, aspect and frame rate are the overlay's only (the game has none).

**Effects** (one frozen race picture, 3x 16:9, each row changed alone; mean difference to the picture without effects,
0-255): Sharpen Low 0.49 (crisper road, no halos), Sharpen Medium 0.64, FXAA 0.16 (little left to smooth after drawing
at 3x and scaling down), Bloom Low 0.35 (+0.4 brightness), Debanding Low 0.16, Vivid 3.56 and darker (mean brightness
38.8 -> 35.4: its contrast step sinks the night tracks). The defaults keep every effect off (the owner switched them off
in the video): the improvement is the picture itself, 3x supersampled at 16:9 against the original 640 x 480 at 4:3.

**Car log** (the player's car every 100 steps, `NFSPC_SIMLOG=1`): windowed GPU runs at the defaults (3x 16:9, 60 fps) and
at 4x 16:9 120 fps agree with each other and with the simulation at every checkpoint 0-1600; the headless 1x 4:3
reference read step 800 one step early (its reading equals step 799 of a `NFSPC_SIMLOG=2` run; a windowed CPU run reads
the true step 800), the log's moment as in section 4.

**Shared code changed, and the other games checked** (2026-12-07, builds of this branch lifted afresh):
- `runtime/win32/dinput.c` (d-pad as the hat, 10 buttons): NFS III's menus with `NFSPC_PAD`: held d-pad down moves one
  row at a time, up goes back, A opens the entry, B closes it.
- `runtime/glide` (GPU path, `glide_pace`): NFS III draws on the GPU too: Hometown at 4x 16:9 57.0 fps median (CPU
  13.0); car position and hash at every 100th step (0-3700) equal a headless 1x 4:3 reference; menus, HUD, mirror and
  map drawn. NFS III does not set `glide_pace` (its menus are not paced).
- `runtime/host` (scene hook, `host_count_frame`, `NFSPC_FPS_LOG`, the Aspect Ratio label): NFS SE (no Glide) boots,
  races at its Original 33 fps, picture as before, no errors.

## 6b. The owner's second video (2026-12-08)

A 177 s recording of the build of 2026-12-08, full screen on a 16:10 MacBook screen (3456 x 2168). The owner's settings.ini
came from an older install: 2x, 4:3, Aspect Ratio Stretch, Show FPS on, then (in the video) 4x 16:9, FXAA, Sharpening
High, Bloom High, Vivid, later 3x 4:3. Frames at 1 a second plus 4 a second around each settings change; frame times
from the file.

| time (s) | seen | cause | result |
|---|---|---|---|
| 0-33, 118-176 | menus and the 4:3 race wider than they should be (round lights, HUD and car stretched about 20 %) | Aspect Ratio Stretch on a 16:10 screen. At 44-47 the owner tried Integer Scale (large bars) and went back to Stretch: no choice filled a 16:10 screen without bars or distortion (16:9 leaves bars above and below) | Aspect gains **16:10** (`games/nfs2/render.c`): the race is drawn 1.6:1 (768 x 480 at 1x; the same Hor+ shift as 16:9, the same vertical view), so Keep Shape fills a MacBook screen; menus stay 4:3 in the middle. 3x 16:10 in a 1512 x 945 window: no bars (16:9: bars above and below); 4x 16:10 60.0 fps (low 59.0); the car log of 16:9 and 16:10 runs side by side identical at every 100th step to 1600; 16:9 unchanged (the same float for the shift) |
| 48-66, 108-118 | Vivid makes the picture darker | Vivid raised contrast around mid-grey, which darkens the dark half (most of a night race) | Vivid lifts colour only: at the same race moment mean brightness 40.5 -> 37.3 and near-black pixels 17 % -> 29 % before; 39.7 -> 40.5 and 17 % -> 17 % after, colour +28 % |
| 67-176 | hazy, milky picture on the day track with Bloom High | bloom took every channel above 0.55: a bright sky glows over the whole picture | threshold 0.8 (knee 0.15): Outback start, Bloom High, local contrast 6.08 -> 5.55 before, -> 5.88 after; the red start lights keep their colour; night lamps still glow |
| 118-176 | the FPS counter covers the game's RECORD box | Show FPS drew bottom left of the picture; in 4:3 the game's box is there too | fixed by the runtime (2026-12-08): the counter goes into a bar beside or under the picture, else bottom centre of the 4:3 middle. Checked on the merged base in a race, 3x: 16:9 in a 16:9 window, 16:9 and 4:3 in a 16:10 window: bottom centre or the bar under the picture, clear of RECORD and the map |
| 37-176 | race 58.8-61.5 fps, menus 112-120, pause 95-110 | | as measured on the branch; the file's own frame times: median 16.7 ms in races, single missed frames (33 ms) 0.6 a second at most, no longer gaps; the 25-33 s gaps are the loading screen |
| 100 | tree edges blocky at 4x | the game keys its trees with a colour key (0x00ff00) on bilinear textures, as on a Voodoo | not a port bug; a smoother cut-out would change the original look (open) |

Sharpening High and FXAA: same moment, sharper (local contrast +7 %) and slightly softer edges; no halos, kept.

## Remaster rows (shared runtime, 2026-12-08)

Details and proofs: [remaster-runtime.md](remaster-runtime.md). Controls remap, pad hot-unplug and rumble (one 201 ms hit in the test race), Anisotropic Filtering, MSAA, Cut-out Edges
(this game uses the chroma key and the alpha test), and the presets. Skip Intro Movies: NFS II SE uses
the shared row, and its own hook on the movie call does the skip (section 6c): a missing movie file would stop the game
("MOVIE FILE NOT FOUND"), so the file is never opened. Not verified: rumble felt on a real
pad; fps on a quiet machine (4x with every Glide row on: 59.7 mean, 53.7 low at load 33).

## 7. Another build of nfs2sea.exe (2026-12-08)

- `nfs2sea.exe` SHA-1 `e7e03d8a945607fe825dff3a4571d91100ac3247` is the CD's `NFS2SEA.EXE` with 7 bytes changed; one
  change skips the intro movie `titleav.dct` (0x4081e6 `jne` made `jmp`). Same sections, same addresses; all hooks
  unchanged. The lifted C differs only at the changed branches.
- game.json `variants` names it (`exe`, `exe_sha1`); it uses the base hooks, the same `EACSND.DLL` and the same game
  code. The installer picks it by the SHA-1 (`mac/game_variant.py`). The copy's files sit in a `Game Files/` folder with
  dgVoodoo, a different `glide2x.dll` and Windows compatibility databases; none of them is used.
- No intro movie: the scripted race's Esc taps at 2 s and 4 s hit the menu, so the test script leaves them out.
- The owner's copy has its own `FeData/pc/config/config.dat` (other key bindings); test runs used a copy without it.
- Checked (dev build, headless): boots without the movie, scripted race, car log identical to retail at all 17 logged
  steps (2026-12-08, at a normal load). 16:9 (854 x 480 at 1x), 60 fps, and the virtual pad driving (RT, 117 mph) as
  on retail (shots). Later repeats with the Mac at a load average of about 40 (other load) differed from each other
  for both retail and this build: the time-scripted race is not reproducible at that load.

- DMG (2026-12-08, `tools/make_dmg.sh`, 6.0 MB): `tests/dmg_no_game_code.sh` passes against this copy, the Modern
  Patch copy and the CD folders of NFS II SE, NFS III and NFS4 (116 files, 3,650 known hashes, 320 code windows from 5
  executables). Clean install from the owner's folder in a throwaway HOME: exit 0 (25 s with a warm compiler cache);
  the installed app runs the scripted race at 16:9 with 60 fps (17 checkpoints, the same car position at step 1600 as
  the first install).
### Ideas from the other build's folder (NFS II SE)

What that copy's folder adds, against the retail port. Nothing is in the executable but the two changed branches; the
rest is in the Windows compatibility databases (`nfs2sea*.sdb`: shims `CorrectFilePaths`, `EmulateGetDiskFreeSpace`,
`GlobalMemoryStatusLie`, `SingleProcAffinity`, `EmulateCDFS`, `EmulateHeap`, `IgnoreException`, `HardwareAudioMixer`,
`CorrectSoundDeviceId`, `EmulateDirectDrawSync`, `MapMemoryB0000`) and dgVoodoo 1.50 (Glide to DirectX).

| Feature | In the retail port | As our own hook |
|---|---|---|
| Skip the intro movie | no (movie plays; Esc skips it) | yes: a settings row that skips `titleav.dct` (the same branch, 0x4081e6) |
| Windows shims (file paths, disk space, memory size, one CPU core, heap, sound device) | not needed: the runtime answers these calls itself | n/a |
| Glide wrapper (dgVoodoo) | not needed: our Glide layer on the GPU | n/a |

## 6c. The game's race keys as overlay rows, SilentPatch-style checks, movies, intro skip (2026-12-08)

**The race keys** (`games/nfs2/switches.c`, page Race). In a race the timer turns the key table into one action word per
tick (0x45a060: a ring of 32 at 0x510618, bit n = the binding at 0x510700 + 4 n); each step tests a bit against the step
before (0x459e90) and runs that key's handler (0x4702d1..0x470399). Bindings read from a race (`NFSPC_SIMDUMP`): F1 bit
0x0b, F2 0x0a, F3 0x0d, F4 0x0e, F5 0x12, F6 0x13, F7 0x11, F8 0x16, F9 0x15, F10 9 (Right Shift: down). A row shows the
game's value; a change sets the key's bit in the newest tick's word, waits for that step, and repeats until the game has
the chosen value (F3, F5 and F10 step through theirs). F1 is the overlay's own key, so rain had no key on the Mac before.

| row (key) | the game's value | proof in a race |
|---|---|---|
| Rain (F1) | 0x4d3118 | the key: 1 -> 0; the row: rain and its streaks gone in the frozen start picture |
| Car Detail (F2) | 0x510018 (0 high) | key 0 -> 1; row: the opponents drawn simpler (1.6 % of pixels change) |
| View Distance (F3) | 0x50f570 (0 far, 1, 2 near: 500 -> 275 units at 0x50be18) | key 0 -> 1; row Near at step 560 (same place, 157 km/h): the far trees, poles and cars are gone. At the start line nothing changes (the road seen there is nearer than 275) |
| Horizon (F4) | 0x4ec9b8 bit 0 | key 0 -> 1; row: the sky picture gone (black) |
| HUD (F5) | 0x50fde0 / 0x50fdb0: Full, Part, Off | key Full -> Part; row Off: no dashboard, map or RECORD box; Part chosen in the overlay menu (`[switch] HUD Part (F5)`) |
| Rear-View Mirror (F7) | 0x50fe24 | key 1 -> 0; row: the mirror gone |
| Music (F8) | 0x4d3834 | key 1 -> 0; WAV RMS after Sound Effects off: 7,700 with music on, 0 with it off |
| Sound Effects (F9) | 0x4d3835 | key 1 -> 0; WAV RMS 15,000 -> 7,700 (music left) or 0 |
| Game Brightness (F10) | 0x4d2b34, gamma 1.0-2.3 | key 1.5 -> 1.6; row 2.3: mean brightness 43.3 -> 74.3 |

F6 (player 2's HUD, split screen) changes 0x50fde4 and has no row. The game turns rain, HUD, mirror, music and sound effects
on again when a race starts; car detail, view distance and horizon are copied into its options at the race's end
(0x470b9e: config.dat) and stay. Each handler writes only these values (drawing and sound); the car log with the rows
changed could not be compared on this machine today (load 35-70: two plain runs already part at step 300, the old app
too), so that check is still open. Retried on the merged base (2026-12-08, load 70-95) with the throttle held from
before the start: two plain runs still part at step 300 (the start signal: the game's countdown is timed by the clock,
not by steps), so an exact comparison needs a quiet machine. The F-key dumps above (only the predicted values differ)
are the evidence meanwhile.

**SilentPatchNFS90s (MIT; read for the idea, no code taken).**
- Movie thread start race: the stream reader (0x48e40c) makes an auto-reset event (0x48e4c4), starts its thread suspended
  through the game's helper (0x487f50: CreateThread flags 4, ResumeThread), and waits on the event (0x48e4fd); the thread
  (0x48eeb8) signals it first. SilentPatch replaces that handshake. Here a signal sent before anybody waits stays set
  (`runtime/win32/kernel32.c`, waitable_signal), and a new thread runs only when the creator gives up the guest lock, so
  the wake-up cannot be lost. 30 starts of the intro movie (three at a time, load about 40): all 30 returned. Not a bug
  here; nothing changed.
- Pads with more than 15 buttons: while listing the pad's buttons (0x4203d5) the game builds a bit mask that other code
  uses as a count; 16 or more buttons break the mappings. Our DirectInput pad always has 10 buttons
  (`runtime/win32/dinput.c`, JOY_BUTTONS), so the mask is 1023 and the game's own Controls > Setup maps the pad (section 2).
  Cannot happen here; nothing changed.

**Movies.** All 15 `.DCT` movies (304 x 224, 15 fps, EA ADPCM) play to the end at their own length, against ffmpeg's
decode of the same files: intro 117.35 s (117.40), demos 28.25-28.97 s (28.13-29.00), the 11 car movies within 0.3 s.
Windowed on the GPU every picture is shown (intro 1,762 of 1,761 frames; McLaren 573/572, F50 638/636, GT1 417/415);
headless runs draw on the CPU and drop pictures under load, the length stays right. Scaling: the game draws a movie 2x in
its 640 x 480 frame (608 x 448, centred); at 3x that is 1824 x 1344, exactly 6 x 304 x 224, 4:3 in the middle in 16:9
(`fmv_shots`). The car showcase entry is greyed in this build's player menu; the car movies were played through the same
player with `NFSPC_TEST_MOVIES`. Each movie's time is logged (`[nfs2] movie ...`).

**Skip Intro Movies: On** (the shared Display row, settings.ini `skip_intro`, `NFSPC_SKIP_INTRO=1`; applies at the next
start; until 2026-12-08 NFS II had its own "Intro Movie" row, merged into the shared one so there is one row in every
game). The other build of `nfs2sea.exe` never plays the intro: it is built with `NFS2_NO_INTRO` and has no row. The front end's first run
plays `titleav.dct` (0x4081e8..0x4081f7: free the menu music's buffer, play, make it again); the hook on the movie player
(0x422830) returns at once for that file only. With Skip the main menu is up 8 s after start, no key pressed (Play: after
the 117 s movie). The demos and car movies are not touched. The third-party "unpacked" copy made the same skip by changing
the branch at 0x4081e6 (RESEARCH-nfs2.md); ours is our own hook, no bytes taken.

## 6d. Missing terrain on the left (play-test 2026-12-08)

The owner's picture: 4x 16:10, Original, Mediterraneo lap 1 at 1:39.5-1:40.0, View Distance (F3) set to Middle; sky
between a near hillside and a farther hill on the left, inside the 4:3 part of the picture.

- Wide or not: a frozen race picture (`NFSPC_TEST_FREEZE=400`, 1x, no input, Mediterraneo's start) at 4:3 and at 16:10:
  the 16:10 picture's middle 640 columns equal the 4:3 picture except the race clock's digits and one raindrop. The 16:10
  widening (section 3) changes neither what is culled nor where it is drawn inside the 4:3 part.
- Far or Middle (`NFSPC_TEST_SWITCH="1:view=0|1"`): at Middle the buildings at the end of the street are not drawn (the
  game's distance cull, 0x444ad0, scaled by [0x50f570] with the factors at 0x4d3a60).

So the gap is the game's own View Distance, not the port: the owner's picture was taken at Middle. Not verified at the
owner's exact place (1:39.5 into lap 1 is out of reach of the scripted drive); the check there is View Distance Far.
No "draw farther" row: more than Far would need the game's track-section buffers checked, and nothing shows it is safe.

## 6e. Check of the 2026-12-09/10 fixes of the other games (2026-12-10)

Fixes found in NFS SE, NFS III and Porsche Unleashed, checked here (the CD's `NFS2SEA.EXE`, headless, 1x, the
scripted race frozen at step 1000). Nothing needed a change.

- Nested 2D wrappers (NFS III: an inner wrapper turned the 16:9 shift back on). Here the only wrapper is the start
  lights (0x479de0); in the lifted code it calls no other hooked function (two direct callees, read in the lifted other build; its 4 indirect calls
  are Glide's), and 2D is never shifted (1/w = 1). The projection (0x431e20) sets the shift for each view. The HUD
  top bar at 16:9 and 16:10 equals the 4:3 one moved by EXT (mean difference 0.00).
- Gauge needles (NFS III): the speedometer is a bar and digits, no needle; nothing to scale.
- View Distance (NFS III: Far by default): F3 defaults to Far, the game's highest (section 6c).
- Screen-space cull limits (NFS SE at 2x-4x): the game always draws in 640 x 480 units (`grSstWinOpen 640 x 480`;
  the Resolution row scales in the Glide layer), so a pixel literal in the game sees the same numbers at every scale.
  The 16:9 band right of x 640 shows the fence, trees, lamps and sparks (section 6d: the 16:10 middle equals 4:3).
- Pad in the pause menu (Porsche Unleashed needed a pointer): the pause menu is driven by keys; the virtual pad's
  Start opens it and the d-pad moves its selection (`NFSPC_PAD`, shots). Car log at 4:3, 16:9 and 16:10: identical.

## Environment variables (tests)

`NFSPC_SCALE=1..4`, `NFSPC_WIDE=0|1|2` (4:3, 16:9, 16:10), `NFSPC_GLIDE_STATS=1` (frames and drawing time every 2 s; on the GPU: frames,
recording time, triangles, draws and uploads), `NFSPC_GLIDE_CPU=1` (the CPU rasterizer in a window), `NFSPC_FPS_LOG=1`
(the frame rate twice a second), `NFSPC_GLIDE_TRACE=1|2|3`,
`NFSPC_LOCK_STATS=1` (lock hand-overs per thread), `NFSPC_SIMLOG=1|2` (the car every 100 steps / every step),
`NFSPC_SIMDUMP=<steps>` (the game's data and heap at those steps), `NFSPC_KEYS` with `R<seconds>` race-timed keys,
`NFSPC_TEST_FREEZE=<step>` (the game thread stops at that race step: a still picture for comparing settings rows),
`NFSPC_FPS60=0|1|2` and `NFSPC_FPS60_TRACE=1|2`, `_ALPHA`, `_NOCAM`, `_NOCARS`, `_CHECK=1|2` (fps60.c),
`NFSPC_PAUSE_TRACE=1` (the camera of each race picture with the half-step count), `NFSPC_TIMER_TRACE=1`
(timer callbacks: lateness and rate), `NFSPC_TEST_SWITCH="<race s>:<row>=<choice>;..."` (the Race rows: rain detail view
horizon hud mirror music sfx brightness), `NFSPC_SKIP_INTRO=1`, `NFSPC_TEST_MOVIES="<file>,..."` (played in the intro's place).

## Not done / not verified

- On the CPU rasterizer (`NFSPC_GLIDE_CPU=1`) 3x and 4x draw at about 28-47 and 16-27 fps; the GPU path holds 60 at
  1x-3x and 57-59 at 4x 16:9 (section 3c). `NFSPC_SHOT` saves the CPU frame: use `NFSPC_OVERLAY_SHOT` for GPU frames.
- The car log with the Race rows changed (section 6c): open until a quiet machine.
- The car log at 60 and 120 fps with the 2026-12-08 design (section 3b): open until a quiet machine; Original is the
  default until then.
- Missing terrain at the owner's place with View Distance Far (section 6d).
- Network, serial and modem play; force feedback; the PowerVR (`sgl.dll`) path; the software build `NFS2SEN.EXE`.
- The whole championship mode was not played.
- Settings rows: all proven in a race ([settings-audit-nfs2.md](settings-audit-nfs2.md)); not on an external display.
