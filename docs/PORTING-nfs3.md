# Need for Speed III: Hot Pursuit (PC): port log

The 3Dfx path of NFS III (`NFS3.EXE` with EA's THRASH renderer `VOODOO2A.DLL` over Glide 2.x) as a native Mac app by static
recompilation, on this repo's own x86 lifter and Win32 runtime, with Glide drawn on the CPU (the layer from the NFS II SE
port). Every number is measured on an M1 Pro (8 performance cores); unverified items say so. Dossier:
[RESEARCH-nfs3.md](RESEARCH-nfs3.md). Status (2026-12-07): movies, menus and races play with keyboard and gamepad;
1x-4x, 4:3 and 16:9; installer option in place.

## Sources (pinned)

| What | Where | Pin |
|---|---|---|
| Lifter | own: `recomp/pe.py`, `recomp/x86scan.py`, `recomp/x86lift.py` | this repo |
| Runtime | own: `runtime/x86`, `runtime/win32`, `runtime/glide`, `runtime/host` | this repo |
| Decoder | capstone 5.0.x (BSD-3-Clause) | as NFS SE |
| Game | `NFS3.EXE` 1,589,248 B, SHA-1 `87872783b8d09a27ae5a1b2a7de4f69b7fbb4a39`; `VOODOO2A.DLL` 93,382 B, SHA-1 `a746041bc486f50c44f7326feb5a9391143ab874`; `EACSND.DLL` 42,496 B, SHA-1 `78c229d8eeb481c6dc5ba8bc0c3afa6f39ddb1ab` (the disc's) | `games/nfs3/game.json` |

The game picks its renderer by the registry value `Thrash Driver` (`SOFTWARE\Electronic Arts\Need For Speed III`);
`games/nfs3/nfs3.c` sets it to `voodoo2a.dll`. NFS3.EXE loads it with `LoadLibraryA` and takes the `_THRASH_*` exports
with `GetProcAddress`; VOODOO2A.DLL loads `glide2x.dll`, which is the runtime's Glide layer.

## 1. Lift and boot (2026-12-06 and 07)

`NFS3.EXE`: 4,972 functions lifted, none refused. `EACSND.DLL` (209 functions) and `VOODOO2A.DLL` (386) are lifted as
modules at 0x10800000 and 0x10a00000 (`win32_load_module`). Runtime stops (left to the runtime, on paths never reached so
far): MMX (`movq` 172, `movd` 64, `paddsw` 32, ...), `rdtsc` 4, `cpuid` 1, `fnsave`/`frstor`, `int3`.

| Symptom | Cause | Fix |
|---|---|---|
| Invalid C (`0x-1100u`) | capstone gives `enter`'s size as a negative number | `recomp/x86lift.py`: `enter` takes the immediate & 0xffff |
| "files are corrupted; please re-install" | the game reads its own `FileVersion` (`GetFileVersionInfoA`, `VerQueryValueA`) | `runtime/win32/version.c`: RT_VERSION from the PE resources (ANSI copies of the strings in the block's second half, as Windows 9x) |
| `install.win` missing | the installer's output: a path table read at start (0x4a6e10, 128-byte lines at 0x7a2634) | `nfs3.c` writes it to the save folder when missing; the layout is in the file's comment |
| "DirectX 5 drivers must be installed" | `QueryInterface` for IDirectDraw2 and IDirectDrawSurface3 | `runtime/win32/ddraw.c`: both interfaces (IDirectDraw2's `SetDisplayMode` with 5 arguments, `GetAvailableVidMem`) |
| `grSstQueryBoards` and other imports missing | VOODOO2A.DLL uses Glide 2.4x calls | `runtime/glide/glide.c`: `grSstQueryBoards`, `grSstVRetraceOn`, `grSstControl`, `grSstScreenWidth/Height`, `grBufferNumPending`, `grHints`, `grTexLodBiasValue`, `grAADrawTriangle`, `grAADrawLine` |
| No title movie | `install.win` line 1 "remote" skips the CD check but also the title movie (0x6fbb54, checked at 0x47312b) | line 1 is "local"; the CD check finds `D:NFS3.EXE` (the runtime's `D:` is the game folder) |
| Hang when a movie starts | the movie thread's handshake (0x4fb92f / 0x4fbdd1) uses `PulseEvent`; ours set the event, slept, reset it, and the woken waiter saw it reset | `runtime/win32/kernel32.c`: `PulseEvent` hands the pulse to the threads waiting at that moment (all for a manual-reset event, one for auto-reset), then resets |
| Movie frames not shown | the movie player writes the front buffer through the LFB and never swaps | `grLfbUnlock` of buffer 0 draws and presents |
| "savefileadr OPEN FAILED config.dat" | the game writes `fedata\config\config.dat` into a folder that does not exist yet in the save folder | `CreateFileA`: a new file in the save folder gets its parent folders |
| "OPEN FAILED cnteng.bnk" | the speech line of `install.win` needs the language folder (`audio\speech\english\`) | `install.win` |

Also added for the boot (`runtime/win32`): a registry store (`win32_reg_set`, `RegOpenKeyExA`/`RegQueryValueExA`,
`ERROR_MORE_DATA`), `GetVersionExA` (Windows 98), `SetErrorMode`, `RtlUnwind`, `ResetEvent`, `GetFileTime`,
`CompareFileTime`, `_lopen`/`_lclose`, `CreateDirectoryA`/`RemoveDirectoryA` (save folder only), `ShellExecuteA` (fails),
DDE (fails), `GetDeviceCaps` (640 x 480, 16 bits), wsock32 ordinals (fail: no network play).
Test aid: `NFSPC_WATCH="addr,addr@ms"` logs guest words when they change.

## 2. How a race runs (measured)

- Threads: the main loop (0x4a3690 calls the race loop 0x4c4e40), a timer thread (0x48eb90; the WinMM one-shot
  callback 0x48ed30 re-armed every 7-10 ms), the window's message pump (0x4cd4e0, window procedure 0x4cd2d0), and an
  input thread (0x42dc20) that waits on the timer's event and samples the controls (0x48f550).
- Ticks: [0x560104] counts 32 a second; the input sampler builds a 32-bit action mask per tick into a ring of 32 at
  0x79c2b8 (index [0x79c4ac] & 31). The race loop runs **two simulation steps per tick** (0x4c48d0, 64 a second, counted
  in [0x7d3684]) and draws one picture (0x4bc680: main view and mirror through 0x4bc470) when it has caught up.
- Measured over 600 race pictures at 1x: **every picture shows the next step** (one step between pictures, never 0 or
  2), 15.6 ms apart on average (7.9-20.5 ms). So the race already draws 64 pictures a second; no in-between pictures are
  needed for 60 fps (unlike NFS SE and NFS II SE, which step at 30 and 32.5 Hz).
- After a heavy crash the loop switches to a replay state ([0x7cda58] = 2, 0x426680) for a few seconds.
- The C library's `rand()` (0x4eb1fc) is shared: a car effect (0x4295a0, a random shake in the car at +0x8c4..+0x8d3,
  added into +0x920/+0x924 by 0x42a7d0) uses it, and so does other code, so these words differ between two runs even at
  the same setting. The opponents' places also differ from run to run (the standings and the cars ahead in a frozen
  picture); the player's car position does not.

## 3. Controls

The keyboard comes as window messages. Player 1's 13 controls are words at 0x6fd20c (player 2's at 0x6fd240): steer
right, steer left, gas, brake, handbrake, shift up, shift down, camera, horn, look behind, reset car, spike strip,
headlights. A control is `04 <scan code> 00 <char>` (key), `02 <button> 00 0j` (button j of a joystick, top nibble), or
`01 <b> <a> <axis | j << 4>` (axis value v = 0..255: a < b gives (v - a) * 2 between them, or v itself when a is 0;
a > b gives (a - v) * 2). The game saves them in `config.dat`.

Gamepad from the first run: with no `config.dat`, 0x4904f0 sets the default controls: the keyboard, or with a
DirectInput joystick one of the game's presets (by name, else by type), which on our pad steered and accelerated with the
left stick. `nfs3.c` hooks 0x4904f0 and, when player 1 got a joystick preset, writes the layout of the other ports: left
stick steers, RT gas, LT brake (both 0..255), A handbrake, RB/LB shift, Y camera, X look behind, left stick press horn,
Back reset, right stick press spike strip, L key headlights. Menus: A = Enter, B and Start = Esc, d-pad = arrows. The
overlay's Controls page lists them. Proven with a virtual pad (`NFSPC_PAD`): RT accelerates (the car moves at the same
step as with the Up key), LT brakes to 0 mph, the stick steers (into the fence).

## 4. Picture: resolution and 16:9

- Resolution 1x-4x: the Glide layer draws every frame at that multiple of 640 x 480 (`games/nfs3/render.c`, row
  `picture_scale`).
- 16:9 (row `picture_aspect`), as in NFS II SE (the same EA engine): the game projects each view with 0x4bf260 (stdcall:
  x0, y0, width, height, fov h, fov v, flip; centre at 0x5600a4) and clips with 0x4bf1b0 (x0, y0, x1, y1, near, far;
  bounds at 0x7d34fc..0x7d350c). For the main view (0, 0, 640 x 480) the centre moves right by EXT = 107 and the clip
  rectangle is EXT wider on each side; the Glide layer moves perspective vertices back by EXT. The mirror (223, -36,
  193 x 120) is its own view and stays in the 4:3 middle.
- Found with a new Glide trace (`NFSPC_GLIDE_CALLERS=<frame>`: triangles grouped by the game's return addresses on the
  guest stack, with their x range): three kinds of screen-space drawing happen inside the main view's 3D pass with
  perspective vertices, and must not be shifted: 2D shapes (0x4c1e20: HUD, mirror frame), the map route (0x49bf60), and
  the sky backdrop (0x489240), which tiles the view rectangle at 0x7cdb98 and is given a rectangle EXT wider on each side
  for its call. The shift ends with the view's 3D part (0x4bc160).
- Before/after (same race moment, 16:9): before, the HUD and map sat at x 0..640 and the sky ended at x 640 with a seam;
  after, HUD, map and mirror are in the 4:3 middle, road, sky and dashboard fill the width.

## 5. The simulation is the same in every setting

`games/nfs3/simtest.c` (hooks: the race loop, the input sampler, the step):
`NFSPC_KEYS` / `NFSPC_PAD` entries `R<seconds>` are applied when the input thread samples the tick they belong to
(race time = ticks since the race loop started / 32), so a scripted race gets the same input at the same steps.
`NFSPC_SIMLOG=1` logs player 1's car ([0x5efac8], the game compares it with [0x5efacc] in split screen) every 100
steps: its float position (+0x98) and a hash of the car (0x9ac bytes; the `rand()` shake words above left out).
`NFSPC_SIMLOG=3` logs the step each race picture shows. `NFSPC_SIMDUMP`, `NFSPC_TEST_FREEZE` as in NFS II SE.

Result (2026-12-07, the scripted Hometown race: gas from 10 s, steering and braking until 40 s, 66 s runs):

| Run | Resolution, aspect | Pictures presented | Car logged at every 100th step | Same as run 1 |
|---|---|---|---|---|
| 1 | 1x 4:3 | 4,151 | 0-2800 | - |
| 2 | 1x 4:3 (again) | 4,153 | 0-2800 | position and hash at all 29 steps |
| 3 | 2x 16:9 | 3,361 | 0-2700 | all 28 |
| 4 | 4x 16:9 | 1,221 | 0-2700 | all 28 |

An earlier matrix (1x 16:9, 2x 4:3, 3x 16:9, 4x 4:3, 4x 16:9, with a hash that still held the shake words) had the
same position at every logged step in every run; its hashes differed from step 2600 on, also between two 1x 4:3 runs.
Memory dumps of two 1x 4:3 runs at step 2600 differ in the car only at +0x8c4..+0x8d3 and +0x920..+0x926, the
`rand()` shake (section 2), which the hash now leaves out. The 4x run draws a fifth of the pictures and keeps the same
car: the game's speed does not depend on the drawing. Every overlay row is proven in a race in
[settings-audit-nfs3.md](settings-audit-nfs3.md).

## 6. Installer

`games/nfs3/game.json` lists `NFS3.EXE` by SHA-1 and the two DLLs as modules; `hooks.txt` the replaced functions.

Checked 2026-12-07 from a build (`NFSPC_BUILD_DIR=<scratch> tools/make_dmg.sh`, deps for macOS 15):
- `tests/dmg_no_game_code.sh`: PASS, also against the NFS SE, NFS II SE and NFS III game folders (101 files, 3,477 known
  hashes, 183 code windows from the 3 executables). The DMG is 5.9 MB.
- Clean install in a throwaway HOME from the PC disc image (`NFSPC_NO_UI=1 NFSPC_IMPORT_ISO=<the .iso>`): game found by
  `NFS3.EXE`'s SHA-1, files copied, lifted and compiled with the Command Line Tools clang (46 files), app assembled: 1 min
  54 s on an M1 Pro.
- The installed app, the same scripted race at 1x 4:3 with `NFSPC_SIMLOG=1`: the car log equals the dev build's at all
  29 logged steps (0-2800).
- The third-party "unpacked" copy (Modern Patch, `nfs3.exe` SHA-1 `93d46b55...`) was refused then (exit 5); it is
  supported since 2026-12-08 (section 12). Choosing its parent folder gives exit 4 (no supported executable at the top).
- The `.bin/.cue` sometimes filed as "NFS III" is the PlayStation disc (`SLUS_006.20`): the importer says it is not one of
  these games (exit 4).

## 7. The owner's recording (2026-12-07, installed app, 306 s)

Frames every 5 s plus the last 20 s every 3 s were reviewed. The recording is a fixed screen region the size of the
window (1392 x 1104 points): after switching to full screen the screen is larger than the region, so the left and right
edges of the picture, the HUD and the settings menu are cut **in the recording only** (the menu's "Settings" title is cut
the same way). That is not a game bug.

| Time | What is seen | Cause | Status |
|---|---|---|---|
| 0-5 s | title movie with dark lines between picture lines | the game's own movie player writes every other line (as on a Voodoo) | as the original; not changed |
| 5-35 s | menus with the mouse | - | fine |
| 35-75 s | race, 4:3 window, 2x | - | fine |
| 75-90 s | in-race Graphics: the game's Wide Screen set On | the game's own option (below) | fixed |
| 95-115 s | overlay: Full Screen, Stretch, FXAA, Sharpening High, Bloom High, Vivid, Resolution 3x, then Aspect 16:9 | - | effects: see section 9 |
| 115-160 s | **light-blue bars at the sides, the race in a smaller box with black bars above and below**; pause menu with light-blue bars; "Ticketed" screen with a bar | the game's Wide Screen and our 16:9 at once (below) | fixed |
| 180-235 s | Aspect 4:3, Display Stretch: the 4:3 race stretched over the 16:10 screen (wide cars) | the player's choice (Display > Aspect Ratio Stretch) | not a bug |
| 200-215 s | in-game View Angle Narrow / Wide | the game's field of view option | works in 4:3 and 16:9 |
| 240-306 s | race 4:3 stretched, FPS counter about 52-58 at 2x | CPU rasterizer at 2x on a busy Mac | section 8 |

### The game's own Wide Screen against our 16:9

The game has two display options of its own: **Wide Screen** (Options > Graphics and the pause menu's Graphics) and
**Screen Size** (keypad - / +, 0x4be970: shrinks the race view). It has **no resolution choice**: VOODOO2A.DLL's
`THRASH_setvideomode` takes a mode index into its own table and opens Glide at 640 x 480 (`[glide] grSstWinOpen 640 x
480` in every run; the `-modes` switch only prints the table). So the Resolution row stays ours and cannot conflict.

Wide Screen is a word in the graphics settings block 0x6fbb4c (at 0x6fbc4c; the menus edit a copy at 0x662ca0, 0x662da0
for this word). When it is on, 0x4be5e0 sets the race view to 640 x 320 at y 80 (height = width / 2: a letterbox, Vert-),
and the sky backdrop 0x489240 is skipped (`cmp [0x6fbc4c], 0; jne`). With our Aspect 16:9 at the same time the view was
not (0, 0, 640, 480), so our 16:9 hooks did nothing, and the sky was not drawn: the 16:9 frame showed the letterboxed 4:3
race with the clear colour (the sky's light blue) at the sides. Reproduced with the unchanged build and the flag set in
config.dat (shot: light-blue bars, black bands above and below).

Fix (`games/nfs3/render.c`, hook 0x4be5e0): the game's Wide Screen is **the** 16:9 switch. 0x4be5e0 and the sky run with
the flag read as 0 (the full 640 x 480 view, the sky drawn), and the flag drives our 16:9 (Hor+, as before). The
overlay's Aspect row has no settings.ini key any more: it reads the game's flag and writes it (live word, the menu copy,
and config.dat at offset 0x10c: config.dat is the 0x20f0 bytes from 0x6fbb40, written by 0x472820, read at start
without a checksum). So the two menus always show the same value and nothing is scaled twice. Split screen keeps 4:3
(the game ignores the flag there too).

Evidence (1x, same scripted race):
- before, flag on + our 16:9: light-blue side bars, letterbox; after, flag on: full 854 x 480 race, sky to both edges;
- overlay Aspect changed in a race (real menu, `NFSPC_OVERLAY_SCRIPT`): log `framebuffer 854 x 480`, watch 0x6fbc4c 0 -> 1,
  config.dat offset 0x10c = 1 after the run; the game loads it at the next start (watch 0 -> 1 at load);
- the pause menu's Graphics > Wide Screen (Enter) switches the picture 640 x 480 <-> 854 x 480 at once.

### 16:9 pause menus

With 16:9 on, the pause menus' panel, title bar and button frames were drawn about 107 px left of their text: the main
view's projection had turned the Glide shift on (it was set by the projection hook and ended only after a race view's 3D
part, 0x4bc160), and the pause screen sets that projection and then draws its panels (through 0x431900, perspective
vertices) without a race view. Fix: the projection hook only records the shift the view needs; 0x4bc160 turns it on
for the view's 3D part and off afterwards, and 0x431900 never shifts. After: panel, buttons and text aligned, the
paused 3D behind them over the whole width. The race picture at a frozen step is unchanged by this (same layout, only
the opponents' standings differ run to run, section 2).

### Gamepad (`NFSPC_PAD`, the virtual pad)

From the title to a race with the pad only (B skips the movie, A through One Player / Single Race / name, d-pad Down x10
to RACE, A), RT drives. In the race Start pauses, d-pad moves, A opens a page (Cameras, Heads Up Display), B goes back to
the pause list, B again resumes the race. 8 d-pad presses 2 s apart gave exactly 8 moves (Continue, Restart, Quit, the
five pages, back to Continue), the same as 8 Down keys: no repeats, no stuck presses. (A headless shot sometimes shows the
frame before the move under load; counting the end position settles it.) The pause menu's mouse pointer rests at the
centre and the game moves it with the keyboard selection; on the in-race Graphics page the row under the pointer is
highlighted when the page opens (Horizon), as in the original.

## 8. Speed (2026-12-07)

The race loop is unchanged: 64 steps a second, one picture per step at 1x. What the player sees is limited by the CPU
rasterizer (`runtime/glide`): menus are paced by the game at 64 frames a second; at 3x one frame takes ~34 ms on the
8 performance cores, so ~30 are drawn and the rest dropped, and all cores stay busy (the owner's app showed 740 % CPU
in a menu after an hour). A GPU Glide path for NFS II SE is the planned fix for that; nothing in the
rasterizer was changed here.

Measured race (Hometown, scripted, race s 12-42; headless; the Mac under other load, load average
about 35, so these are low): game pictures/s, steps/s, and frames actually drawn:

| Setting | Game pictures/s | Steps/s | Drawn fps | ms per frame |
|---|---|---|---|---|
| 1x 4:3 | 47.5 | 58.1 | 46.6 | 12.2 |
| 2x 4:3 | 54.4 | 60.8 | 31.9 | 32.1 |
| 3x 4:3 | 56.7 | 61.7 | 20.6 | 48.8 |
| 4x 4:3 | 52.9 | 60.4 | 9.5 | 105.7 |
| 2x 16:9 | 54.6 | 61.2 | 31.4 | 31.3 |
| 3x 16:9 | 54.3 | 60.9 | 14.6 | 69.1 |

At a load average of 13 the same 1x race drew 64 a second (4 ms a frame) and 3x menus 30 (34 ms).

Steps/s below 64 means the race loop itself fell behind: the raster workers run on GCD at USER_INTERACTIVE QoS and the
game's threads had none. The game thread (host.cpp) and the guest threads (CreateThread, kernel32.c) now start at
USER_INTERACTIVE too. Interleaved runs, old/new, 3x and 4x, twice: game pictures/s 50.5/57.1, 52.7/60.6, 57.8/57.9,
58.7/59.9; p99 gap between pictures 89/63, 102/46, 59/55, 56/50 ms. Better in every pair, but the busy Mac makes it noisy.
NFS SE and NFS II SE rebuilt with and without this change (same lift), 75 s headless with scripted keys through the
menus: no fatal or unhandled message in any run, 290/295 (NFS SE) and 9,414/9,393 (NFS II SE) frames presented. The
keys did not reach a race, so their car logs were not compared.

Simulation: 1x 4:3 twice and 2x 16:9 (the game's flag on): car position and hash identical at all 31 logged steps
(0-3000). At 3x some runs differ, with the unchanged build as well (positions from step 1700 in one run): the game's
`rand()` is shared between drawing effects and the AI (section 2), and a starved game thread draws fewer pictures, so
the AI and the contacts with it can differ. That is not a physics change; on a quieter Mac 2x and 4x matched (section 5).

## 9. Effects

All effect rows default to Off (shared defaults, host.cpp): the default picture is the game's own at 2x. Same frozen
race moment at 2x, each row alone: FXAA at 2x hardly visible; Sharpening Low slightly crisper fences; Bloom Low no
visible change on a daylight track; Vivid more saturated sky. The owner's combination (Sharpening High, Bloom High,
Vivid) washes the bright daylight sky into a haze (and Lens Flare 3 does the same, settings audit): worse than the
original. Recommendation for NFS III: FXAA on and Sharpening Low, the rest off. The defaults were not changed: they are
shared by the three games and host.cpp is being reworked for them.

## 10. Merged build on the GPU (2026-12-08)

The three video-fix branches merged bring NFS II SE's GPU Glide path (Vulkan) to NFS III. NFS III installed
from that DMG in a throwaway HOME (the game folder imported with `NFSPC_NO_UI=1`), then the scripted race (Corvette,
Hometown) in a window on an otherwise idle M1 Pro. Game pictures from `NFSPC_SIMLOG=3` over race seconds 12-42; shown
frames from the GPU's 2-second counts (the display is 60 Hz). Car log against the 1x reference, every 100th step.

| Setting | Car log same | Game pictures/s (median / lowest second) | Shown fps (median / low) | CPU before (drawn fps, busy Mac) |
|---|---|---|---|---|
| 1x 4:3 | 30 of 30 | 64 / 64 | 60 / 56 | 47 |
| 1x 16:9 | 30 of 30 | 64 / 64 | 60 / 56 | |
| 2x 4:3 | 29 of 29 | 64 / 63 | 60 / 58 | 32 |
| 2x 16:9 | 30 of 30 | 64 / 64 | 60 / 58 | 31 |
| 3x 4:3 | 30 of 30 | 64 / 64 | 59 / 58 | 21 |
| 3x 16:9 | 30 of 30 | 64 / 64 | 59 / 56 | 15 |
| 4x 4:3 | 30 of 30 | 64 / 64 | 58 / 55 | 10 |
| 4x 16:9 | 30 of 30 | 64 / 64 | 58 / 55 | |

The 3x run that differed on the CPU (section 8) matches on the GPU: the game thread is no longer starved.

Also checked in the installed app (window shots, `NFSPC_OVERLAY_SCRIPT`): the overlay's Aspect row switched a running
3x race from 1920 x 1440 to 2560 x 1440, sky drawn, no side bars, the dashboard and standings 4:3 in the middle; the
pause menu and its Heads Up Display page centred in 16:9; pad only (`NFSPC_PAD`): Start pauses, one Up moves one item,
A opens, B goes back, B resumes; effects all Off by default.

Defaults now 3x and 16:9, as NFS II SE: the Resolution row's default is 3x, and the game's default graphics settings
(0x472d10, run at the first start without `config.dat` and by its own reset) set the Wide Screen flag. A fresh save
folder raced at 2560 x 1440, 64 game pictures/s, car log 30 of 30; a saved `config.dat` with Wide Screen off stayed 4:3
(1920 x 1440) and kept the flag off.

`NFSPC_SHOT` writes empty files on the GPU path (the frames never reach the host's copy); use `NFSPC_OVERLAY_SHOT`.

## 11. The owner's second recording (2026-12-08, DMG of that day, 320 s)

A Hot Pursuit race (Diablo SV, Hometown, 2 laps) at 4x on a 120 Hz MacBook screen in full screen. Frames every 5 s,
every 1 s over the settings part (0-72 s) and every 0.5 s around the ticket were reviewed.

| Time | What is seen | Cause | Status |
|---|---|---|---|
| 0-72 s | overlay settings (Display: Stretch, Integer Scale, Keep Shape, back to Stretch at 51 s; Resolution 4x; Aspect 4:3 / 16:9), the game's Graphics menu with Wide Screen off and on | - | fine: the two Wide Screen switches agree |
| 75-310 s | race fills the 16:10 screen, the 4:3 HUD slightly tall | Display > Aspect Ratio was set to Stretch at 51 s | the player's choice, not a bug |
| 145-149 s | "Ticketed" scene: the FPS counter shows 35-49; the recording has about 40 pictures/s there and about 57 in the race around it | not found | **open**: not reproduced; a scripted Hot Pursuit race does not get a chase (the scripted car stops against the walls first) |
| race | FPS counter (bottom-left) touches the game's standings box | the counter's corner is fixed and the picture was stretched over the whole screen; with Keep Shape it sits in the bar | cosmetic, the counter is off by default; not changed |
| race | 64 fps on a 120 Hz screen: 7 of every 8 pictures stay 2 refreshes, 1 stays 1 | the game's own 64 Hz picture rate (its simulation step) | as the game; a 60 fps blended layer as in NFS II SE is not done |
| 315 s | **Race Summary: a second table (car stats) in the right bar, outside the 4:3 screen** | the framebuffer stayed 16:9 after the race; the front end draws that panel just past x 640 (where "More..." slides it in from), which the game's 640-wide screen cut off | **fixed** |

Fix: the picture is 16:9 only while the race loop (0x4c4e40) runs; the front end is 4:3 again when it returns
(render.c `sync_wide`, simtest.c). Reproduced in the installed app (that DMG has the same NFS III code as the earlier installed build) by
pausing a race and choosing Quit > Race Results > Yes: the stats panel in the right bar at 2560 x 1440. With the fix the
same screen is 1920 x 1440 with nothing outside it; Race Again returns to 2560 x 1440; the car log at the defaults is
30 of 30 (64 game pictures/s).

## Remaster rows (shared runtime, 2026-12-08)

Details and proofs: [remaster-runtime.md](remaster-runtime.md). Controls remap, pad hot-unplug and rumble (a weak constant force most of the race, stronger on bumps), Anisotropic
Filtering, MSAA, Cut-out Edges (alpha test on ARGB1555 textures), the presets, and Skip Intro Movies (TITLEAV.MAD: main
menu at 7 s). Night (config.dat byte 0x1988): no effect row is harmful. Not verified: rumble felt on a real pad; Skip Intro through a race.

## 12. VEG's Modern Patch build (2026-12-08)

- The owner's installed copy is VEG's NFS3 Modern Patch (the executable says 2016; version not read): `nfs3.exe` SHA-1
  `93d46b5561d30ff74243facd5a2a608dc7f3e7d9`, patched in place (same sections and addresses as the CD's `NFS3.EXE`;
  256 functions changed, 14 import slots reused), `nfs3.ini` instead of `install.win`, data in lower-case `fedata\` and
  `gamedata\`, renderers in `drivers\<name>\` (`glide3x`, `nglide` and `dgvoodoo` hold the same `voodoo2a.dll`, SHA-1
  `dd100a327329ab9c7b8dd33ab3e3a1fdd9b1a62f`, a Glide 3 client), `eacsnd.dll` SHA-1
  `49dfa7157cd829cc175691bb9a4bad6fa910ae4a`.
- game.json `variants` names it: `hooks-modern-patch.txt`, `define` `NFS3_MODERN_PATCH` (its file names, its copy of the
  dashboard rectangle), `modules` (paths inside the game folder; the module is found by file name whatever
  `ThrashDriver` says).
- The CD build's 14 hooked functions are at the same addresses; 7 of them changed, all only wrapped, so the hooks hold. Added:
  - lifter: `bt`/`bts` on memory, `lock xadd`, and `seed <addr>` lines in a hooks file: 21 functions the patch calls
    only through tables inside its code (0x4263f0, 24 entries; 0x445e48, 4 entries), which the scan reads as data;
  - runtime: `GetProcessHeap`, the resource calls on the loaded image (`FindResourceA`, `LoadResource`, `LockResource`,
    `SizeofResource`), `PlaySoundA` (not played), Glide 3 `grGetProcAddress` (no extensions), and `GetProcAddress` on
    the kernel32 handle falls back to another DLL's export of that name (its `voodoo2a.dll` gets `DirectDrawCreate`
    through `GetModuleHandleA("DDRAW.DLL")`).
- No sky (fixed): the patch picks its default graphics by a machine class (0x4f1c70 counts CPU features from cpuid into
  0x5652a4; 0x472d10 reads tables by it). The runtime's Pentium II without MMX was class 0: lowest detail, horizon off
  (0x6fbc2c = 2, so 0x47a880 never builds the sky), and no clouds in any camera. The hook sets the class to 5.
- Smeared 16:9 (fixed): class 5 also makes the patch draw at its largest mode (0x6fbc18 = 0x7fff7fff, here 1600 x 1200),
  where the 16:9 view, made for 640 x 480, smeared the race. The mode pick (0x448398) now always gets 640 x 480, as the
  CD's game; the Resolution row draws it larger. The patch's own resolution choice has no effect in the port.
- "Required files are not found" from the installed app (fixed): the patch sets the current folder to `C:\NFS\` and
  checks `.\fedata\save\`, making it when missing. The installer copies files only, so the copy's empty `fedata\save`
  was not there. Two runtime bugs then stopped it: `CreateDirectoryA` with a trailing backslash made the folder but
  returned failure, and a path under an unknown current folder was looked up without that folder in the game folder but
  not in the save folder, so the made folder was never found. Both fixed in the runtime; retail builds never call
  `CreateDirectoryA`.
- Behaviour that stays: the default camera is chase (CD: in-car); the loading splash (`LoadingSplashTime=5` in
  `nfs3.ini`) flips the screen as fast as it can for 5 s (about 45,000 frames) while it waits.
- Checked (dev build, headless, VEG's `voodoo2a.dll`): boots, menus, scripted race; sky and haze in the in-car and chase
  cameras; 16:9 at 854 x 480 with the dashboard across the width and the HUD and mirror in the middle; the virtual pad
  drives (RT, steering); gas-only race car log identical in two runs (22 checkpoints to step 2100). The steering script
  was not reproducible run to run: the patch's race loop does not run exactly two steps per 32 Hz input tick (ticks
  drift by one), and with the Mac at a load average of 20-40 the retail build's run left its own baseline too.
- DMG (2026-12-08): the no-game-code test passes against this copy too. Clean install from the owner's folder (with its
  `config.dat`) in a throwaway HOME: exit 0; the first DMG's app stopped with "required files are not found" (above),
  the rebuilt one runs the scripted race at 16:9 (27 checkpoints, no error).
- Retail is unchanged: the lifter gives byte-identical C for every retail target (and NFS4's); retail NFS III never
  calls the new runtime paths (API trace); its game code changed only in names (same values).

### Ideas from patched builds (NFS III)

What VEG's Modern Patch adds (its project page, v1.6.1, and the strings and code of `nfs3.exe`), against the retail
port, and whether the retail port could do it with its own hook. None is implemented here.

| Feature of the patch | In the retail port | As our own hook |
|---|---|---|
| HD and widescreen resolutions (5:4 to 16:9), HUD placed for the aspect | partly: Resolution 1-4x and 16:9 races; the HUD stays in the 4:3 middle | yes: move the HUD's corner pieces to the 16:9 edges (the HUD shapes go through 0x4c1e20) |
| Wide View Angle option | no: 16:9 keeps the 4:3 vertical view | yes: a settings row scaling the field of view in the projection hook (0x4bf260) |
| Fog on/off; fog and light beams on DX renderers | fog and beams: yes (the port uses the Voodoo path, where they always worked); no on/off | yes: an on/off row (the fog mode in the Glide layer) |
| Rear view: detail (high/medium/low), camera (in-car or active), better picture | no: the CD's mirror | yes, needs the mirror view's code (0x4bc470 draws it) |
| Better textures and models for other cars and traffic (the CD reduces texture size even at top detail) | no | yes: find the size reduction and skip it |
| Cars with wheels that did not turn | not checked | yes, once the cars are known (VEG's fix is in the changed functions) |
| Loading about 10x faster; a key skips the loading animation | not measured | maybe: measure first; skip-on-key is a small hook |
| Menu keyboard: Tab / Shift+Tab between elements | no | yes, in the menu input code (medium) |
| More music playlist choices (Random All/Fast/Slow/Rock/Techno) | no | yes, a menu table change (medium) |
| Bigger limits: textures to 2048 x 2048, high-poly cars, own heap | no | yes but only for mods; low value with original assets |
| Built-in screenshots (Print Screen, PNG/JPG/BMP) | no | yes, in the host for every port |
| Multi-core, Alt+Tab, minimize, settings in an ini, modern-Windows fixes | not needed: native app, the runtime handles them | n/a |
| Defaults by CPU class; 32-bit menus | not needed (the port sets the top class; the Glide layer draws in 32-bit) | n/a |
| Network ports (1030 legacy, 9803 modern) | network play not supported | n/a |

## 13. Aspect 16:10 (2026-12-08)

The Aspect row has 4:3, 16:10 and 16:9 (as NFS II SE): 16:10 is the same Hor+ widening at another width
(framebuffer 2304 x 1440 at 3x; EXT = (480 x 16 / 10 - 640) / 2 = 64 instead of 106.7), so a MacBook's 16:10 screen
with Display > Aspect Ratio Keep Shape is filled without bars or stretching. 16:9 is unchanged (the same float EXT).

**How the game's Wide Screen maps.** The flag (0x6fbc4c, config.dat offset 0x10c) stays 0 or 1: the game's menus only
know Off/On, and other values are never written to it. On means "widened"; which width is the port's choice, kept in
`wide_shape.ini` (`16:10` or `16:9`) in the save folder next to `fedata/`. So:
- Aspect 4:3 = Wide Screen Off; Aspect 16:10 or 16:9 = Wide Screen On, plus the shape in `wide_shape.ini`;
- the game's own Wide Screen Off gives 4:3 and the row shows 4:3; On gives back the shape last picked in the row
  (16:9 when it was never picked, the default);
- the row reads the flag every time it is shown, so the two menus always agree.
A first start has no `wide_shape.ini` and gets 16:9, as before. `NFSPC_WIDE=2` (tests) forces the flag on at 16:10.

Evidence (build of the previous state + this change, scripted race, window shots):
- `NFSPC_WIDE=1` against `NFSPC_WIDE=2`: framebuffer 2560 x 1440 against 2304 x 1440, car log 30 of 30 against the
  reference in both, and the two car logs identical; 64 game pictures/s in both;
- 16:10 race: the road widened to both edges, the dashboard, mirror, map and standings 4:3 in the middle; the pause
  menu, the Quit Race? box aligned; Quit > Race Results: the Race Summary at 1920 x 1440 (4:3), nothing in the bars;
- a fresh save folder: race at 2560 x 1440 (16:9 default); the game's pause menu Graphics > Wide Screen Off: 1920 x
  1440 and the overlay row reads 4:3; On: 2560 x 1440; the overlay row set to 16:10: 2304 x 1440 at once, the game's
  page shows Wide Screen On, config.dat offset 0x10c = 1, `wide_shape.ini` = 16:10;
- the next start with that save: race at 2304 x 1440; the game's Wide Screen Off: 1920 x 1440, the row reads 4:3; On:
  2304 x 1440 (16:10 again), the row reads 16:10.
Scripting note: the game's pause menus also follow the mouse, and the window opens under the desktop's real cursor, so
scripted Up/Down keys sometimes land on another item (Cameras instead of Graphics); such runs were repeated.

## 14. Workstream D (2026-12-08): 60/120 fps, Ticketed, fog and beams, loading

**60 / 120 fps (fps60.c, row Graphics > Race frame rate: Original (64 fps) / 60 fps / 120 fps, default 60).** Replaced
on 2026-12-09 (section 15). The design of NFS II SE: the game's picture (0x4bc680) is drawn hidden; then pictures at the screen's rate are drawn until
the next step is due, with the words that move smoothly between the last two steps blended (memory copies at the last
three steps) and put back after each picture; the other threads and the timer are held during a picture. The step
clock is the timer callback 0x42dc60 (hooked): the time of each 64 Hz count [0x5efdf8], smoothed (the callback
re-arms every 7-10 ms, which made the blend factor jitter). A step is due when the 64 Hz count is past the step by the
smallest offset seen in the last 64 steps.
- Car log: the first comparison differed at steps 100-300 in car +0x8b4..+0x8bb. Those bytes are render-only (written
  by 0x4bbba0 from the view's 3D part 0x4bc160, read only by the drawing code 0x4b7f80..0x4bbad0), so the per-step
  hash skips them (simtest.c). Then Original, 60 and 120 give 30 of 30 lines, and every step (2955) is equal at 120
  against Original.
- Pacing: steps per ms 0.061-0.067 (ideal 0.064) with the smoothed clock. A judder figure on a quiet machine is not
  done (load average 7-16 during this work).

**Ticketed fps dip (section 11): not reproduced.** Scripted Hot Pursuit races got tickets (about 1:07 and 2:25 in one
run, 2:13 and 2:37 at 4x in others): 64 game pictures/s through every ticket scene on this M1 Pro. GPU pipelines are
made lazily, about 5 per run at 3-6 ms each, none during a ticket; no texture uploads then either. One hitch (64 game
pictures/s but 18-31 shown, about 2300 triangles and 220 draws) came once and did not repeat. The owner's dip may be
their machine or the screen recording.

**Player Car screen abort (fixed, runtime/win32/kernel32.c).** The screen opens "nul" (Windows' null device); the
missing file stopped the game. CreateFileA now opens NUL (any folder, any extension) as /dev/null.

**Fog and light beams: GPU = CPU.** Night is [0x6fd4c8] (config.dat offset 0x1988; 0x478340 then loads
`3TrNNN.hrz`), weather [0x6fd4cc]. A night race (config.dat byte set), frozen at step 260 (`NFSPC_TEST_FREEZE`), shot
on the GPU and with `NFSPC_GLIDE_CPU=1`: headlight beams on the road, tail-light glows, the dark horizon and stars
match; difference 0.13 of 255 on average, and what differs is the opponents' random colours. A daytime race the same
way: 4.1 of 255, again the opponent cars. Setting the weather byte as well gave a clear daytime race (the game resets
it on Hometown or from the menu copy): rain was not checked.

**Loading (loading.c, row Graphics > Fast loading, default On).** RACE (key at 37.0 s) to the race clock took 1.58 s.
A profile (`sample`) of the load put about 1.25 s in 0x4109d0, the menu music's stop: it fades the stream to 0 over
100 audio ticks (0x4e7470 at 0x4109f7) and polls until it ends; reading and unpacking files took about 0.1 s. VEG's
"10x faster loading" targets slow file reads on Windows, which this port does not have. Fast loading makes that one
fade 8 ticks: 0.70 s (two runs each: 38.60 / 38.56 s Off, 37.74 / 37.66 s On). Car log Off = On (32 lines), and On =
the build without the hook.

**Ideas from patched builds:** fog and beams were already right (see above); loading is done. The other rows (Wide
View Angle, HUD at the 16:9 edges, fog on/off, rear view, car textures, menu Tab keys, playlists) are not done.

**Modern Patch build (merge check, 2026-12-08).** Fast loading works as on the CD's executable (0x4109d0 and 0x4e7470
byte-identical). Race frame rate works too: the patch's race loop keeps the game's step logic (the 64 Hz count
[0x5efdf8], the step count [0x7d3684] and the target from [0x560104]); it only drops the wait for the first 64 Hz
count and adds a menu-layer call; its picture function adds the in-race menus' drawing. fps60.c snapshots its data to
0xa1f000 (its larger .bss). One more render-only car field: the patch makes 0x4b90e0 (drawing code, called only from
0x4baf59..0x4bb3c9) read the car's +0x8c0 instead of the global [0x55fe28], so +0x93c..+0x943, which it writes, changes
with each picture; the hash skips it (on the CD it is the same at every picture). Gas-only script (its steering script
does not repeat, section 12): Original, 60, 120 and 16:10 give 30 of 30 equal lines; 60 shows 119 frames per 2 s, 120
shows 208 (the CD build 236). The CD build with the new hash: Original, 60, 120 and 16:10 equal (31 of 31).

## 15. Play-test 2026-12-08 fixes (2026-12-09)

**Light-blue side bars (C1): the game's Screen Size.** The owner's CD build had Screen Size 1024 x 768 (config.dat
0xd8 = width; mode index 0xd4). The race then opened Glide at 1024 x 768 (`grSstWinOpen 1024 x 768`), the views were
1024 x 768, and the 16:9 projection hook (made for 640 x 480) did not apply: the race was 4:3 inside the wide
framebuffer, and the sides showed the clear colour (120, 182, 239), light blue; the pause menu's Graphics page too.
800 x 600 did the same. Not the cause: the order of projection and race start (the projection is set at every picture
from the loop's start, CD and Modern Patch, single race and Hot Pursuit). Fix (render.c): the hook on 0x448210, which
adds a mode to the Screen Size list (CD: eax mode, edx width, ebx height, ecx bpp, one stack argument; Modern Patch:
edx -> width, height), leaves every mode but 640 x 480 out. The list (0x661220, 0x114-byte entries; Modern Patch
0xa18330) then holds one entry, and 0x4482f0/0x4483a0 fall back to it for a saved larger size. Evidence: with config
width 1024, `grSstWinOpen 640 x 480`, framebuffer 2560 x 1440, 16:9 projections; side columns of clear colour: before
640 of 640 rows, after 0. Window matrix (full screen 3456 x 2168, Aspect 4:3 / 16:10 / 16:9 x Keep Shape / Stretch /
Integer Scale): Stretch fills the window, Keep Shape and Integer Scale show black bars only, 0 clear-colour samples in
all 15 shots (front end and race). Modern Patch: the same 6 larger modes left out, 640 x 480, 16:9.

**Screen Size and Resolution (C2).** The game's Screen Size row shows only `640 x 480 x 16 (z)`; the Resolution row's
help says the game's size is fixed and the row sets the real size. The Modern Patch pin (f_00448398) stays.

**Greyed Advanced rows (C3).** By renderer, not by caps: the renderer index (0x7a3a54, from the driver name; Voodoo 2 =
4) gives the bit 0x7a3a58 = 0x10. Perspective and Track Lighting need the software renderers' bits (1, 2), Alpha
Intensity the Direct3D bit (6); Z Buffer follows the mode's z flag, Headlights need Z Buffer. At 640 x 480 (z) Z
Buffer and Headlights are selectable; the others stay greyed as on a real Voodoo 2 (settings-audit-nfs3.md).

**60/120 fps (C4), replacing the word blending of section 14.** Why the old one failed: it blended every word that
moved smoothly on its own. The view camera (0x5dd950 + 0x60 p) is computed by each picture from the camera object
(0x4228e0 via 0x422520), so it was never blended, while the cars were: car and camera a step apart. Now fps60.c blends
only transforms, as floats, read at the end of each step (hook after 0x4c48d0): each player's camera object
([0x5e10b8 + 4 p], else [0x5e10b0 + 4 p]; in-car 0x5e0dd8, chase 0x5e02a0; position +0x14, offset +0x20, rotation
+0x2c) and each car (0x9ac from 0x5e1120: +0x98 position, +0xc0 rotation, +0x124..+0x153, +0x190 rotation and four
corner points +0x1b4..+0x1e3; some change only every other step). A camera change or jump (8 units, about 25 degrees)
is a cut: the game's picture. A late step shows the game's picture; three in 32 hold the game's pictures for at least
1 s and until 64 steps were on time. A blended picture with 15 % and 200 fewer triangles than the picture before ends
blending for the step (the game's first drawing of a step has up to 800 one-off triangles more than any redraw, so it
is no reference).
- Test mode (`NFSPC_FPS60_TEST=k`, headless): k + 1 pictures per step at alpha 0..1, dumped as raw RGB
  (`NFSPC_FPS60_DUMP`); the test sets a swap hook so the CPU path draws each picture before the swap returns (the worker
  thread otherwise shows the picture before). Scanned per step: the car's area and centre must lie between the step
  before and the step (red car; the Modern Patch's car is silver).
- Results: CD single race (k = 4, chase): 498 steps, 283 with the car in view, 0 vanish, 0 out-of-line; CD Hot Pursuit
  (k = 2): 1298 steps, 362 in view, 0 / 0; Modern Patch (k = 4, its chase default): 700 steps, 247 in view, 0 / 0.
  Alpha 1 against the game's own picture: 11.46 % of pixels differ, exactly as much as the game's own picture drawn
  twice (the drawing varies by itself: smoke, particles).
- Car log: Original = 60 = 120, CD 29 of 29 lines, Modern Patch 28 of 28 (race-timed keys only: a camera key pressed at
  a wall-clock time changes the car hash from that step in any mode, positions equal).
- Real time (M1 Pro, 120 Hz window): 60 fps 0.94 pictures a step (ideal 0.9375), 120 fps 1.87 (ideal 1.875); the game's
  picture only at the start and the camera changes (cuts), 0 triangle-check failures; Modern Patch the same.
- Pause at 60/120 (fixed 2026-12-09, found by the merge check; there since the 60/120 interpolation was added): Start in a race showed no pause menu,
  the last race picture stayed, Esc did not resume and no picture came again. While blending, a call at the same step
  drew blended pictures until the next step was due and returned without the game's picture function (0x4bc680); paused,
  the step never moves and the next one is "due" at once, so nothing was drawn and the pause menu (drawn by that
  function) never ran. Fix (fps60.c, as NFS II SE's): when the step has stood for more than 2 step lengths, blending
  ends for that step and the game draws its own pictures; the next step on time blends again. Checked headless, Start
  at race 20 s, Esc later: CD and Modern Patch at 60 and 120 show "Single Race - Paused" (its camera turning) and the
  race clock runs on after Esc (CD 0:09 -> paused -> 0:18 -> 0:24, as at Original); after the pause 1.52 (CD, 120) and
  1.87 (Modern Patch, 120) pictures a step. In races without a pause the rule never fired; car log Original = 60 = 120
  again (CD 29/29, Modern Patch 28/28), 0.94 / 1.87 pictures a step (CD), 0.94 / 1.88 (Modern Patch).

## 16. Play-test 2026-12-09: in-car view, map, View Distance (2026-12-09)

**The map's route beside the map, the dashboard not filling the width, a thin line at its right edge (16:9 and
16:10, chase and in-car).** One cause: the 2D wrappers of section 4 (`unshifted()` in render.c: the shift off for the
call, then put back) nest. The map route (0x49bf60), the 2D shapes (0x4c1e20) and the in-car picture (0x489240) call
the 2D layer 0x431900, which is wrapped too; the inner wrapper put the shift (-EXT) back when it returned, so the rest
of the outer call drew EXT to the left: the route left of its box (the box itself is drawn before), the dashboard tiles
from -2 EXT to 640 (the right EXT columns showed the road), and the dashboard's last column made the vertical line at
x 640 + EXT. Fix: a depth count; only the outermost call puts the shift back. At 4:3 the shift is 0 and nothing changes.

**The in-car view in 16:9/16:10.** The dashboard (0x489240) tiles its picture over the widened view rectangle (section
4), so the whole cockpit (dashboard, wheel, gauges) is stretched across the width: 1.2x at 16:10, 1.33x at 16:9,
filtered as any texture, with no repeated or smeared edge columns. The top HUD panels, the mirror and the standings
stay 4:3 in the middle, as before. Not done: an unstretched cockpit (it would have to be cut at the top and bottom).

**Tachometer and speedometer needles.** 0x4880b0 (called by 0x489240) places and sizes the two big needles with one
scale, the rectangle's width / 640 (0x53b69c = 1/640), for x and y; over the widened rectangle they were 1.2x/1.33x too
long and too low (before this change they showed below the steering wheel, after the nesting fix not at all). The
small gauges' needles (0x488470) scale x by width / 640 and y by height / 480 and were right. Fix (render.c,
`f_004880b0`, both builds; the Modern Patch reads its rectangle copy at 0x7a2750): the call gets the 4:3 width and the
two dials' x (0x792040, 0x792068) stretched as the dashboard is, so the needles turn about the stretched dials' centres
at their 4:3 size.

**Evidence** (scripted Hot Pursuit race, Corvette, Hometown, in-car, frozen at step 1000, 2x; CD `NFS3.EXE` and the
Modern Patch `nfs3.exe`; before = 0.1.0, after = this branch): at 16:9 and 16:10, before: route left of the map box,
dashboard ending EXT short of the right edge with the road showing, vertical line at x 640 + EXT, big needles missing
or below the wheel; after: route inside the box, dashboard to both edges, no line, needles on the dials. 4:3: the
same picture apart from the race's own variation (opponent, camera shake). Car log, before against after: CD the same
at every 100th step (10 of 10, every aspect); Modern Patch the same positions (10 of 10), its car hash differs between
any two runs, also two runs of 0.1.0. Window shots (GPU, CD, frozen at step 1000; 16:9 in a 16:10 window and 16:10 in a 16:9 window): Keep Shape shows the
wide picture with black bars only, Stretch fills the window; in all four the route is in its box, the dashboard reaches
both edges with no line, the needles are on their dials; 4:3 Keep Shape unchanged.

**View Distance (the LOD wish).** The game's Advanced Graphics row View Distance (0x6fbc28, config "viewlevel": 0
Full, 1 Far, 2 Medium, 3 Close; text ids 184..181) sets each view's distances (0x41d620): the far distance (500; blocks
beyond are not drawn) and two LOD distances, 110 and 150 at Far (day; night and split screen smaller). 0x41aa60 picks
each track block's polygon set by its distance: high within 110, medium to 150, low beyond, so at Far the road and
scenery change shape about 110 ahead: the pop-in. Full puts both LOD distances at 500: every drawn block at high
detail. The CD picks Far for its fastest machine class (0x472d10, table index 4); the Modern Patch's top class picks
Full. Safe: the distances are only read by the drawing code (the block loop at 0x41ce00 and 0x41aa60); car log Far
against Full (test switch `NFSPC_TEST_VIEWLEVEL`, removed again) the same at steps 1000 and 1500 frozen (CD 10 of 10
and 15 of 15, Modern Patch positions 10 of 10); in a 45 s race the two differ no more than two Far runs do (the car
stuck at a fence, opponents vary). Triangles in a race picture at about the same moment: 2910 at Far, 4334 at Full (+49 %). Speed, window, GPU,
4x 16:9, M1 Pro with other work running (load 11-17), median shown fps of the last 25 s, runs interleaved: Far 63.9 and
63.0, Full 57.1 and 63.8. Not proven "not slower", so the default stays the game's (Far on the CD, Full on the Modern
Patch) and the README points to Full. To do: measure on a quiet Mac; if Full holds 64, make it the CD's default in
`f_00472d10` (a saved `config.dat` keeps the player's choice). Not raised beyond Full: the far distance (500) also ends
the blocks drawn and the fog; changing it is outside the game's own choices and was not tried.

**Seen, not changed:** in 16:9/16:10 the start-light bar under the mirror sits EXT left of the mirror (already so in
0.1.0; kept as the play-test asked).

## Environment variables (tests)

`NFSPC_SCALE=1..4`, `NFSPC_WIDE=0|1|2` (forces the game's Wide Screen flag; 2: on at 16:10), `NFSPC_RENDER_TRACE=1` (each projection and clip rectangle),
`NFSPC_GLIDE_CALLERS=<frame>`, `NFSPC_GLIDE_STATS=1`, `NFSPC_GLIDE_TRACE=1|2|3`, `NFSPC_SIMLOG=1|2|3`,
`NFSPC_SIMDUMP=<steps>`, `NFSPC_TEST_FREEZE=<step>`, `NFSPC_KEYS` / `NFSPC_PAD` with `R<seconds>`,
`NFSPC_WATCH=addr,...[@ms]`, `NFSPC_TRACE_API=1|2`, `NFSPC_FPS60=0|1|2` (Original, 60, 120),
`NFSPC_FPS60_TRACE=1|3|4`, `NFSPC_FPS60_TEST=k`, `NFSPC_FPS60_DUMP=<file>`, `NFSPC_FAST_LOAD=0|1`.

## Not done / not verified

- Modern Patch build: its own resolution menu does nothing (the port keeps 640 x 480); a player's `config.dat` from the
  patch was not tried; the steering script is not reproducible on it (section 12).
- 60 / 120 fps: judder on a quiet machine not measured; the in-car view has no car to scan (camera and cars are blended
  together by design); split screen (camera of player 2) not run (sections 14, 15).
- The owner's Ticketed dip not reproduced; rain/weather not compared GPU against CPU (section 14).
- 3x and 4x draw far below 64 fps on the CPU rasterizer (section 8, headless runs); in a window the GPU path holds
  about 60 (section 10).
- 16:9/16:10 in-car view: the cockpit is stretched, not redrawn at its own shape; the start-light bar sits EXT left of
  the mirror; split screen's in-car views and other cars' dashboards were not checked (section 16).
- Network play, force feedback, the software and Direct3D renderers (`SOFTTRIA.DLL`, `D3DA.DLL`), Hot Pursuit mode,
  split screen and other track/camera combinations beyond Hometown with the cockpit view were not each checked.
