# Need for Speed III: Hot Pursuit (PC): how the port works

The 3Dfx path of NFS III (`NFS3.EXE` with EA's THRASH renderer `VOODOO2A.DLL` over Glide 2.x) as a native Mac app by static
recompilation. The translator, the Windows layer, the Glide layer on Metal, the settings menu and the installer are the porting
kit's shared code (`engine/pc/`, `tools/recomp/`, `overlay/`, `installer/`). The game's own part is `games/nfs3/`. Movies, menus
and races play with keyboard and gamepad, in 1x to 4x and in 4:3, 16:10 or 16:9. Facts about the original files:
[RESEARCH-nfs3.md](RESEARCH-nfs3.md). Settings: [settings-audit-nfs3.md](settings-audit-nfs3.md).

## The programs

| What | Pin |
|---|---|
| `NFS3.EXE` (CD) | 1,589,248 B, SHA-1 `87872783b8d09a27ae5a1b2a7de4f69b7fbb4a39` |
| `VOODOO2A.DLL` | 93,382 B, SHA-1 `a746041bc486f50c44f7326feb5a9391143ab874` |
| `EACSND.DLL` | 42,496 B, SHA-1 `78c229d8eeb481c6dc5ba8bc0c3afa6f39ddb1ab` |
| VEG's Modern Patch build | `nfs3.exe` and its two libraries: [below](#vegs-modern-patch-build) and `games/nfs3/game.json` |

The game picks its renderer by the registry value `Thrash Driver` (`SOFTWARE\Electronic Arts\Need For Speed III`);
`games/nfs3/nfs3.c` sets it to `voodoo2a.dll`. NFS3.EXE loads it with `LoadLibraryA` and takes the `_THRASH_*` exports with
`GetProcAddress`; VOODOO2A.DLL loads `glide2x.dll`, which is the shared Glide layer.

`hooks.txt` (and `hooks-modern-patch.txt`) name the functions that `games/nfs3/*.c` replaces or wraps.

## Lift and boot

The CD's `NFS3.EXE` gives 4,972 functions, none refused. `EACSND.DLL` (209 functions) and `VOODOO2A.DLL` (386) are lifted as
modules at 0x10800000 and 0x10a00000 (`win32_load_module`). `rdtsc` and `cpuid` are translated; `cpuid` reports a Pentium II
without MMX (FPU, TSC, CX8, CMOV). MMX instructions (`movq`, `movd`, `paddsw`, ...), `fnsave`/`frstor` and `int3` stop the
program with a message; no run has reached one.

| Symptom | Cause | Fix |
|---|---|---|
| Invalid C (`0x-1100u`) | capstone gives `enter`'s size as a negative number | the lifter takes the immediate & 0xffff |
| "files are corrupted; please re-install" | the game reads its own `FileVersion` (`GetFileVersionInfoA`, `VerQueryValueA`) | `engine/pc/win32/version.c`: RT_VERSION from the PE resources (ANSI copies of the strings in the block's second half, as Windows 9x) |
| `install.win` missing | the original installer's output: a path table read at start (0x4a6e10, 128-byte lines at 0x7a2634) | `nfs3.c` writes it to the save folder when missing; the layout is in the file's comment |
| "DirectX 5 drivers must be installed" | `QueryInterface` for IDirectDraw2 and IDirectDrawSurface3 | `ddraw.c`: both interfaces (IDirectDraw2's `SetDisplayMode` with 5 arguments, `GetAvailableVidMem`) |
| `grSstQueryBoards` and other imports missing | VOODOO2A.DLL uses Glide 2.4x calls | `engine/pc/glide/glide.c`: `grSstQueryBoards`, `grSstVRetraceOn`, `grSstControl`, `grSstScreenWidth/Height`, `grBufferNumPending`, `grHints`, `grTexLodBiasValue`, `grAADrawTriangle`, `grAADrawLine` |
| No title movie | `install.win` line 1 "remote" skips the title movie (0x6fbb54, checked at 0x47312b) | line 1 is "local" |
| Hang when a movie starts | the movie thread's handshake (0x4fb92f / 0x4fbdd1) uses `PulseEvent`; a set, sleep, reset let the woken waiter see it reset | `kernel32.c`: `PulseEvent` hands the pulse to the threads waiting at that moment (all for a manual-reset event, one for auto-reset), then resets |
| Movie frames not shown | the movie player writes the front buffer through the LFB and never swaps | `grLfbUnlock` of buffer 0 draws and presents |
| "savefileadr OPEN FAILED config.dat" | the game writes `fedata\config\config.dat` into a folder that does not exist yet in the save folder | `CreateFileA`: a new file in the save folder gets its parent folders |
| "OPEN FAILED cnteng.bnk" | the speech line of `install.win` needs the language folder (`audio\speech\english\`) | `install.win` |
| The Player Car screen stopped the game | it opens "nul", Windows' null device; no such file | `CreateFileA` opens NUL (any folder, any extension) as `/dev/null` |

Lesson: the movie dark lines between picture lines are the game's own player (every other line, as on a Voodoo), not a fault.

## How a race runs

- Threads: the main loop (0x4a3690 calls the race loop 0x4c4e40), a timer thread (0x48eb90; the WinMM one-shot callback 0x48ed30
  re-armed every 7-10 ms; the game's 128 Hz timer callback is 0x42dc60), the window's message pump (0x4cd4e0, window procedure
  0x4cd2d0), and an input thread (0x42dc20) that waits on the timer's event and samples the controls (0x48f550).
- Ticks: the input sampler runs 32 times a second and builds a 32-bit action mask per tick into a ring of 32 at 0x79c2b8 (index
  [0x79c4ac] & 31); [0x560104] counts the sampled controls the race has got. The race loop runs **two simulation steps per tick**
  (0x4c48d0, 64 a second, counted in [0x7d3684]) and draws one picture (0x4bc680: main view and mirror through 0x4bc470) when it
  has caught up.
- **A race draws 64.0 different pictures a second**, each of another step (measured: full screen, 3x, 16:10, over 70 s; none of
  4,467 steps without a picture). Eight steps in a row, each frozen at 1x: 27 to 48 % of the pixels differ from one to the next,
  and the car's place changes in every one. So the port adds no in-between pictures. The pause menu draws about 120 a second
  (median). On a 120 Hz screen 7 of every 8 race pictures stay 2 refreshes and 1 stays 1.
- The game thread and the guest threads start at macOS's highest user quality of service (`window.mm`, `kernel32.c`). A starved
  game thread lets the race loop fall behind its 64 steps.
- After a heavy crash the loop switches to a replay state ([0x7cda58] = 2, 0x426680) for a few seconds.
- The C library's `rand()` (0x4eb1fc) is shared: a car effect (0x4295a0, a random shake in the car at +0x8c4..+0x8d3, added into
  +0x920/+0x924 by 0x42a7d0) uses it, and so do the menus, the effects and the AI. So these words differ between two runs, and the
  opponents' places differ too; when a busy Mac draws fewer pictures, the AI and the contacts with it can differ. That is not a
  physics change.

## Controls

The keyboard comes as window messages. Player 1's 13 controls are words at 0x6fd20c (player 2's at 0x6fd240): steer right, steer
left, gas, brake, handbrake, shift up, shift down, camera, horn, look behind, reset car, spike strip, headlights. A control is
`04 <scan code> 00 <char>` (key), `02 <button> 00 0j` (button of joystick j, top nibble), or `01 <b> <a> <axis | j << 4>` (axis
value v = 0..255: a < b gives (v - a) * 2 between them, or v itself when a is 0; a > b gives (a - v) * 2). The game saves them in
`config.dat`.

With no `config.dat`, 0x4904f0 sets the default controls: the keyboard, or with a DirectInput joystick one of the game's presets
(by name, else by type), which on our pad steers and accelerates with the left stick. `nfs3.c` hooks 0x4904f0 and, when player 1
got a joystick preset, writes the layout of the other ports: left stick steers, RT gas, LT brake (both 0..255), A handbrake, RB/LB
shift, Y camera, X look behind, left stick press horn, Back reset, right stick press spike strip, L key headlights. Menus: A =
Enter, B and Start = Esc, d-pad = arrows. The menu's Controls page lists them and can change them; the game's Options > Controls
changes them too.

Checked with a virtual pad (`NFSPC_PAD`): from the title to a race with the pad only; RT accelerates at the same step as the Up
key, LT brakes to 0 mph, the stick steers; Start pauses, A opens a page, B goes back and resumes; 8 d-pad presses give 8 moves.

## The picture

### Resolution

The Glide layer draws every frame (menus, movies, races) at 1 to 4 times 640 x 480 (`render.c`, row Resolution Scale, default 3x).
The game and VOODOO2A.DLL keep their 640 x 480 coordinates. The drawing is on Metal; without a window, or with
`NFSPC_GLIDE_CPU=1`, the CPU draws (tests). Every Metal pipeline is made before the first picture, those of the game's own draw
settings from `glide_settings.h`. A setting that is not listed is drawn with the general function and named in the log: add it.

The game's own **Screen Size** row holds 640 x 480 only. VOODOO2A.DLL's table also offers 800 x 600, 1024 x 768 and others (the
Modern Patch more), and a race at such a size opened Glide at that size: the 16:9 view, made for 640 x 480, did not apply, and a
wide race showed a 4:3 picture with light-blue side bars (the clear colour). The hook on 0x448210 (adds one mode to the list; CD:
eax mode, edx width, ebx height, ecx bpp, one stack argument; Modern Patch: edx -> width, height) leaves every other mode out. The
list (0x661220, 0x114-byte entries; Modern Patch 0xa18330) then holds one entry, and 0x4482f0/0x4483a0 fall back to it for a
saved larger size. The CD's race setup (0x4a3400) sets the mode through 0x4bef50; the views (0x4be5e0) take its size (0x7cdae0).
The `-modes` switch of the game only prints the renderer's table.

### 16:9 and 16:10 (Hor+)

The game projects each view with 0x4bf260 (stdcall: x0, y0, width, height, fov h, fov v, flip; centre at 0x5600a4) and clips with
0x4bf1b0 (x0, y0, x1, y1, near, far; bounds at 0x7d34fc..0x7d350c). For the main view (0, 0, 640 x 480) the centre moves right by
EXT and the clip rectangle is EXT wider on each side; the Glide layer moves perspective vertices back by EXT. EXT is 106.7 for
16:9 and 64 for 16:10. Focal lengths are not touched: the vertical view and the simulation are those of 4:3. The mirror (223, -36,
193 x 120) is its own view and stays in the 4:3 middle. Split screen ([0x6fd3b0] = 1) stays 4:3.

Screen-space drawing with perspective vertices must not be shifted:

| Routine | Draws | What the port does |
|---|---|---|
| 0x4c1e20 | 2D shapes: HUD, mirror frame | not shifted |
| 0x49bf60 | the map's route | not shifted |
| 0x431900 | 2D menu layers (pause menus), also called by the two above | not shifted |
| 0x489240 | the sky backdrop and the in-car dashboard, tiled over the view rectangle at 0x7cdb98 (Modern Patch: its copy at 0x7a2750, 641 x 481) | given a rectangle EXT wider on each side for its call, not shifted |

- The shift is on only while the view's 3D part is drawn (0x4bc160). The projection hook only records it: the pause menus set the
  main view's projection and then draw their panels with perspective vertices and no race view.
- These calls nest, so a depth count lets only the outermost one put the shift back. An inner one that restored it left the route
  left of the map box, the dashboard short of the right edge and a thin line at x 640 + EXT.
- Needles: 0x4880b0 places the tachometer and speedometer needles with one scale, the rectangle's width / 640 (0x53b69c), for x
  and y; over the wider rectangle they were too long and too low. The hook gives the call the 4:3 width and stretches the two
  dials' x (0x792040, 0x792068). The small gauges' needles (0x488470) scale x and y apart and need nothing.
- The cockpit picture is stretched to the width (1.2x at 16:10, 1.33x at 16:9). The top panels, mirror and standings stay 4:3 in
  the middle.

Lesson: find such routines with `NFSPC_GLIDE_CALLERS=<frame>` (the frame's triangles grouped by the game's return addresses, with
their x range).

### The game's Wide Screen is the 16:9 switch

The game has its own **Wide Screen** option (Options > Graphics, and the pause menu's Graphics): a word at 0x6fbc4c in the
graphics settings block 0x6fbb4c (the menus edit a copy at 0x662ca0, 0x662da0 for this word). When on, 0x4be5e0 sets the race view
to 640 x 320 at y 80 (a letterbox) and the sky 0x489240 is skipped. The port runs both with the flag read as 0 and uses the flag
for its own wide view. So the game's menu and the port's **Aspect Ratio** row are one switch and never scale twice.

- The flag stays 0 or 1. Which width "On" means (16:10 or 16:9, the default) is kept in `wide_shape.ini` in the save folder.
- The row writes the live word, the menu copy and `config.dat` at offset 0x10c (`config.dat` is the 0x20f0 bytes from 0x6fbb40,
  written by 0x472820, read at start without a checksum).
- The port's default is 16:9: the hook on 0x472d10 (the game's default graphics settings: first start without `config.dat`, and
  its own reset) sets the flag. A saved `config.dat` with Wide Screen off stays 4:3.
- The picture is wide only while the race loop (0x4c4e40) runs. The front end draws panels just past x 640 (Race Summary's car
  stats, slid in by "More..."), which a wide framebuffer showed in the right bar.

## Loading

After RACE, 0x4109d0 (the menu music's stop) fades the stream to volume 0 over 100 audio ticks (0x4e7470 with eax 100, edx 0, at
0x4109f7) and polls until it ends (0x4e74f0, 0x4e7630). A profile of the load put about 1.25 s there and about 0.1 s in reading
and unpacking files. **Fast Loading** (`loading.c`, default On) makes that one fade 8 ticks: RACE to race clock 1.58 s -> 0.70 s,
car log the same with it off.

## The simulation is the same in every setting

`games/nfs3/simtest.c`: `R<seconds>` entries of `NFSPC_KEYS` / `NFSPC_PAD` are applied when the input thread samples their tick
(race time = ticks since the race loop started / 32), so a scripted race gets the same input at the same steps. `NFSPC_SIMLOG=1`
logs player 1's car ([0x5efac8]; cars are 0x9ac bytes from 0x5e1120) every 100 steps (2: every step): its float position (+0x98)
and a hash of the car. The hash leaves out what does not belong to the simulation:

| Car offset | Why |
|---|---|
| +0x8c4..+0x8d3, +0x920..+0x927 | the `rand()` shake |
| +0x8b4..+0x8bb | written by the race view's drawing (0x4bbba0) and read only by it |
| +0x93c..+0x943 | written by 0x4b90e0 (drawing); the Modern Patch makes it read the car's +0x8c0, so there it changes with each picture |

On a real clock two runs can differ on a busy Mac: the race clock is a timer thread, the loading draws the opponents from a tick
count (0x6fd3b4), and menus and effects use up `rand()` with every picture. `NFSPC_TEST_LOCKSTEP=1` lets the race pictures drive
the clock and fixes both start values. It is a test aid: it says nothing about pacing, and the pause menu does not work with it.

## VEG's Modern Patch build

An installed game with VEG's NFS3 Modern Patch: `nfs3.exe` (patched in place, the CD's sections and addresses), `nfs3.ini`
instead of `install.win`, data in lower-case `fedata\` and `gamedata\`, renderers in `drivers\<name>\`. SHA-1: `nfs3.exe`
`93d46b5561d30ff74243facd5a2a608dc7f3e7d9`, `eacsnd.dll` `49dfa7157cd829cc175691bb9a4bad6fa910ae4a`, `voodoo2a.dll`
`dd100a327329ab9c7b8dd33ab3e3a1fdd9b1a62f` (the same file in `glide3x`, `nglide` and `dgvoodoo`; a Glide 3 client). The port
takes it from `drivers\glide3x\` whatever `ThrashDriver` says. It gives 5,018, 209 and 398 functions.

`game.json` `variants` names it, with `hooks-modern-patch.txt` and the define `NFS3_MODERN_PATCH`. The 14 functions hooked in the
CD build are at the same addresses; the patch changed 7 of them and the hooks only wrap, so they hold.

What it needed:

- Lifter: `bt`/`bts` on memory, `lock xadd`, and `seed <addr>` lines for 21 functions the patch calls only through tables inside
  its code (0x4263f0, 24 entries; 0x445e48, 4 entries), which the scan reads as data.
- Runtime: `GetProcessHeap`, resource calls on the loaded image (`FindResourceA`, `LoadResource`, `LockResource`,
  `SizeofResource`), `PlaySoundA` (not played), Glide 3 `grGetProcAddress` (no extensions), and `GetProcAddress` on the kernel32
  handle falls back to another DLL's export (its `voodoo2a.dll` gets `DirectDrawCreate` through `GetModuleHandleA("DDRAW.DLL")`).
- **No sky:** the patch picks default graphics by a machine class (0x4f1c70 counts CPU features from `cpuid` into 0x5652a4;
  0x472d10 reads tables by it). Without MMX the class was 0: lowest detail, horizon off (0x6fbc2c = 2, so 0x47a880 builds no
  sky). The hook on 0x4f1c70 sets class 5.
- **Smeared 16:9:** class 5 also makes the patch draw at its largest mode (0x6fbc18 = 0x7fff7fff). The hook on 0x448398 (mode
  pick) always asks for 640 x 480; the Resolution Scale row draws it larger. The patch's own resolution choice has no effect.
- **"Required files are not found":** the patch sets the current folder to `C:\NFS\` and checks `.\fedata\save\`, making it when
  missing (the installer copies files only). `CreateDirectoryA` with a trailing backslash returned failure, and a path under a
  current folder the runtime did not know was looked up differently in the game and save folders. Both fixed in the runtime.

It behaves otherwise than the CD build: the default camera is chase (CD: in-car), and the loading splash
(`LoadingSplashTime=5` in `nfs3.ini`) flips the screen as fast as it can for 5 s.

## The same race steps as 0.1.2

The CD's `NFS3.EXE` lifts to the same C as with 0.1.2 (4,972 functions, compared file by file). Test race: Corvette, Hometown,
class B, 8 cars, scripted keys, `NFSPC_TEST_LOCKSTEP=1` in both versions (the same patch was put into a copy of 0.1.2; two of its
runs are then equal). "All cars" is the memory of the 8 cars at steps 100, 500, 1000, 1500, 2000 and 2495 without the words of the
shake and of the drawing.

| Check against 0.1.2 | Result |
|---|---|
| 4:3 without a window; 16:9 and 2x 16:9 without a window; Metal window at the game's own size | player's car equal in 2,496 of 2,496 steps, all cars equal, in each |
| Driven along the road by keyboard for 55 s; menus and race with the pad only (with and without a window) | player's car equal in 3,991 of 3,991 steps |
| Modern Patch build, the same test race | player's car equal in 996 of 996 steps; all cars equal at steps 100, 500, 995, 1000 |
| Race picture at 1x 16:9, CPU drawing, steps 400 and 1500 | 0 of 409,920 pixels differ |
| The window at 1x 16:9 (1708 x 960 pixels), step 400 | 19 of 1,639,680 pixels differ, by 1 of 255 at most |
| Pause and resume six times, real clock | 6 of 6; sound silent in the pause and back after it |
| Main Menu, Options and its pages, the Exit question (CPU drawing) | same pages, rows and values; where the picture stands still the six pages differ in 0 pixels, Main Menu in 20 and Options in 17 pixels (cause not known) |
| Sound of the menu and a race start | about as loud second by second (RMS 13,000 to 16,000 after the start); a shared piece is found sample for sample |

What players' old files do:

- A 0.1.2 save (another car, Wide Screen on, `wide_shape.ini` 16:10) opens with the same car and picture shape; 296 of 296 steps
  equal; afterwards only the tick count in `config.dat` differs, as between two runs of 0.1.2.
- `settings.ini`: 29 of 29 changed values kept; a second start changes nothing. A saved `race_fps` is read by no row; with 60 or
  120 in the file the race is the same as without it (2,495 steps and 10 pictures).
- `controls.ini`: pad swaps, stick swap and key swap apply the same; the file is not rewritten.

## Environment variables (tests)

| Variable | What it does |
|---|---|
| `NFSPC_SCALE=1..4` | Resolution Scale for this run |
| `NFSPC_WIDE=0\|1\|2` | forces the game's Wide Screen flag (2: on at 16:10) |
| `NFSPC_FAST_LOAD=0\|1` | Fast Loading for this run |
| `NFSPC_RENDER_TRACE=1` | logs each projection, clip rectangle and left-out screen mode |
| `NFSPC_SIMLOG=1\|2\|3` | car log every 100 steps; 2: every step; 3: also the step each race picture shows |
| `NFSPC_SIMDUMP=<step,...>` | writes the game's data and 16 MB of the heap at those steps |
| `NFSPC_TEST_FREEZE=<step>` | stops the game thread at that step (a still picture) |
| `NFSPC_TEST_LOCKSTEP=1` | the repeatable race (above) |
| `NFSPC_GLIDE_CPU=1`, `NFSPC_GLIDE_STATS=1`, `NFSPC_GLIDE_TRACE=1\|2\|3`, `NFSPC_GLIDE_CALLERS=<frame>` | the Glide layer |

The others (`NFSPC_KEYS`, `NFSPC_PAD`, `NFSPC_SHOT`, `NFSPC_WATCH`, ...): [development.md](development.md#diagnostics).

## Open and not verified

- Not verified against 0.1.2: other tracks, cars, views, weather and night, split screen, Hot Pursuit mode, a race to its end,
  changing values on the pages of Options, the inner pages of the pause menu, records and tournaments, sound by ear, the installer,
  and the settings rows that the [audit](settings-audit-nfs3.md) does not mark proven.
- Speed on Metal was measured at one setting (3x, 16:10). Fog, light beams, night and rain were not compared between Metal and CPU
  drawing.
- "Ticketed" scene: the FPS counter once showed 35-49 (4x, full screen). Not reproduced: scripted Hot Pursuit races
  got their tickets at 64 pictures a second. Cause not known.
- 16:9 and 16:10: the start-light bar under the mirror sits EXT left of the mirror; the cockpit is stretched, not redrawn at its
  own shape; split screen's in-car views and other cars' dashboards were not checked.
- **View Distance** (0x6fbc28, `viewlevel`: 0 Full, 1 Far, 2 Medium, 3 Close) sets each view's distances (0x41d620): the far
  distance (500) and two detail distances, 110 and 150 at Far. 0x41aa60 picks each track block's polygon set by its distance, so
  at Far road and scenery change shape about 110 ahead (pop-in). Full puts both at 500 (+49 % triangles in one race picture; car
  log the same). The CD picks Far for its fastest machine class (0x472d10), the Modern Patch's top class picks Full. The
  cost of Full is not measured. The far distance also ends the drawn blocks and the fog and was not changed.
- Modern Patch: a player's `config.dat` from the patch was not tried; on a real clock its race loop does not run exactly two
  steps per input tick (ticks drift by one), so a steering script does not repeat.
- Network play, the software and Direct3D renderers (`SOFTTRIA.DLL`, `D3DA.DLL`) and force feedback of a wheel are not ported or
  not checked.
- Ideas from VEG's patch that are not done: HUD corner pieces at the wide edges (the HUD shapes go through 0x4c1e20); a wider view
  angle (projection hook 0x4bf260); fog on/off; rear-view detail and camera (0x4bc470); full-size textures for other cars and
  traffic; Tab keys in menus; more music playlist choices; built-in screenshots.
