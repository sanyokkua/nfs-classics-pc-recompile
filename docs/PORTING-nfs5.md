# Need for Speed: Porsche Unleashed (PC): port log

The 3Dfx path of NFS Porsche Unleashed (EA's THRASH renderer `voodoo2z.dll` over Glide 3) as a native Mac app by
static recompilation, on this repo's own x86 lifter and Win32 runtime, with Glide drawn on the GPU (or on the CPU
headless). Model: `games/nfs4`. Measured on an M1 Pro; unverified items say so. Dossier:
[RESEARCH-nfs5.md](RESEARCH-nfs5.md) (identity, hashes, engine, references, decision).

## Sources (pinned)

| What | Where |
|---|---|
| Lifter | own: `recomp/pe.py`, `recomp/x86scan.py`, `recomp/x86lift.py` |
| Runtime | own: `runtime/x86`, `runtime/win32`, `runtime/glide` (Glide 3 front end of the NFS4 port), `runtime/host` |
| Game | `games/nfs5/game.json`: the build the installer takes (below) |

## The build the installer takes (game.json)

| Build | Executable (SHA-1) | How | Hooks |
|---|---|---|---|
| 3.5, no copy protection | `Porsche.exe` `2dc8a38a…` | lifted as it is | `hooks.txt` |

Any other `Porsche.exe` is refused with exit 5 and the SHA-1 it found (installer: "This copy of the game is not
supported …"). The CD's executable is copy-protected (`PORSCHE.ICD`, 1.0 on the disc and 3.5 after EA's patch); the port
supports the unprotected executable listed in the README. A copy that has only a copy-protected `PORSCHE.ICD` is refused
with exit 7 and the message "This copy's game program has copy protection …" (`game.json` `protected_exes`: recognised
by SHA-1 only to refuse it). The disc image may still be given for the data an installed game leaves on it (section 7).
The renderer is `Drivers\voodoo2z.dll` in an installed game (SHA-1 `1d318694…`).

## 1. Boot (2026-12-09)

| Symptom | Cause | Fix |
|---|---|---|
| jump tables of MSVC 6 `memcpy` not found | `jmp [ecx*4 + table - 4]` (index 1..3) and `jmp [ecx*4 + end]` with ecx -4..-1 | `x86scan.py` reads both forms |
| updater, voice capture, `gimme.dll` | `mrbupd.dll` calls, `dsound.dll` #6, `gimme.dll!ConvertFile` | `stubs.c`: no update, no capture device, not converted |
| saved profiles not listed | `FindFirstFileA` saw only the save folder | lists the save folder and the same folder in the game folder |
| `GetUserNameA`, `CreateSemaphoreA`, `ReleaseSemaphore` | Win32 calls of the CD's 1.0 build (not supported since 2026-12-09) | `win9x_more.c` ("Player"), `kernel32.c` (counting semaphore) |

## 2. Menus

- The menus are mouse-driven (hover and click; `.lay` layouts); keys type names. Test aid: `NFSPC_KEYS` steps
  `t:m:x:y:button:down` click at 640x480 coordinates (`runtime/host/host.cpp`).
- Popups (create player, name entry) were invisible: drawn at 16-bit depth 65536 with LEQUAL against the 65535 clear.
  The Voodoo clamps the iterated z to 0..65535 before and after the depth bias (MAME does the same). Fix in
  `glide_raster.c` and `glide_tri.frag`.
- The window got none of the activation messages Windows sends when a window is shown: `user32.c` posts
  `WM_ACTIVATEAPP`, `WM_ACTIVATE`, `WM_SETFOCUS` once, at `ShowWindow` or at `CreateWindowExA` with `WS_VISIBLE`.
- Intro movies (`earts-av.mad`, `inPC-av.mad`): Skip Intro Movies works (`nfs5.c`).
- An installed game reads `FEData\Movies\*.mad`, `GameData\Music\ZZZYMUS.VIV` and `FEData\Chron\*.fsh` from the CD; the
  port reads them from the game folder. A folder copied from an installation lacks them: section 7.

## 3. Race

- `fxam` (x87 classify) at 0x5a4d44 on the way into a race: lifter and `x87.h`.
- `lock` prefix on read-modify-write instructions: dropped (one guest thread runs at a time).
- Quick race (Côte d'Azur, 356 A, 4 opponents) loads and drives with the HUD, from the 3.5 exe (headless shots).

## 4. Determinism gate (headless)

- Randomness: `srand(time)` at 0x418100 (time from `GetLocalTime`), and `GetTickCount` read at 0x4ae723, 0x4ae746,
  0x48fd97 (opponents). Test aids: `NFSPC_TEST_CLOCK=<unix seconds>` (GetLocalTime), `NFSPC_TEST_TICK_CALLERS=<hex
  return addresses>` (GetTickCount fixed for those callers).
- `simtest.c`: ticks counted at the world tick 0x4a45d0 (64 a second); `NFSPC_TEST_FREEZE=<tick>` stops the world;
  `NFSPC_SIMLOG` logs an FNV hash of a memory range.
- Two scripted races (same keys, freeze at tick 1,700): same opponents, same picture except 89 pixels in one area
  (x 50-279, y 171-404; cause not found, maybe particles). Load average 3.38→5.11 and 5.11→3.31. Without the test aids
  the opponents and the whole picture differ (294k pixels).
- Re-run on 2026-12-09 at the first merged build: 6,118 pixels differed at the freeze and the race step counter was one
  off at world tick 448 (225 vs 224): the step/tick pairing followed host frame timing.
- Bit-exact gate (2026-12-09, `simtest.c`), what was not repeatable and why:
  - Frame timing. Each race frame runs the steps up to the step target (D_TARGET, from the 16 Hz control samples and a
    clock comparison) and the timer thread ticks on its own, so how many ticks fall between frames follows the host.
    `NFSPC_TEST_LOCKSTEP=<n>`: the timer thread runs n ticks per race frame, at the frame's top (0x4b0fa0 called from
    0x41540e), while the frame waits for them (strict alternation: a frame allows n more ticks and waits until they
    have run to their end).
  - Clock phase. Runs reached the race at any phase of the clocks (D_CLOCK [+0]/[+4]/[+8]): from the race function's
    entry (0x4152e0) the clocks run on until the tick before a sample (clock modulo 4 = 3), then wait for the first
    frame. Aligning at the first step was too late: frame 1 read the clock one step off (a target one higher).
  - Randomness. The opponents' liveries (rand() % 8 at 0x4eedb1) and other set-up values come from the C library's
    rand (0x5a17c9, per thread), whose state depends on the menu particles drawn before. `NFSPC_TEST_SEED=<n>`: the
    game thread's rand() from the race's first car set-up (0x4eeda0) to the race load's srand(time) (return 0x418105)
    gives the MSVC sequence from seed n instead (24 numbers in a quick race).
  - The hash. `NFSPC_SIMLOG` now hashes each car's position (+0x330) and orientation (+0x364) through the car table
    0x628cdc (5 cars in a quick race) unless `NFSPC_SIMLOG_RANGE` is given. A data range (0x614000-0x618000) tried first
    was not repeatable even with identical pictures.
- Gate result (3.5, `NFSPC_TEST_LOCKSTEP=4 NFSPC_TEST_SEED=1`, freeze at tick 1,700, 5 pairs of scripted quick races,
  each run alone): 4 of 5 pairs at first identical in every logged hash (27 lines, tick 0-1664; tick 1664 = step 833,
  hash 984585e8 in every run of every pair) and in every pixel of the frozen picture (0 of 2,764,800). Pair 3's second
  run never reached the race (menu clicks lost at load average 116, caused by parallel runs); re-run alone: identical
  (hash 984585e8 at tick 1664, 0 pixels). 5/5.
- Without the test aids the race is still timed by the host (as on Windows): the gate is a test mode, not a change to
  the game.

## 5. Features (2026-12-09)

- Resolution 1-4x and Aspect 4:3 / 16:10 / 16:9 (default 16:9): `render.c`. Hor+ through the camera perspective
  (0x5391b0): x scale divided by the widening, the horizontal visibility plane opened, and the Glide layer stretching
  perspective vertices back about the game's centre (`glide_set_x_scale`, new). Same race moment at 4:3 and 16:9: more
  road at the sides, same vertical view, HUD in the middle 640 x 480. Rear-view mirror at 16:9: centred, fills its frame.
  The game's own screen size 1024 x 768 keeps working (HUD drawn smaller).
- The game's Graphics > wide screen is a letterbox (640 x 336 view). Under the port's wide Aspect it drew bars and a
  second set of gauges at the sides: its flag 0x657d5c is held at 0 from the race set-up (0x413cf0) on while Aspect is
  not 4:3. Found by dumping the data section at race tick 128 with the option off and on (`NFSPC_TEST_DUMP`).
- Gamepad: the joystick is only polled when the player's controller is Gamepad (Options > Controllers > default
  controller). Its defaults (joystick Y accelerate/brake, X steer, buttons 1/3/4/6/8/9) become RT/LT, left stick, A, X,
  Back, Y, RB, LB through `dinput_joy_profile`; B and Start are Esc. RT held: about 50 km/h at 0:08 (shot).
- Settings audit: [settings-audit-nfs5.md](settings-audit-nfs5.md).
- Race frame rate Original / 60 / 120 (`fps60.c`, Graphics > Race frame rate, `race_fps`; off by default). The race
  moves its cars and camera 32 times a second (D_STEP 0x606ac4; the frame loop redraws the same step until the next).
  At 60/120 the step's own picture (0x4689c0) is drawn hidden, then 2 or 4 pictures over the step with
  the transforms between the last two steps (one step, 31 ms, of delay):
  - cars: every rotation (slerp) and every position within 8 units of the car (linear) in each record of the car
    table 0x628cdc (0x1244 bytes); records saved and put back whole after each picture;
  - camera: the main view ([[0x628140] + 4]: position +0x34, rotation +0x40 and the derived copies +0x64 .. +0x10c).
    The picture sets that view from its camera at 0x4611a0 (cdecl, argument view + 0x2c) before it
    draws, so the blend is written there (a blend written before the picture was overwritten: found with
    `NFSPC_FPS60_CHECK`);
  - cuts: the camera mode word (0x627e80 + 0xbc, the C key), a camera move of more than 20 units or 60 degrees, or a
    change of more than 3 units of its offset from the player's car: that step's own picture is shown;
  - pause: steps standing for more than 3 step lengths (the pause menu) give the game's own pictures until they move;
  - the picture swaps at its end (measured: swap 2.717 ms into a 2.720 ms call), so hiding is per call.
  NFS4's write-back of every changed page after each picture is not used: it crashed the game (a divide by zero at
  0x59ef60 in the step's own picture, 3 of 4 runs at 60 fps). The game's pool allocator (0x59eeb0) takes 0x1000-byte
  pages from the runtime heap during a picture; written back, its lists no longer matched the heap. Without it no
  crash in any later run; what a picture writes outside the cars and the view stays, as when the game itself redraws a
  step (it does at Original, as fast as it can).
  Checked 2026-12-09, headless (CPU raster, `NFSPC_FPS60_FORCE=1 NFSPC_FPS60_CHECK=1`), scripted quick race: Esc at
  race second 20, "continue" clicked about 30 s later. Per 100 steps (log): 60 fps 87-95 steps blended, 1.7-1.9
  pictures a step; 120 fps 77-80 blended, 2.9-3.2 pictures a step (the rest: frames that covered more than 4 steps on
  the slow CPU path, shown as the game draws them); 0 pictures dropped by the triangle check, no car record left
  changed after a picture, 70-175 blended items a step (5 cars). In every run the pause menu was drawn (shots at 145 s),
  the race resumed and blending started again (log lines after "step 64x stands", race shots at 185/198 s).
  Build: 3.5 at 60 and 120: each passed as above.
  The countdown's crosshair lines are the game's own (the same in an Original shot). Not seen: smoothness on a real
  60/120 Hz screen (GPU path), split screen, the in-car and other camera modes beyond one cut per race start.
- Not built: a menu cursor for the pad, choosing Gamepad automatically.

## 6. Installer (2026-12-09, dev DMG, throwaway HOME, `NFSPC_NO_UI=1`)

| Source | Build found | Result |
|---|---|---|
| an installed 3.5 folder (`Porsche.exe` without copy protection) | 3.5 | installed in 38 s; the app races |
| a folder with an unknown `Porsche.exe` | none | refused: "This copy of the game is not supported …" with the SHA-1 in the log |

Since 2026-12-09 a copy with only a copy-protected `PORSCHE.ICD` is refused (exit 7); checked by
`tests/import_disc_test.py` with a made-up game, not re-run with the real disc image.

## 7. A game folder without the CD's data (2026-12-09)

An installed game leaves three sets on the CD (compared file by file, the disc image against the owner's installed
folder): `FEData/Movies` (12 movies, 127 MB), `GameData/Music/ZZZYMUS.VIV` (the music, 112 MB) and `FEData/Chron`
(182 Porsche Chronicle pictures, 27 MB). They are `game.json` `cd_data`.

What the game does without them (3.5 `Porsche.exe`, headless, `NFSPC_TRACE_API=1`): every open of them fails
(`CreateFileA` ... fd -1) and the game goes on. The intro movies are skipped (menu at about 8 s), the menu's movie ring is
black, no music plays (menu audio RMS about 850, only effects, against 2,500-3,000 with the music), the Porsche Chronicle
shows empty picture tiles, and a quick race loads and drives. No crash, no hang. The runtime needs no change.

Installer (`mac/import_disc.py`, `installer/install.sh`):
- A game folder may hold the game one or two folder levels down (`NFS_5/Game Files`): before, the folder the owner keeps
  (`NFS_5`) was refused with "not one of the games" (exit 4). Generic, for every game.
- After the copy, what of `cd_data` the folder lacks is printed as `missing=...` (a folder with only `vssver.scc` counts as
  empty). The installer then says which parts are missing, that the game reads them from its CD, and offers "Choose disc
  image" or "Continue without". `--cd <image>` (`NFSPC_IMPORT_CD` for tests) checks that the image is a disc of the same
  game (any build), before anything is copied (exit 6 otherwise), and copies only the missing files into the folder's own
  spelling. The folder's build stays the one installed (3.5 `Porsche.exe`); the disc's copy-protected program is
  never used. The last
  progress line names what is still missing.
- `tests/import_disc_test.py`: a made-up game in a subfolder, the missing list, the fill from an ISO made with `hdiutil
  makehybrid`, a wrong disc refused before copying.

Checked 2026-12-09 (dev DMG, `tests/dmg_no_game_code.sh` PASS, Apple M1 Pro, each in a throwaway HOME,
`NFSPC_NO_UI=1`; then the installed app headless, a fresh save folder per run):

| Source | Install | Intro (40 s run) | Scripted quick race (130 s run) |
|---|---|---|---|
| the folder `NFS_5` only | 67 s; "the game is in Game Files"; "without the movies, the music, the Porsche Chronicle pictures" | no movies, menu at about 8 s, silent | the folder's saved player (Continue), Côte d'Azur, race clock 0:15.8 at the end, HUD and 4 opponents |
| the folder and the disc image | 64 s; "266 MB from the disc image"; nothing missing; still the 3.5 build | EA movie, sound from 0 s, menu music | the folder's player, race clock 0:15.9 |
| the folder and the High Stakes disc | refused at once: "That disc image is not a disc of this game" (exit 6), nothing copied | | |

Found on the way, not fixed: in a copy of the owner's installed folder, "create player" ends in "there was an error
trying to create that player"; with that folder's `SaveData` (its own players OGD and XXDefXX) taken away it works. The
copy's players can be continued. Cause not found; not related to the CD's data.

## Not verified / open

- Saving: profiles are written (log "Saving for TEST"); loading them back in a new start is not tested.
- The genuine CD check was passed in the runtime only with the disc's files in the game folder.
- The installer's two dialogs for the missing CD data were checked only as compiled AppleScript (`osacompile`), not
  clicked; the flow behind them was run with `NFSPC_IMPORT_CD`.
- Creating a player in a copy of the owner's installed folder fails (section 7).
- The front end runs unthrottled headless (about 250 pictures a second).
