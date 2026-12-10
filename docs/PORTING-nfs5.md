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
- Built in section 9: a pad pointer for the menus, the pad's controls once per player.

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

## 8. Owner's play-test: race start, sound, input, smoothness (2026-12-09)

Report: from the owner's install (3.5 folder plus the disc image for movies and music) a race could not be started, the
sound had an echo and pieces repeating in a loop, input answered late, and the picture was not smooth with a high fps
counter. Checked in a throwaway HOME with a copy of the owner's saves; dev DMG, M1 Pro, 120 Hz screen.

### Race start: crash at 1600 x 1200

- Cause: the owner's player had Screen Size 1600 x 1200. The Glide layer's LFB buffer was a fixed 2048 bytes x 1024
  rows (2 MB); at 1600 x 1200 a row is 3200 bytes and there are 1200 rows. `grLfbUnlock` read past the buffer when
  the race's loading screen was written through the LFB: EXC_BAD_ACCESS, the app quit as the race began.
- Fix (`runtime/glide/glide.c`): the buffer is sized for the mode (stride 2048 bytes up to 1024 pixels wide, else
  4096; at least 1024 rows) and grown when the game opens a larger mode. Sizes up to 1024 wide keep the old layout.
- Evidence: with the owner's saves the race starts and drives at 1600 x 1200, windowed and headless (race shots); at
  640 x 480 it is unchanged. At 1600 x 1200 the HUD and loading screen are drawn at native pixels (the game's look).

### Sound: echo and repeating pieces

- How the game plays sound: its own mixer thread (0x58f880) streams into one looping DirectSound buffer (51200 bytes,
  32 kHz stereo 16-bit, 400 ms), woken by one-shot `timeSetEvent` (6-9 ms) and events. Each wake it writes 1280-byte
  blocks up to about 20 ms past the write cursor.
- Cause: the port mixed in the audio device's period, 1024 frames (23 ms) at a time, with the write cursor 10 ms ahead
  of the play cursor. One pull could take the play position past what the game had written: the last lap of the ring
  (400 ms old) was played again. Measured with `NFSPC_AUDIO_LOG=1` (how far the game's writes reach past the play
  cursor, and stale frames played): before, the lead fell to about 6 ms with 23 ms pulls, and runs played 536 to 2153 stale
  frames in menus and races.
- Fix: the host asks SDL for 256-frame periods (5.8 ms; `runtime/host/host.cpp`), and the DirectSound write cursor is
  one device period plus 15 ms ahead of the play cursor (`runtime/win32/dsound.c`), so the game writes far enough
  ahead for any period the device gives.
- After: device 256 frames, about 173 callbacks a second, longest gap 10.7 ms; in races the lead stays 16-28 ms and no
  stale frame is played (also with the owner's 1600 x 1200 player). Left: a few stale frames at loading moments, where
  the game's own sound thread stops for 40-60 ms (start-up, menu loads, race load).

### Input latency

- Measured with `NFSPC_LATENCY_PROBE=627f3c` (the camera mode word, 0x627e80 + 0xbc) and the C key in a race: the time
  from the key to the first picture the game draws with the new camera, and to that picture reaching the screen.
- Main (0.1.1 plus the probes) and the fixed build, 2 windowed runs each, 7 presses a run (the first press of a run,
  during the race start, left out): the game's answer 24.4 ms on average (12.6-39.7) before, 27.0 ms (8.5-41.2)
  after; handed to the screen 29.7 ms (15.0-41.9) before, 32.5 ms (9.8-49.1) after, plus up to one refresh. The same
  within the spread: the port adds no long delay. The likely cause of the reported delay is the sound: with the echo,
  part of what was heard was the 400 ms old lap of the ring (not proven).
- The 3 s with no picture after "continue" at the start is the game's CPU benchmark (0x5560b0 counts `idiv` loops over
  5 timer intervals); the original game does the same. Menu taps of 4 ms register.

### Smoothness

- The race steps (D_STEP 0x606ac4) change about 64 times a second, not 32 as section 5 said (`NFSPC_STEP_ADDR`).
- `NFSPC_STEP_ADDR=606ac4` logs which steps reach the screen: about 61 of 64 steps a second are shown, 16-17 ms apart
  on average (sd 6-7 ms), 3-11 steps every 2 s never shown, and a gap over 40 ms (40-53 ms) a few times a minute. The
  game draws about 100 pictures a second (several per step), the host shows about 77 fresh ones on a 120 Hz screen.
  The Glide layer waits about 1 ms per 2 s in `grBufferSwap` and `grLfbLock` (`NFSPC_GLIDE_STATS`).
- Main and the fixed build, same runs: 59.5 and 60.2 steps a second on screen, 4.8 and 4.0 never shown, sd 7.1 and
  6.8 ms: unchanged by the fixes.
- Not fixed: the beat between the game's 64 steps, its ~100 pictures and the 120 Hz screen gives uneven step spacing.
  A change of the guest lock's poll clock was tried and gave no measurable gain (reverted).

### Other games (runtime check, 2026-12-09)

- nfs1-nfs4 installed from the dev DMG (nfs4 from the Modern Patch folder plus its disc image), 70 s headless and
  30 s windowed each, menus: 256-frame device, about 173 callbacks a second, longest gap 10.8-12.5 ms. NFS II SE, III
  and High Stakes stream through EACSND (one 163840-byte buffer, 22 kHz, 1.86 s) and write about 375 ms ahead of the
  play cursor: 0 stale frames; the write-cursor change does not touch them. NFS SE plays through `waveOut`. The LFB
  change keeps the old layout up to 1024 pixels wide; High Stakes runs its races at 640 x 480. Races of nfs1-nfs4
  were not driven in this check.
- High Stakes does not have Porsche Unleashed's problem: its stream is written far ahead.
- Headless runs at 1600 x 1200 (CPU raster, a test path) still play stale sound: the slow raster starves the game's
  sound thread.

### Clean install (2026-12-09)

- Dev DMG (`dmg_no_game_code` PASS), throwaway HOME, the owner's sources (3.5 folder plus the disc image): installed in
  48 s; with a copy of the owner's saves the race starts at 1600 x 1200, headless (shot) and windowed.

### Car simulation

- Main and the fixed build, 2 headless runs each with the section 4 test aids: all four give
  `[sim] tick 1664 (step 833): hash 8bb23b16 of the cars`.

## 9. Second play-test: menu sound looping, gamepad (2026-12-10)

Report: after clicking menu buttons the click sound repeated in a loop; the pad opened the port's settings menu but
did not control the game (menus, races). Two phone recordings with sound.

### Menu sound looping

- Recordings: the audio's autocorrelation has its peak at 400-402 ms (and 800 ms) in the looping parts (main menu,
  and once in a race), the length of the game's sound ring. The game had stopped filling the ring and the old lap
  (the last clicks) played again.
- Cause: the game's mixer thread (0x58f880) loops: EnterCriticalSection 0x6b1800, fill (0x58f8f0), Leave, `Sleep`
  of byte 0x6b48e1 ms. The fill reads only the write cursor (`GetCurrentPosition(buf, NULL, &write)`) and fills from
  its last end to write + dword 0x6ad790. Two modes (`NFSPC_WATCH`): 32 kHz, 51200-byte ring, sleep 8 ms, 5 ms past
  the write cursor; while the front end loads, 16 kHz, 25600-byte ring, sleep 50 ms, 5 ms past. With the write cursor
  21 ms ahead of the play cursor, each 50 ms sleep let the play cursor pass the written end: about 1860-4200 stale
  frames a second in the 16 kHz phase (`NFSPC_AUDIO_LOG`). The trace shows each fill starting behind the play cursor.
  A critical-section stall was ruled out (no wait over 5 ms on any critical section).
- Fix: a game can tell the runtime its wait between fills (`dsound_fill_interval_ms`, `runtime/win32/dsound.c`); the
  write cursor is that much further ahead (at most half the buffer). Porsche Unleashed returns its own sleep byte
  (`games/nfs5/nfs5.c`): the write cursor is about 29 ms ahead at 32 kHz and 71 ms at 16 kHz. Microsoft documents
  the write cursor as typically about 15 ms ahead; the game's 50 ms sleep needs more than that, so the lead follows the
  game's own wait instead of a fixed value.
- Evidence (windowed, owner's saves): 16 kHz phase, main 4200 stale frames a second, fixed 0; races and menus at
  32 kHz 0, except a few ms of stale sound when the game's sound thread pauses at loads (up to about 80 ms, seen once
  in a race: 142 frames). The 16 kHz phase in these runs lasted about 2 s; how long it lasted in the owner's play is
  not known.

### Gamepad

- Menus: the game's menus take only the mouse (window messages). New `host_pad_pointer(active)`: while the game says
  so, the left stick (speed by deflection, full: the screen's width a second) and the d-pad move the game's pointer and
  A is the left button; Porsche Unleashed turns it on outside races. Checked headless with the test pad: the pointer
  moves to "continue", A opens the main menu.
- Races: the game reads the joystick only when the player's controls are on it. In Options > Controllers, picking
  default controller Gamepad changes nothing by itself; "reset defaults" then puts the joystick on every control
  (shots of the page before and after). Fresh player and the owner's player: Keyboard (no joystick reads in a race).
  After both steps (test pad): RT held, about 90 km/h in 3rd gear at 0:22 (shot). The port's help row and the README
  named only the first step; both now name both.
- The owner's log shows the PS4 controller found at start, so the game was offered the joystick.
- Owner's decision (2026-12-10): switch each player to the pad once. Where the controls live: not in a separate file;
  the player's save (`<slot><name>.sav`) holds them and the game writes it when it quits (a run that quit through the
  game's exit kept the joystick bindings in the next run). An input variable's binding (+0x14) is kind 3 for a key
  (accelerate: scan code 0x48), kind 1 for a joystick (device, axis 1, direction -1). The Controllers page lists one
  device with the test pad (0x51f050 = 1, a joystick by 0x51f080); "reset defaults" is 0x511f50 ->
  0x51d1d0(0x51f230(index)).
- `games/nfs5/padsetup.c`: the hook on the player's save load (0x4de9b0, cdecl name and slot flag) notes the player;
  on the next menu frame (the variables are not there during the load) it checks a listed joystick and accelerate's
  kind, writes the save name to `player/pad_switched.txt` and calls 0x51d1d0 with the joystick. "XXDefXX" (the game's
  default) is skipped. Checked: fresh player (switched, joystick on the page, RT drives about 100 km/h at 0:22);
  quit and start again (save keeps the joystick, no second switch); player already in the file (keyboard kept); no
  pad (nothing); a copy of the owner's saves (`1KKK` switched once). Car log unchanged (22d31f9b, 2 runs).

### Other games and the car simulation

- nfs1-nfs4 from the branch's dev DMG, 30 s windowed each: 256-frame device, longest callback gap 10.7-13.1 ms, 0
  stale frames (nfs2-nfs4 streams); the test pad's d-pad down and A give the keys Down and Enter in every game. They do
  not set `dsound_fill_interval_ms` or the pad pointer, so their write cursor and menus are as before.
- Car simulation (section 4 aids, same HOME and player): main and the branch, 2 runs each, all
  `[sim] tick 1664 (step 833): hash 22d31f9b of the cars`.

## 10. Third play-test: sound loop again, intro movies, pause menu pad, pad marker (2026-12-10)

Report (phone recording with sound, dev DMG of section 9): the menu click sound still repeated; the intro movies were
choppy with broken sound; the pad did nothing in a race's pause menu. Review of the marker in `pad_switched.txt`.

### Sound loop: an old sound buffer kept playing

- Recording: a 400 ms loop (envelope autocorrelation r about 0.7) while the race loads (60-66 s) and in the race's
  pause menu (124-134 s). Reproduced in a real-time windowed run with a copy of the owner's saves (headless runs did
  not show it): `NFSPC_WAV` (now recorded before the volume, so a muted run records) held one identical 400 ms block
  (same rms each second) through the race load and the whole pause.
- What the game wrote: `NFSPC_AUDIO_LOG=2` (new: bytes the game changed in each Lock and how many are not zero, once a
  second, and every buffer the mixer plays). In the race load and the pause the game writes only zeros into its ring,
  yet the output looped. The buffer list showed three looping buffers: the game releases its DirectSound object
  (`IDirectSound::Release`) to start its sound again at another rate (32 kHz, 16 kHz, 32 kHz) without releasing its
  buffer. The runtime kept such a buffer playing; the 16 kHz one (400 ms) repeated its last content under everything
  after it: the menu clicks and the race-load and pause loops. On Windows the last Release of the DirectSound object
  ends its buffers.
- Fix (`runtime/win32/dsound.c`): each buffer knows its DirectSound object; that object's last Release stops its
  buffers and takes them out of the mix.
- Evidence: same steps, same saves: after the fix one buffer is mixed, the race load and the pause are silent in the
  capture (no 400 ms repeat); before, the identical block repeated for 5 s and 13 s.
- Section 9's fill-interval lead is still right for the 16 kHz phase (stale frames 4200 a second before, 0 after), but
  it was not the loop the owner heard.

### Intro movies: choppy picture, crackling sound

- The movies (`EArts-av.mad`, `inPC-av.mad`, 15 pictures a second: MAD frame time 0x42aaab/65536 = 66.7 ms) write each
  picture into the front buffer through `grLfbLock` (a write lock, then a read lock), never swapping. Each lock read the
  framebuffer back from the GPU (up to two host refreshes) with the guest lock held: the game thread waited 1.5-1.8 s
  of every 2 s there (`NFSPC_GLIDE_STATS`). The sound thread got the lock 25 times a second instead of about 97, and
  1000-3000 frames a second were played before the game wrote them (`NFSPC_AUDIO_LOG`): the crackle.
- Fixes (`runtime/glide/glide.c`): the waits for the GPU (readback, the hand-over of a frame) drop the guest lock, as a
  blocking driver call (not while a game layer holds the threads or a callback runs). A lock skips the readback while
  the LFB copy is still the picture: since its last readback only the game's own 565 writes through `grLfbLock` went
  into the frame (no triangles, clears or `grLfbWriteRegion`, no swap, same buffer and size).
- With the lock free, the sound thread still waited: the movie loop and the sound thread share the mixer's critical
  section 0x6b1800, and a waiter slept 200 us and tried again while the busy owner took the section again first (fills
  20-60 ms apart, native stack samples: 45% of the sound thread in `EnterCriticalSection`). Fix
  (`runtime/win32/win9x_more.c`): Leave hands the section to the first waiting thread, as Windows wakes it.
- Evidence (windowed, intro not skipped, 26-30 s): LFB lock waits 0 ms (were 1.5-1.8 s per 2 s); sound fills 94-98 a
  second, 0 stale frames, no gap over 25 ms between fills. Picture pacing (time between the game's changed front-buffer
  writes): each picture is two writes (even rows, then odd rows); after the fix they come 2 ms apart and 313 of 320
  pictures are 60-75 ms apart (1 gap over 100 ms, the change of movie); before, the second half came 20-40 ms later
  (a half-new picture on screen) and 14 gaps were over 100 ms.
- The FPS counter's 3.9 in the recording counts the game's buffer swaps, which the movies do not use.

### Pad in the race's pause menu

- The pause menu is a pointer menu (shot: the game's mouse pointer over continue / race again / quit). The pad pointer
  was off for the whole race. Now it is on while the race stands still: the race step counter (0x606ac4) unchanged
  for 250 ms (the pause menu, the results); off as soon as the race runs.
- Evidence (test pad, headless): Esc pauses, the d-pad moves the pointer to "continue", A resumes the race (the step
  counter runs again: 0x3d0, 0x3f0, 0x410).

### Pad marker: kept as pending until the game saves the player

- The owner's logs: in the session that switched player 1KKK the game wrote the save right after ("Saving for KKK"),
  so the owner's save holds the joystick (accelerate kind 1 when loaded). The trap was real for a session closed before
  the game saves: the marker said done while the save kept the keyboard.
- `pad_switched.txt` now keeps `<save name> pending` or `<save name> saved`. A hook on the save (0x4deda0, cdecl: the
  player's name, "KKK"; matched to the save name "1KKK") turns pending into saved. On load a pending player whose
  accelerate is still on a key is switched again; a saved player never (Keyboard picked in Options stays). A line with
  the name alone (section 9's format) counts as pending.
- Evidence (fresh home, player OGD, test pad): run 1 switches, quits without the game's exit: `4OGD pending`; run 2
  switches again ("the game had not saved them"), the game's exit saves: `4OGD saved`; run 3: accelerate on the
  joystick, nothing done. The owner's saves with the old line `1KKK`: joystick already there, nothing done.

### Other games and the car simulation

- nfs1-nfs4 from the branch's dev DMG, 35 s windowed each with the intro movies: 256-frame device, longest callback gap
  10.7-10.8 ms, 0 stale frames, no errors. NFS III's intro (990 LFB locks, the guard skipping readbacks) shot headless
  at 6, 12 and 28 s: the Dolby logo and the opening movie drawn whole. Races were not entered in nfs1-nfs4, and their
  car logs were not compared (no ready gate there); the changes touch sound buffers, critical sections and Glide waits,
  not their simulation code.
- Car simulation (NFS5, same HOME and player, 2 runs): `[sim] tick 1664 (step 833): hash 22d31f9b of the cars`.
- Unit tests: import_disc_test and platform_names_test pass; x87_difftest not run (unicorn missing; no lifter change).

## Not verified / open

- Saving: profiles are written (log "Saving for TEST"); loading them back in a new start is not tested.
- The genuine CD check was passed in the runtime only with the disc's files in the game folder.
- The installer's two dialogs for the missing CD data were checked only as compiled AppleScript (`osacompile`), not
  clicked; the flow behind them was run with `NFSPC_IMPORT_CD`.
- Creating a player in a copy of the owner's installed folder fails (section 7).
- Section 9: the pad pointer was checked with the test pad only (not with a real pad by hand); a player set back to the keyboard by hand in the game's page was not tried
  (with a pad the page lists only Gamepad; the file's rule was checked instead). A few ms of stale sound remain when
  the game's sound thread pauses at loads.
- Section 10: the sound loop, the movies and the pause-menu pad were checked on this Mac (M1 Pro, windowed, built-in
  output), not on the owner's fullscreen 120 Hz setup; a player who picks Keyboard while still pending and closes the
  app without the game's exit is switched again at the next start (the game had not saved that choice either).
- The front end runs unthrottled headless (about 250 pictures a second).
- Race motion (section 8): a few steps a second are never shown; the beat between the game's steps, its pictures and
  the screen's refresh is not fixed.
- Section 5's step length (32 a second, 31 ms) predates the 64 a second measured in section 8; the 60/120 modes were
  not re-checked against it.
