# Need for Speed: High Stakes (PC): port log

The 3Dfx path of NFS High Stakes (`nfs4.exe` of VEG's Modern Patch, with EA's THRASH renderer `VOODOO2A.DLL` over
Glide 3.x) as a native Mac app by static recompilation, on this repo's own x86 lifter and Win32 runtime, with Glide drawn
on the GPU (the Vulkan layer of the NFS II SE port). Every number is measured on an M1 Pro; unverified items say so.
Dossier: [RESEARCH-nfs4.md](RESEARCH-nfs4.md) (identity, engine, decision). The CD's executable is
copy-protected; the port supports the unprotected executable listed in the README. Sections 1-7 were first measured on
the CD's build; section 8 says what was checked again on `nfs4.exe`.

## Sources (pinned)

| What | Where | Pin |
|---|---|---|
| Lifter | own: `recomp/pe.py`, `recomp/x86scan.py`, `recomp/x86lift.py` | this repo |
| Runtime | own: `runtime/x86`, `runtime/win32`, `runtime/glide` (Glide 2 and 3 front ends), `runtime/host` | this repo |
| Game | `nfs4.exe` (VEG's Modern Patch) SHA-1 `42de6dfda4a5f86d7b83474bb4f64af8fa5e1b98`; `drivers/glide3x/voodoo2a.dll` SHA-1 `3696b8e70e460d25cafaa834cabeb37853be1a49`; `eacsnd.dll` SHA-1 `7f34e53aca6c51cd73a56cfe93bea469eef2b8b2` (the disc's) | `games/nfs4/game.json` |

The installer lifts `nfs4.exe` from the player's game folder (the file is not changed); the runtime loads its data,
imports and resources from it.
The game picks its renderer by the registry value `Thrash Driver`; `games/nfs4/nfs4.c` sets it to `voodoo2a.dll`.
VOODOO2A.DLL loads `glide3x.dll` with `LoadLibraryA` and takes every call with `GetProcAddress`: the runtime's Glide 3
front end.

## 1. Boot (2026-12-08)

| Symptom | Cause | Fix |
|---|---|---|
| Usage box "Invalid argument" at start | the switch parser (0x4f4b70) returns an uninitialised local when there are no switches (on Windows the stack held non-zero data) | hook: no switches is fine (the CD build only; `nfs4.exe` has no such parser, section 8) |
| "files are corrupted; please re-install", then abort | missing installer registry values: App Paths `Path`, `1.0\instLev`, `SrcDrive`, `Language`, `Variant`; `Thrash Driver`, `D3D Device`, `3D Device Description` | `nfs4.c` `game_setup` writes them (meanings in its comment) |
| "Please Insert Game Disk" | MCI `cdaudio` open failed (263) | `runtime/win32/win9x_crt.c`: an MCI cdaudio device with a data disc (status ready, media present, 1 track, type other; play fails) |
| CD check still failing | `FindFirstFileA("D:\NfsHs.exe")` was mapped to the save folder: the mapping read `g[3]` past the string's end | `kernel32.c`: a drive-root name maps to the game folder |
| glide3x imports missing | VOODOO2A.DLL of NFS4 is a Glide 3 client | `runtime/glide/glide.c`: Glide 3 front end (LOD = 8 - log2, aspect = 3 - aspect3, `grVertexLayout` (XY@0, Z@8, Q@12, PARGB@16, ST0@24 in this game), `grGet`/`grQueryResolutions` in bytes, `grTexDownloadTable(type, data)`, `grLfbWriteRegion` with its pixel-pipeline argument, `grTexDownloadMipMapLevelPartial` data at the first row, fog modes remapped) |
| R6002 "floating point not loaded" in VOODOO2A.DLL | its `DllMain` (MSVC CRT init) never ran | `module.c`: `win32_module_attach` calls a lifted module's entry once at the game's `LoadLibraryA` |
| `GetLastActivePopup`, `IsProcessorFeaturePresent`, `dsound.dll` #1, `Ras*`, `lineInitialize` missing | Win32 calls of the game, EACSND and the network code | `win9x_crt.c`, `dsound.c`: no dial-up entries, no modem lines, `DirectSoundCreate` by ordinal |
| Second start quits silently | the single-instance check (0x555500) compares `GetLastError()` with 183 after `CreateMutexA`; our `CreateMutexA` left the 183 of an earlier `CreateDirectoryA` (existing `SaveData\DB`) | `CreateMutexA` sets the last error to 0 (a new mutex). Before: `ExitProcess` from the CRT exit, no picture; after: the menu (shot) |

NFS1-3 after the shared changes (Glide 3, module attach, CreateMutexA): car logs identical to the base build in their
scripted races (step positions and hashes; only timestamps differ).

## 2. Menus and races

- Main-menu input comes as `WM_KEYDOWN` to the window procedure. The `WH_KEYBOARD` hook (0x548580) only filters system
  keys; DirectInput is used for the mouse and the joystick (device type 4 enumeration, 80-byte data format).
- Scripted menu paths must run headless (`NFSPC_HEADLESS=1`): with a window the host mouse moves the menu's selection
  and the title movie starts later. Taps 1.5-2 s apart; the menu reacts from about 13-18 s after Esc at 5 s.
- In the Graphics page one key tap moves the selection by half a row (the arrow, then the label).
- Race on the GPU: 64 game frames a second (64 pictures, but the cars move 32 times a second: section 9) at 1x, 3x (1920x1440) and 4x (2560x1920), 3,300-4,200 triangles and about
  300 draws a frame, 0.07 ms to record a frame (`NFSPC_FPS_LOG`, `NFSPC_GLIDE_STATS`, windowed, 2026-12-08).
- Sound: menu music and race sound reach the speakers (`NFSPC_WAV`). Observed: samples at full scale (clipping) for
  about 8 s around the race start (562-2,567 clipped samples a second): already in the game's own mix (section 9).

## 3. Resolution and widescreen

- The game's Screen Size list comes from VOODOO2A's mode table (40-byte entries: width, height, depth, flags,
  colour buffers, aux buffers). The game keeps a mode only if it is 4:3 (3·w = 4·h), 15/16-bit (32 only without
  the 3D flag), has enough buffers for the triple-buffer option and fits the frame memory (0x516b90). With the
  runtime's answers it builds 5 modes, but the Screen Size row stays disabled on the Graphics page (its menu entry in
  `DATA\MENUS\GRAPHICS.MNU` has `EnableForDemo=0`, `EnableForE3Demo=0`; cause of the disabling not found). The
  picture size is therefore the port's Resolution row (1x-4x on the Glide layer); the game keeps 640x480 coordinates.
- Wide Screen is the game's flag 0x7bd9ac (graphics block 0x7bd96c, saved in `config.dat`), on by default: it
  letterboxes the race (shot at 3x: black bands above and below the 3D view).
- The port turns Wide Screen into 16:9 (section 4).

## 4. 16:9 in races (games/nfs4/render.c, 2026-12-08)

- With Wide Screen on, the game makes the race view 640 x 320 (0x516090: view height = width / 2), opens that
  letterbox over the race's first 128 steps (0x515fd0), draws black bars (0x5163c0), zooms the view size (0x516450)
  and widens the camera by 15 degrees (0x534e60: 90, +15 when wide). These five run with the flag read as 0, so the
  race keeps its full 4:3 view.
- The 4:3 view is then made 16:9 as in NFS III: the projection (0x453740, stdcall x0, y0, w, h, fov h, fov v, flip)
  for the main view (0, 0, 640 x 480, not split screen) gets its centre x (0x67af98) moved right by EXT = (853.3 - 640)
  / 2, the clip rectangle (0x453690) is EXT wider on each side, and the Glide layer moves the perspective vertices back
  by EXT while a view's 3D part is drawn (0x50dd10). The focal length is unchanged: the same vertical view, more road to
  the sides. The framebuffer is 16:9 (854 x 480 at 1x); menus and movies stay 4:3 in the middle.
- Bug: HUD in the wrong place in 16:9. Every NFS4 vertex, HUD included, is "perspective" (q != 1), so the shift hit the
  HUD as well. First fix: the HUD (0x4cd3e0, drawn inside the 3D part) unshifted. Then the map sat right, but the
  LAP and TIME panels were moved EXT to the right: they are placed through the projection centre. Shifting the map
  function 0x4da790 fixed the panels but moved the map's route to the left. The caller trace (`NFSPC_GLIDE_CALLERS`,
  made to read Glide 3 vertex layouts for this) and a render trace of one frame (3D part, projections, HUD, map) showed
  the HUD is drawn after the last projection, inside the 3D part, with the centre still moved. Fix: during the HUD the
  centre is put back to its 4:3 value and the shift is off. Evidence: headless shots at 1x, race clock 0:12: in 16:9
  the map (route inside its frame), LAP, TIME, damage, standings and gauges sit where they sit in 4:3, inside the
  middle 4:3 area.
- The overlay's Aspect row is the game's flag (and its menu copy 0x722748, and config.dat offset 0x158); proven in
  [settings-audit-nfs4.md](settings-audit-nfs4.md).

## 5. The simulation is the same in every setting (games/nfs4/simtest.c)

- Race loop 0x518660, race step 0x517b70 (64 a second, counter 0x84e11c), input sampler 0x4dd090 (32 ticks a
  second, 0x814608). Race-timed keys (`NFSPC_KEYS` / `NFSPC_PAD` `R<seconds>`) are timed by the sampler's ticks, so a
  script gives the same input at the same step at every picture size.
- `NFSPC_SIMLOG=1` logs every 100 steps the player's car (pointer list 0x65ba88, cars 0xad4 bytes): its position
  (floats at +8, +0xc, +0x10) and an FNV-1a hash of its first 0x900 bytes. Runs at the same setting differ only in
  +0x908..+0x9bb (a random shake, a float, a handle), so those are left out.
- Script: the race keys, gas from race second 3, left 12-13 s, right 20-21 s. Positions are identical for steps
  0-2800 at 1x 4:3, 3x 4:3, 1x 16:9 and 3x 16:9 (2026-12-08). The hash differs at one step (700 or 800) between runs
  even at the same setting; the next steps agree again.
- A script with gas only diverges at about step 1200 between runs of the same setting (contact with opponents, whose
  places differ run to run), so the identity test steers away from them.

## 6. Controls

- Player 1's 19 controls are dwords at 0x7be374 (player 2's at 0x7be3c0), the NFS III encoding: `04 <scan> 00 <char>`
  key, `02 <button> 00 j0` button of joystick j, `01 <b> <a> <axis | j << 4>` axis. Slots, from the keyboard defaults
  and the Controls menu texts: 0 steer right, 1 steer left, 2 gas, 3 brake, 4 handbrake, 5/6 shift up/down, 7 camera,
  8 horn (siren), 9 look behind, 10 reset, 11 key S, 12 lights, 13-18 keys , . N W J K (11 and 13-18 are not in the
  Controls menu).
- 0x4de360 sets the defaults (no config.dat; eax 0 player 1, 1 player 2): the keyboard, or with a joystick the game's
  preset (device types at 0x7bdad8, 0x88 bytes each), which for our pad steers, accelerates and brakes with the left
  stick and puts lights on Start (our Esc). The hook gives player 1 with a pad the layout of the other ports: RT gas,
  LT brake, A handbrake, RB/LB shift, Y camera, X look behind, left stick press horn, right stick press lights, Back
  reset. The game's Options > Controls changes it and config.dat keeps it.
- Tested with the virtual pad (`NFSPC_PAD`, fresh save folder): the log line, the 13 slots read back
  (`NFSPC_WATCH`); in the race RT from second 3 drives the car (step 1200: 75 units further than with no input), the
  stick at second 12 changes the path from step ~800, LT at second 14 stops the car (step 1100 on: still), Y switches
  the cockpit view to the chase camera (shot).
- Menus: A = Enter, B and Start = Esc, the d-pad = the arrow keys (`host_pad_key`), as in the other ports.

## Files the game writes (the `game_cd_dirs` check)

- `NFSPC_TRACE_API=1`, fresh save folder, menus and a race (2026-12-08): every write-open goes to the install folder's
  `SaveData` (`C:\NFS\SaveData`: `config.dat`, `carspecs\player1.spc` and `player2.spc`, the five `DB\*.CDB`
  files), which the runtime puts in the save folder. Nothing opens a file for writing on the CD (`D:`) or in a game
  data folder, so NFS4 needs no `game_cd_dirs` entry (NFS SE needs one for its `simdata` trap).

## 7. Installer and release checks

- game.json: `exe` is `nfs4.exe` of VEG's Modern Patch (SHA-1 checked) with its modules (section 8). The CD's
  `NFSHS.ICD` is copy-protected: the importer recognises it by its SHA-1 only to refuse it with a message (exit 7).
  Support for it is removed from the public release (2026-12-09).
- The first two scripted runs right after an install lost menu taps and ended in the network menu; later runs of the
  same app reached the race (a cold disk cache slows the first menus; section 9).

## 8. The supported build: VEG's Modern Patch (2026-12-08)

- A player's installed copy may be patched. The one seen (the owner's unpacked copy) is VEG's NFS4 Modern Patch:
  `nfs4.exe` SHA-1 `42de6dfda4a5f86d7b83474bb4f64af8fa5e1b98`, relinked 2016-05-11 from the 4.50 code base with no copy
  protection, `nfs4.ini` (language, `ThrashDriver`, `NoMovies`), renderers in `drivers\<name>\` (`glide3x` and
  `nglide` hold the same `voodoo2a.dll`, SHA-1 `3696b8e70e460d25cafaa834cabeb37853be1a49`; the folder's `glide3x.dll`
  and dgVoodoo are never used: the runtime is the Glide layer). The data are the retail ones (`data\`, lower case).
- Its code is 0x5c00 bytes longer than the CD build's, so every address moved. `games/nfs4/addr.h` holds its addresses:
  functions found by matching each CD-build function's bytes (relocated and branch operands masked; 5,015 of 6,027 functions
  matched once), data read from the relocations at the same places in the matched hooked functions. The 13 hooked
  functions are the same code in both (masked compare; the race loop differs in one assert line number). The CD
  build's start-up switch parser does not exist there (the patch rewrote the start-up), so that hook is not needed.
- game.json names the build: its `exe`, `exe_sha1` and `modules` (paths inside the game folder); `hooks.txt` and
  `addr.h` hold its addresses (2026-12-09; before, it was a variant with its own hooks file and define, compiled
  with the same code). The installer picks the build by the executable in the player's copy (`mac/game_variant.py`);
  import, build and the "installed" check all use it.
- Boot bugs on the way: `SetProcessAffinityMask`, `GetPrivateProfileSectionA` (thrash.ini's `[ENV]`), `SetDllDirectoryA`
  and `WinExec` missing (added; WinExec runs nothing); its `voodoo2a.dll` loads `c:\nfs\glide3x.dll` by full path,
  which the runtime did not take as its Glide layer (LoadLibraryA now matches by file name).
- Checked (dev build, headless): intro movie, menus, a race at 1x in 16:9 with the HUD in the middle 4:3 area (shot),
  car log, pad (log line; RT drives, LT stops the car).
- From the DMG (test PASS, 115 files), in a throwaway HOME: the Modern Patch folder installs in 58 s (exit 0). The
  installed app's car log (3x 4:3, the steering script) have the same positions as
  their dev builds through step 2800, and the race shots are right. The first DMG build failed the Modern Patch build
  at the link: the variant's `-D` never reached the compile jobs (bash exports no arrays); fixed in build_game.sh.
- Not supported: other builds of the executable (their SHA-1 is refused with a message); each needs its own
  address table. The unpacked copy has no `NFSHS.ICO`, so its app gets no icon.

## Remaster rows (shared runtime, 2026-12-08)

Details and proofs: [remaster-runtime.md](remaster-runtime.md). Controls remap (W as Up works in menus and in the race), pad hot-unplug and rumble, Anisotropic Filtering, MSAA, Cut-out
Edges, the presets, and Skip Intro Movies (EATUMBLE.MAD, NFSTITLE.MAD: main menu at 7 s). Not verified: a night track
with the effects; rumble felt on a real pad; Skip Intro through a race.

## 9. Remaster work (2026-12-08, branch feat/nfs4-remaster)

### 16:10 next to 16:9 (games/nfs4/render.c)

- The Aspect row offers 4:3, 16:10 and 16:9. The game's own Wide Screen flag stays the switch: Off is 4:3, On is the
  wide shape last picked in the Aspect row, kept in `wide_shape.ini` in the save folder (no file: 16:9). So the game's
  Options > Graphics > Wide Screen and the overlay never disagree, as in NFS III.
- 16:10 is the same Hor+ widening with EXT = (768 - 640) / 2: the framebuffer is 768 x 480 at 1x, the HUD stays in the
  middle 640 x 480 (shot: the LAP panel at x 64 + its 4:3 place). `NFSPC_WIDE=2` forces 16:10 for tests.
- Evidence: car positions at 16:9 are still identical to the reference through step 2300 (the float EXT is computed
  as before); the 16:10 race shot is 768 x 480 with the HUD in the middle 640.

### Split screen in 16:9 / 16:10

- Split screen projects each half as a full 640 x 480 view moved 120 up or down (`0 -120 640 x 480`,
  `0 120 640 x 480`) and clips it to its half (`0 0 640 240`, `0 240 640 480`; `NFSPC_RENDER_TRACE`). The first 16:9
  code widened only a view at (0, 0), so split screen stayed a 4:3 picture in the middle with pale bands at the sides.
  Now every full-width view is widened the same way; each half's HUD stays in the middle as in one-player races.
- Evidence: shots of the split race at 16:9 (854 x 480) and 16:10 (768 x 480): both halves fill the width, each HUD
  in the middle 4:3 area. One-player car log unchanged: two runs of the build before and two after (gas only, 16:9,
  run together) have the same positions through step 2300.

### Menu taps lost right after install (cause found)

- Reproduced with the scripted menu path: runs started together on a busy machine ended in the wrong menu. Cause: the
  script was timed in wall-clock seconds, while the game's menus run at the pace of its own start-up (intro movie,
  loading screens that present almost no frames). A cold disk cache or a loaded machine delays the menus, so taps landed
  before the menu was ready or on the wrong screen. No `WM_KEYDOWN` was lost (`NFSPC_KEYS_LOG` logs every key at its
  frame and time).
- Fix (test hook only; players were never affected): `NFSPC_KEYS` takes `F<n>` steps, timed by presented frames, so a
  script follows the game's pace. 3 of 3 parallel runs then reached the race on a loaded machine; with wall-clock taps the parallel runs had ended in other menus.

### Race frame rate (games/nfs4/fps60.c, off by default)

- The race runs 64 steps a second but in pairs, two steps at each tick of a 32 Hz clock (0x5b84ac); the race loop then
  draws the same state until the next tick. The cars and the camera therefore move 32 times a second although 64
  pictures are presented.
- The row "Race frame rate" (Original / 60 / 120, key `race_fps`) blends the cars and the camera between the last two
  ticks for the pictures in between, as in NFS II SE. After each blended picture every changed word is written back,
  so the steps never see a blended value.

Rework (2026-12-09, branch fix/nfs4-res-fps60). The first version showed cars vanishing for a picture, cars out of line
with the road, and x-jumps. Causes and fixes:

- The race picture function (0x50e2c0, Modern Patch 0x5113e0) swaps first, then draws: what one call draws is shown by
  the next call's `grBufferSwap`. Hiding "the picture of a new tick" and checking a blended picture must therefore act
  on the next call. fps60.c keeps the kind of the pending picture (real, real-hidden, blended) and applies hide and the
  triangle-count check (`glide_frame_check`, runtime/glide) at the swap that shows it.
- The camera: blending the game's camera records was overwritten by the picture. The picture builds the view at
  0x8237c0 (Modern Patch 0x828fe8: position +8, rotation +0x14, -(R·pos) +0x38, transposed rotation +0x44), then
  0x4cb4c0 (Modern Patch 0x4cd4a0) derives the world's matrices from it; cars are drawn with the view itself. The blend
  (lerp of the position, slerp of the rotation, both derived parts rebuilt) is written in a hook on 0x4cb4c0 before it
  runs; written after it, the world used the game's camera and the cars ours.
- Camera cuts (no blend for that tick): the camera moves more than 30 units, turns more than 60 degrees, or its offset
  from the player's car changes by more than 2 units.
- Car records (0xad4 bytes): the position item is always taken at +8 (a window found at +4 left z out: x-jumps). Other
  vectors are blended only if within 16 units (Euclidean) of the car at both ticks and not of unit length: unit vectors
  near the world origin passed a per-axis test and were lerped, which darkened the car every other picture. The body
  corners (+0x2f0, stride 0x50, four) also place the shadow and are blended. The drawing writes into the record (e.g.
  +0x904), so the whole record is saved before and put back after a blended picture.
- A tick whose pictures do not fit holds Original for a second; the flag that starts the hold is now cleared when used
  (it had held Original for good).

Evidence (2026-12-09, Apple M1 Pro, headless, Celtic Ruins, the scripted race, every presented picture analysed for the
player's car: "vanish" = car missing, "x-jump" = car's centre jumps sideways and back, "out of line" = car's rows off the
road line, "dark" = car about 25 % darker for one picture):

| Build | Mode | Pictures | Vanish | X-jump | Out of line | Dark |
|---|---|---|---|---|---|---|
| retail | Original | 1,900 | 0 | 1 | 0 | 0 |
| retail | 60 | 1,102 | 0 | 0 | 0 | 0 |
| retail | 120 | 1,202 | 0 | 0 | 0 | 2 |
| Modern Patch | Original | 800 | 0 | 3 | 0 | 0 |
| Modern Patch | 60 | 802 | 0 | 1 | 0 | 3 |
| Modern Patch | 120 | 1,202 | 0 | 0 | 0 | 3 |

- The x-jumps in Original are the game's own (contact with opponents).
- Car log (`NFSPC_SIMLOG=1`, positions of every car): identical to Original through step 4,500 at 60 and 3,900 at 120
  (retail), 3,600 and 3,100 (Modern Patch), the end of each run. The write-back check reports 0 records not put back.
- `NFSPC_FPS60_ALPHA=0`: each blended picture equals the tick's picture (difference 0.0): the blend adds no offset.
- Left: the "dark" pictures at 120 (and Modern Patch 60): from the body-corner items; leaving them unblended detaches
  the shadow, so they stay blended. Windowed GPU pacing not re-measured after the rework. Hence still off by default.

Pause at 60/120 (fixed 2026-12-09, branch fix/nfs4-pause-fps60): the pause menu did not show; the screen kept the
last race picture. While the steps stood still, the "same steps again" branch kept skipping the game's picture
function, which also draws the pause menu. Now, when the steps have stood still for more than three ticks, the game
draws its own pictures until they move, then blending starts afresh (as NFS II SE does). Evidence (headless, Esc at
48 s and 56 s): the pause menu at 52 s and the race moving again after the resume on retail and Modern Patch at 60 and
120 (retail 120 with `NFSPC_FPS60_FORCE=1`, the busy machine held it at Original); the build before the fix shows no
menu. Car positions equal Original at every logged step, 0 records not put back.

### Resolution pin (games/nfs4/render.c, 2026-12-09)

- The game's Screen Size (enabled by the Modern Patch) opened the race in a larger mode; the port's pictures are built
  on 640 x 480 game units, so at 1600 x 1200 the race was 4:3 with pale bars. A hook on the race's mode choice
  (0x485d60) gives the 640 x 480 mode of the same depth and puts the game's setting back to that entry (the row and
  config.dat show 640 x 480). The Resolution row sets the size; its help text says so.
- Evidence: Modern Patch with Screen Size 1600 x 1200: one `grSstWinOpen 640 x 480`, the race widened to 854 x 480 at
  1x; at race step 200 the game's Screen Size index is 0. Retail car log unchanged by the hook.

### Advanced Graphics rows (2026-12-09)

Retail race frozen at step 1000, one config.dat word changed per run, the same frame compared with a run without the
change (two such runs differ by 1.9-2.0 mean, 4.9 % of pixels: the opponents).

- Fog (config.dat 0x12c, memory 0x7bd980): off removes the game's fog (no `grFogMode 2` calls; 2,982 with it on);
  8.6 mean, 18.7 % of pixels (the distance is clear instead of hazy). Works; no change needed.
- Z Buffer (0x144, memory 0x7bd998): off changes nothing visible (1.5 mean, within the noise): the game still sets
  the same depth modes (`grDepthBufferFunction` counts equal). No change needed.
- Triple Buffer (0x150, memory 0x7bd9a4): on, the game quit at start ("AMF=5 screen.c(563)", ExitProcess): its mode
  search (0x516d30, Modern Patch 0x51a530) wants 2 + 1 colour buffers and VOODOO2A's modes have 2. A hook keeps the
  word at 0 before the search (log line "Triple Buffer on: kept off"); the race then runs and looks like the default
  (3.7 mean, the opponents). The game's own default is off.
- Headlights (Projected or Vertex): a night race could not be reached headlessly (setting the race's night word did not
  give a night race), so the day picture only: no difference (2.0 mean, noise). Not verified at night.
- Perspective correction: greyed in the game's menu: it applies to the software renderer only (see the renderer's
  capability notes); nothing to do.

### Screen Size row (cause not found)

- The row is drawn ("640 x 480 x 16 (z)") but keyboard navigation skips it: Up from Wide Screen wraps to Exit Game.
- Ruled out: `EnableForDemo` (set to 1 in a copy of `GRAPHICS.MNU`: still skipped), the row's priority, the mode list
  count (5 at start-up, list 0x721148, value 0x7bd970). The graphics handler table (0x5b0b5c) has no handler for the
  row, so its disabled bit (widget byte +8, bit 0) is set somewhere in the generic menu code; not found.
- Not pursued further: the port's Resolution row already gives 1x-4x and the Aspect row the wide shapes.

### Race-start sound clipping (the game's own mix)

- One DirectSound buffer only: EACSND's own software mix. All clipped samples are already full scale in the data the
  game writes into it (64-2,844 a second at the start, fewer later); the runtime's mixer adds none (0 sums clipped).
  So it is the game's mix, the same code as on Windows. Not changed; a lower in-game volume may help (not measured).

### Scripted checks of other modes and tracks

- Single race, Hot Pursuit and split screen (two players, single race) were each driven from the main menu to the race
  by a frame-timed key script and checked by shots (2026-12-08, retail dev build, headless, Celtic Ruins):
  - Hot Pursuit: "one player - hot pursuit" setup, race with police; HUD in the middle 4:3 area in 16:9.
  - Split screen: both halves with their own HUD, standings and map. Found: in 16:9 it was a 4:3 picture with pale
    bands at the sides (fixed, see above); shots at 16:9 and 16:10 after the fix.
  - Key paths: on a setup screen the selection moves along the bottom buttons with Left; Up wraps from the list to
    them. Hot Pursuit needs four Lefts to reach RACE where single race needs two.
- Two more tracks: not reached. The keyboard does not move the selection into the setup list reliably (headless, the
  menu pointer rests on a row and Enter acts there), and the mouse reaches the game through DirectInput deltas, which
  the test hook does not drive. The race settings are kept in `config.dat` (0xFF0: race type, 0 single race, 3 Hot
  Pursuit; 0xFEC is the GetTickCount value at saving, not a checksum), but the track field was not found (bytes 0xF90,
  0xF98, 0xF9C, 0xFA0 changed: still Celtic Ruins). Other tracks stay unchecked in this port.
- Fixed (2026-12-08): in 16:9 and 16:10 the menus, movies and loading screens were cut at framebuffer x 640 (the
  right quarter of the 4:3 picture black). The game calls grClipWindow(0, 0, 640, 480) only at start, while the
  framebuffer is still 640 wide; the wide framebuffer comes later, and the Glide layer kept the old pixel clip. The
  Glide layer now keeps the game's clip window and maps it again when the framebuffer changes size (runtime/glide).
  Before/after at 854 x 480: the main menu 107..639 -> 107..746; 16:10 64..703; 4:3 unchanged; car log identical
  through step 2300; split screen unchanged.

## 10. Check of the 2026-12-09/10 fixes of the other games (2026-12-10)

Fixes found in NFS SE, NFS III and Porsche Unleashed, checked on `nfs4.exe` (headless, 1x, the scripted single race
frozen at step 700, cockpit and chase cameras). Nothing needed a change.

- Nested 2D wrappers (NFS III): the only unshifted wrapper is the HUD (0x4cf3c0, Modern Patch address). In the lifted
  code neither the HUD nor the 3D part (0x510e30) reaches itself or the other through direct calls; the HUD reaches
  the clip rectangle (0x453e60), which does not touch the shift, and not the projection. Shots at 16:9: the map's route
  in its box, LAP/TIME and damage panels where 4:3 has them (mean difference 1.24 over the top 80 rows), the gauges
  and needles on their dials (0.32 over the gauge block).
- In-car view: the dashboard and wheel are 3D and widen with the view (no 2D dashboard as in NFS III); the gauges are
  HUD pieces in the 4:3 middle.
- View Distance: Advanced Graphics "viewlevel" is 0x7c3d3c (config.dat 0x138; 0 Full, 1 Far, 2 Medium, 3 Close, text
  ids 750..747). The Modern Patch's defaults (0x4c1ce3) and the top machine class (table 0x5b9be0: 3, 3, 2, 1, 1) both
  give Far, as NFS III's CD. Full at race step 1200 (frozen): 4,965 triangles against 3,805 at Far (+30 %), 2.6 % of pixels
  changed; car positions the same. Not changed (speed on the GPU not measured).
- Screen-space cull limits (NFS SE): the game always draws in 640 x 480 units; the right 16:9 band shows the scenery.
- Pad in the pause menu (Porsche Unleashed): the pause menu takes keys; the virtual pad's Start opens it and d-pad
  down moves the selection (shots). With a pad present the game binds it on the first start (section 6), unlike
  Porsche Unleashed, which needs Gamepad picked in its options.

## Environment variables (tests)

`NFSPC_SCALE=1..4`, `NFSPC_WIDE=0|1|2` (forces the game's Wide Screen flag; 2: on at 16:10), `NFSPC_FPS60=0|1|2`
and the other `NFSPC_FPS60_*` (section 9), `NFSPC_KEYS` steps `F<frame>:<vk>:<down>` (timed by presented frames) and
`NFSPC_KEYS_LOG=1`, `NFSPC_RENDER_TRACE=1` (projections, clip
rectangles, 3D part, HUD), `NFSPC_GLIDE_CALLERS=<frame>` with `NFSPC_GLIDE_CODE=lo-hi`, `NFSPC_GLIDE_STATS=1`,
`NFSPC_SIMLOG=1`, `NFSPC_SIMDUMP=<steps>`, `NFSPC_TEST_FREEZE=<step>`, `NFSPC_KEYS` / `NFSPC_PAD` with `R<seconds>`,
`NFSPC_WATCH=addr,...[@ms]`, `NFSPC_SHOT_RANGE=<from>-<to>` (a shot of every presented picture in that range;
`NFSPC_SHOT_AT` also takes `F<n>`), `NFSPC_FPS60_TRACE=1`.

## Not done / not verified

- Builds other than VEG's Modern Patch `nfs4.exe` (section 8), e.g. the official 4.50 patch executable: not seen,
  refused by SHA-1.

- The Screen Size row stays disabled (sections 3 and 9); the Resolution row is used instead.
- Clipping in the race sound around the race start: the game's own mix (section 9), not compared on Windows.
- Race frame rate 60/120 (section 9): off by default. Before the 2026-12-09 rework, windowed GPU at 16:9: 32 mode 63-65,
  60 mode 59-61, 120 mode 97-119 (does not hold 120); not re-measured after it. 2-3 pictures per race where the car is
  darker for one picture at 120 (section 9). Headlights at night not checked.
- Network play, force feedback, the software and Direct3D renderers, Knockout and Tournament, tracks other than
  Celtic Ruins and Hometown, and cameras other than cockpit and chase were not each checked.
