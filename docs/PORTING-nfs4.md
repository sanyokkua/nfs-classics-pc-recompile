# Need for Speed: High Stakes (PC): port log

Status: version 0.2.0, partly tested. Each problem below has its cause, the fix as it is in the code, and the evidence. What is proven against
0.1.2 on the Metal renderer is in [section 11](#11-version-020); checks in sections 1 to 10 that are not named there are not
repeated on 0.2.0. Every number is measured on an M1 Pro; unverified items say so.

The 3Dfx path of NFS High Stakes (`nfs4.exe` of VEG's Modern Patch, with EA's THRASH renderer `VOODOO2A.DLL` over Glide 3.x) runs as a native Mac
app by static recompilation, on the porting kit's x86 translator and Windows layer, with Glide drawn by Metal.
Dossier: [RESEARCH-nfs4.md](RESEARCH-nfs4.md) (identity, engine, decision). The installer takes the executable in `games/nfs4/game.json` and
refuses others.

## Sources (pinned)

| What | Where | Pin |
|---|---|---|
| Translator | the kit's `tools/recomp/` | `kit.lock` |
| Runtime | the kit's `engine/pc`: `x86`, `win32`, `glide` (Glide 2 and 3 front ends), `host` | `kit.lock` |
| Game | `nfs4.exe` (VEG's Modern Patch) SHA-1 `42de6dfda4a5f86d7b83474bb4f64af8fa5e1b98`; `drivers/glide3x/voodoo2a.dll` SHA-1 `3696b8e70e460d25cafaa834cabeb37853be1a49`; `eacsnd.dll` SHA-1 `7f34e53aca6c51cd73a56cfe93bea469eef2b8b2` (the disc's) | `games/nfs4/game.json` |

The installer translates `nfs4.exe`, `eacsnd.dll` and `voodoo2a.dll` from the player's game folder (the files are not changed); the program loads
its data, imports and resources from them. `eacsnd.dll` is loaded at `0x10800000` (its own base is the game's, 0x400000), `voodoo2a.dll` at
`0x10a00000`.
The game picks its renderer by the registry value `Thrash Driver`; `games/nfs4/nfs4.c` sets it to `voodoo2a.dll`. VOODOO2A.DLL loads
`glide3x.dll` with `LoadLibraryA` and takes every call with `GetProcAddress`: the port's Glide 3 front end.

**Addresses.** The port's addresses are those of `nfs4.exe` (`games/nfs4/addr.h`, `hooks.txt`). Where this log says "CD build", the address is of
the retail CD's executable, which the port does not take.

## 1. Boot

| Symptom | Cause | Fix |
|---|---|---|
| "files are corrupted; please re-install", then abort | missing installer registry values: App Paths `Path`, `1.0\instLev`, `SrcDrive`, `Language`, `Variant`; `Thrash Driver`, `D3D Device`, `3D Device Description` | `nfs4.c` `game_setup` writes them (meanings in its comment) |
| glide3x imports missing | VOODOO2A.DLL of NFS4 is a Glide 3 client | `engine/pc/glide`: Glide 3 front end (LOD = 8 - log2, aspect = 3 - aspect3, `grVertexLayout` (XY@0, Z@8, Q@12, PARGB@16, ST0@24 in this game), `grGet`/`grQueryResolutions` in bytes, `grTexDownloadTable(type, data)`, `grLfbWriteRegion` with its pixel-pipeline argument, `grTexDownloadMipMapLevelPartial` data at the first row, fog modes remapped) |
| R6002 "floating point not loaded" in VOODOO2A.DLL | its `DllMain` (MSVC CRT init) never ran | `win32_module_attach` calls a translated module's entry once at the game's `LoadLibraryA` |
| `GetLastActivePopup`, `IsProcessorFeaturePresent`, `dsound.dll` #1, `Ras*`, `lineInitialize` missing | Win32 calls of the game, EACSND and the network code | `win9x_crt.c`, `dsound.c`: no dial-up entries, no modem lines, `DirectSoundCreate` by ordinal |
| `SetProcessAffinityMask`, `GetPrivateProfileSectionA` (thrash.ini's `[ENV]`), `SetDllDirectoryA`, `WinExec` missing | calls of the Modern Patch | added; `WinExec` runs nothing |
| `voodoo2a.dll` of the Modern Patch loads `c:\nfs\glide3x.dll` by full path | the full path was not taken as the Glide layer | `LoadLibraryA` matches by file name |
| Second start quits silently | the single-instance check (CD build 0x555500) compares `GetLastError()` with 183 after `CreateMutexA`; our `CreateMutexA` left the 183 of an earlier `CreateDirectoryA` (existing `SaveData\DB`) | `CreateMutexA` sets the last error to 0 for a new mutex |

## 2. Menus and races

- Main-menu input comes as `WM_KEYDOWN` to the window procedure. The `WH_KEYBOARD` hook (CD build 0x548580) only filters system keys;
  DirectInput is used for the mouse and the joystick (device type 4 enumeration, 80-byte data format).
- Scripted menu paths run with `NFSPC_HEADLESS=1`: with a window the host mouse moves the menu's selection and the title movie starts later.
  In the Graphics page one key tap moves the selection by half a row (the arrow, then the label). On a setup screen Left moves along the bottom
  buttons and Up wraps from the list to them; Hot Pursuit needs four Lefts to reach RACE, a single race two.
- **A script that is timed in seconds loses taps.** The menus run at the pace of the game's start-up (intro movie, loading screens that present
  almost no frames), so a cold disk cache or a busy Mac delays them. `NFSPC_KEYS` takes `F<n>` steps, timed by presented frames: 3 of 3 parallel
  runs then reached the race. No `WM_KEYDOWN` is lost (`NFSPC_KEYS_LOG`). Players are not affected.
- Driven from the main menu to the race by script and checked by shots (Celtic Ruins): single race, Hot Pursuit (race with police), split screen
  (both halves with their own HUD, standings and map).
- Other tracks by script: not reached. The keyboard does not move the selection into the setup list reliably (with no window the menu pointer rests
  on a row and Enter acts there), and the mouse reaches the game as DirectInput deltas, which the test input does not drive. The race settings are in
  `config.dat` (0xFF0: race type, 0 single race, 3 Hot Pursuit; 0xFEC is the `GetTickCount` value at saving, not a checksum); the track field was
  not found (bytes 0xF90, 0xF98, 0xF9C, 0xFA0 changed: still Celtic Ruins).

## 3. Resolution and Screen Size (games/nfs4/render.c)

- The game's Screen Size list comes from VOODOO2A's mode table (40-byte entries: width, height, depth, flags, colour buffers, aux buffers). The game
  keeps a mode only if it is 4:3 (3·w = 4·h), 15/16-bit (32 only without the 3D flag), has enough buffers for the triple-buffer option and fits the
  frame memory (CD build 0x516b90). With the port's answers it builds 5 modes.
- The port's pictures are built on 640 x 480 game units (the wide picture, the HUD, the clip) and scaled by **Resolution Scale** (1x to 4x); the game
  keeps 640 x 480 coordinates. The Modern Patch enables the Screen Size row, and a larger mode gave a 4:3 race with pale bars. The hook on the race's
  mode choice (0x487840) gives the 640 x 480 mode of the same depth and puts the game's setting back to that entry, so the row and `config.dat` show
  640 x 480. The list is at 0x727524 (count, then 0x114-byte entries, first word the mode number); the pointer to VOODOO2A's `THRASH_about` is at
  0x9e801c (+0x3c mode count, +0x40 mode table).
- Evidence: with Screen Size 1600 x 1200, one `grSstWinOpen 640 x 480`, the race widened to 854 x 480 at 1x, and at race step 200 the game's Screen
  Size index is 0.
- Screen Size row of the CD build: drawn but skipped by keyboard navigation. Ruled out: `EnableForDemo` in `DATA\MENUS\GRAPHICS.MNU`, the row's
  priority, the mode list count. The graphics handler table (CD build 0x5b0b5c) has no handler for the row, so its disabled bit (widget byte +8,
  bit 0) is set somewhere in the generic menu code. Cause not found.

## 4. 16:9 and 16:10 in races (games/nfs4/render.c)

- Wide Screen is the game's own flag (0x7c3d5c, in the graphics block 0x7c3d1c that `config.dat` saves at offset 0x158; the menus edit a copy of the
  block at 0x728ab8). The game's defaults turn it on. With it on, the game makes the race view 640 x 320 (view height = width / 2), opens that
  letterbox over the race's first 128 steps, draws black bars, zooms the view size and widens the camera by 15 degrees (90, +15 when wide). These
  five routines (0x519890, 0x5197d0, 0x519bc0, 0x519c50, 0x539e10) run with the flag read as 0, so the race keeps its full 4:3 view.
- The 4:3 view is then made wide: the projection (0x453f10, stdcall x0, y0, w, h, fov h, fov v, flip) of a full-width view (x 0, width 640,
  height 480) gets its centre x (0x680f98) moved right by EXT, the clip rectangle (0x453e60) is EXT wider on each side, and the Glide layer moves
  the perspective vertices back by EXT while a view's 3D part is drawn (0x510e30). EXT = (854 - 640) / 2 for 16:9, (768 - 640) / 2 for 16:10. The
  focal length is unchanged: the same vertical view, more road to the sides. The framebuffer is 854 x 480 or 768 x 480 at 1x; menus and movies stay
  4:3 in the middle.
- **HUD in the wrong place.** Every NFS4 vertex, HUD included, is "perspective" (q != 1), so the shift hit the HUD; the HUD is drawn after the last
  projection, inside the 3D part, and its LAP and TIME panels and map are placed through the projection centre. Fix: during the HUD (0x4cf3c0) the
  centre is put back to its 4:3 value and the shift is off. Evidence: in 16:9 the map (route inside its frame), LAP, TIME, damage, standings and
  gauges sit where they sit in 4:3, inside the middle 4:3 area. Lesson: trace the order of 3D part, projections, HUD and map in one frame
  (`NFSPC_RENDER_TRACE`, `NFSPC_GLIDE_CALLERS`).
- The HUD is the only unshifted wrapper: neither it nor the 3D part reaches itself or the other through direct calls; the HUD reaches the clip
  rectangle, which does not touch the shift, and not the projection. The in-car dashboard and wheel are 3D and widen with the view. The game culls in
  640 x 480 units, and the added side bands show the scenery.
- **Split screen** projects each half as a full 640 x 480 view moved 120 up or down (`0 -120 640 x 480`, `0 120 640 x 480`) and clips it to its half
  (`0 0 640 240`, `0 240 640 480`). Every full-width view is widened, whatever its y; each half's HUD stays in the middle. Split screen is at
  0x7c4bec == 1; the game ignores Wide Screen there.
- **Menus cut at framebuffer x 640 in wide shapes.** The game calls `grClipWindow(0, 0, 640, 480)` only at start, while the framebuffer is still 640
  wide. Fix: the Glide layer keeps the game's clip window and maps it again when the framebuffer changes size.
- **Aspect Ratio row.** It reads and writes the game's flag, its menu copy and `config.dat`, so the game's Options > Graphics > Wide Screen and the
  row never disagree. Off is 4:3; On is the wide shape last picked in the row, kept in `wide_shape.ini` in the save folder (no file: 16:9).
  `NFSPC_WIDE=2` forces 16:10 for tests.

## 5. A repeatable race (games/nfs4/simtest.c)

- Race loop 0x51c6d0, race step 0x51bbe0 (64 a second, counter 0x853b5c), input sampler 0x4df090 (32 ticks a second, counter 0x81a9b8). Race-timed
  keys (`NFSPC_KEYS` / `NFSPC_PAD` `R<seconds>`) are timed by the sampler's ticks, so a script gives the same input at the same step at every picture
  size.
- `NFSPC_SIMLOG=1` logs every 100 steps (2: every step) the player's car (pointer list 0x661a88, cars 0xad4 bytes): its position (floats at +8, +0xc,
  +0x10), an FNV-1a hash of its first 0x900 bytes and one of all cars' positions. Runs differ only after that, in +0x908..+0x9bb (a random shake, a
  float, a handle), so those bytes are left out of the hash.
- **With the real clock two runs can part** (seen at step 773 on a busy Mac): the race clock is a timer thread. `NFSPC_TEST_LOCKSTEP=1` takes the
  game's 128 Hz timer routine (0x459e10) out of the timer's list (0x9e6ce0, 8 routines, run at 0x5486c0) during a race and sets the counts it keeps
  (0x6813ac 128 Hz, 0x6813b0 64 Hz, 0x6813b4 32 Hz, 0x6813bc) to fixed values; after each race picture (0x5113e0) the game's thread counts one 32 Hz
  tick and samples the controls, as the input thread (0x459dd0) does. The random seed (0x503ef0, `GetTickCount`) is fixed,
  so opponents, colours and sky are the same. After a scripted key the race stands 0.2 s, because the game takes keys from window messages in another
  thread and a key could count one tick late. It proves the simulation, not the pacing.
- A script with gas only meets the opponents at about step 1200; without the lockstep clock their places differ from run to run, so a script steers
  away from them.

## 6. Controls and written files

- Player 1's 19 controls are dwords at 0x7c4724 (CD build 0x7be374, player 2's at 0x7be3c0), the NFS III encoding: `04 <scan> 00 <char>` key,
  `02 <button> 00 j0` button of joystick j, `01 <b> <a> <axis | j << 4>` axis. Slots, from the keyboard defaults and the Controls menu texts: 0 steer
  right, 1 steer left, 2 gas, 3 brake, 4 handbrake, 5/6 shift up/down, 7 camera, 8 horn (siren), 9 look behind, 10 reset, 11 key S, 12 lights,
  13-18 keys , . N W J K (11 and 13-18 are not in the Controls menu).
- The routine at 0x4e0360 sets the defaults (with no `config.dat`; eax 0 player 1, 1 player 2): the keyboard, or with a joystick one of the game's
  presets, which for our pad steers, accelerates and brakes with the left stick and puts lights on Start (our Esc). The hook gives player 1 with a pad
  the layout of the other ports: RT gas, LT brake, A handbrake, RB/LB shift, Y camera, X look behind, left stick press horn, right stick press
  lights, Back reset. The game's Options > Controls changes it and `config.dat` keeps it.
- Evidence (virtual pad `NFSPC_PAD`, fresh save folder): the 13 slots read back (`NFSPC_WATCH`); RT drives the car, the stick changes the path, LT
  stops it, Y switches the cockpit view to the chase camera.
- In menus: A = Enter, B and Start = Esc, the d-pad = the arrow keys. The pause menu takes keys, so the pad's Start and d-pad work in it.
- **Written files.** Every file the game opens for writing is in `SaveData` of the install folder (`config.dat`, `carspecs\player1.spc` and
  `player2.spc`, the five `DB\*.CDB` files), which goes to the save folder. Nothing is written on the CD (`D:`) or in a game data folder, so NFS4
  needs no `game_cd_dirs` entry.

## 7. The game's graphics settings

The block is at 0x7c3d1c, at offset 0x118 of `config.dat` (the file is 0x18a4 bytes from 0x7c3c04).

- **New players got the lowest details.** The game picks them by processor class from features counted with `cpuid`, which it does not find here, so
  every Mac was class 0 of 0..4: flat sky, no clouds, View Distance Close. Seven values at block offsets +0x10, 18, 1c, 20, 24, 28, 30: class 0 has
  2 0 0 3 2 2 0, class 4 has 0 1 1 1 0 0 1. A hook on the defaults (0x4c2440) writes class 4's values; the class itself stays, the game reads it in
  two other places. The class tables are at 0x5b9be0 to 0x5b9c50, the feature count at 0x565d80. `raise_details()` does the same once to a `config.dat` that has all seven low values, and leaves `details_raised.txt` in the save
  folder. Evidence: a first start and an untouched low save of 0.1.2 are raised; the same save set low again and a mixed one are kept. One race
  with low and with high details, 1,491 steps: position, car, tick and all cars equal.
- **View Distance** is block +0x20 (0x7c3d3c; 0 Full, 1 Far, 2 Medium, 3 Close; text ids 750..747). The Modern Patch's defaults (0x4c1ce3) and the
  top class (table 0x5b9be0: 3, 3, 2, 1, 1) both mean Far. Full at race step 1200: 4,965 triangles against 3,805 at
  Far (+30 %), 2.6 % of pixels changed, car positions the same. The speed cost of Full is not measured; the port's default is Far.
- **Advanced Graphics rows**, one `config.dat` word changed per run, race frozen at step 1000:

| Row (config.dat) | What it does | Port change |
|---|---|---|
| Fog (0x12c) | off removes the game's fog (no `grFogMode 2` calls; 2,982 with it on): the distance is clear instead of hazy | none |
| Z Buffer (0x144) | off changes nothing visible; the game sets the same depth modes (`grDepthBufferFunction` counts equal) | none |
| Triple Buffer (0x150) | on, the game quit at start ("AMF=5 screen.c(563)"): the mode search (0x51a530) wants 2 + 1 colour buffers and VOODOO2A's modes have 2. The game's own default is off | a hook keeps the word at 0 before the search (log line "Triple Buffer on: kept off"); the race then runs and looks like the default |
| Headlights (Projected or Vertex) | no difference by day; a night race was not reached by script | none; not verified at night |
| Perspective | greyed in the game's menu: the software renderer only | none |

## 8. The supported build: VEG's Modern Patch

- The supported copy is an installed game with VEG's NFS4 Modern Patch: `nfs4.exe` SHA-1 `42de6dfda4a5f86d7b83474bb4f64af8fa5e1b98`, relinked
  2016 from the 4.50 code base, `nfs4.ini` (language, `ThrashDriver`, `NoMovies`), renderers in `drivers\<name>\` (`glide3x` and `nglide` hold the
  same `voodoo2a.dll`; the folder's `glide3x.dll` and dgVoodoo are not used). The data are the retail ones (`data\`, lower case).
- Its code is 0x5c00 bytes longer than the CD build's, so every address differs. Functions were found by matching each CD-build function's bytes
  (relocated and branch operands masked; 5,015 of 6,027 functions matched once), data by the relocations at the same places in the matched hooked
  functions. The hooked functions are the same code in both (the race loop differs in one assert line number).
- The CD build's switch parser (0x4f4b70) returns an uninitialised local when there are no switches; the Modern Patch rewrote the start-up and has no
  such parser.
- The same places in both builds. Comments in `games/nfs4/` may quote the CD build's address:

| What | CD build | `nfs4.exe` |
|---|---|---|
| Race loop, race step, step counter | 0x518660, 0x517b70, 0x84e11c | 0x51c6d0, 0x51bbe0, 0x853b5c |
| Input sampler, its tick | 0x4dd090, 0x814608 | 0x4df090, 0x81a9b8 |
| Race picture, pace clock | 0x50e2c0, 0x5b84ac | 0x5113e0, 0x5bf268 |
| Projection, clip rectangle | 0x453740, 0x453690 | 0x453f10, 0x453e60 |
| 3D part, HUD | 0x50dd10, 0x4cd3e0 | 0x510e30, 0x4cf3c0 |
| Letterbox: view rectangles, opening, bars, zoom, field of view | 0x516090, 0x515fd0, 0x5163c0, 0x516450, 0x534e60 | 0x519890, 0x5197d0, 0x519bc0, 0x519c50, 0x539e10 |
| Graphics block, Wide Screen flag, menu copy | 0x7bd96c, 0x7bd9ac, 0x722708 | 0x7c3d1c, 0x7c3d5c, 0x728ab8 |
| Screen Size setting, mode list | 0x7bd970, 0x721174 | 0x7c3d20, 0x727524 |
| Race video mode, mode search | 0x485d60, 0x516d30 | 0x487840, 0x51a530 |
| Default controls, player 1's controls | 0x4de360, 0x7be374 | 0x4e0360, 0x7c4724 |
| Cars, projection centre x, split screen | 0x65ba88, 0x67af98, 0x7be83c | 0x661a88, 0x680f98, 0x7c4bec |

- `game.json` names the build (`exe`, `exe_sha1`, `modules` as paths inside the game folder). Other executables are refused; each needs its own
  address table.
- The app's icon is made from the game's `NFSHS.ICO`; the copy seen has none, so its app gets no icon.

## 9. Race frame rate, speed and sound

**Picture rate.** The race runs 64 steps a second in pairs: two steps at each tick of a 32 Hz clock (0x5bf268; CD build 0x5b84ac; steps run in
0x853b34). The race loop then draws the race picture (0x5113e0) and draws the same state again until the next tick. So the cars and the camera move
32 times a second, however many pictures are drawn. A view's camera is set at the start of its 3D part (0x4cd4a0) in the view at 0x828fe8
(position +8, matrix +0x14). Measured: 64 pictures a second in a scripted race, at 1x, 3x and 4x, 3,300-4,200 triangles and about 300 draws a
frame; 61 to 116 (75 readings, median 94) in a race driven at 4x (`NFSPC_FPS_LOG`, `NFSPC_GLIDE_STATS`, in a window).

**Speed with many transparent surfaces.** At 4x full screen one race fell to about 30 pictures a second twice: the graphics chip took 25 to 50 ms a
picture, with 6 to 14 screens of blended surfaces against 3 elsewhere. Cause: the fragment function read the drawing settings for every pixel. Fix:
it is compiled before the menu for each setting in `games/nfs4/glide_settings.h`; a setting that is not in the list is drawn with the general
function and named in the log. The same race, before and after:

| | Before | After |
|---|---|---|
| First fall, median (lowest) | 29.9 (15.8) | 58.3 (33.8) |
| Second fall, median (lowest) | 29.8 (21.4) | 54.8 (43.4) |
| Rest of the race, median | 55.9 | 91.0 |

Twelve pictures at fixed race moments and 65,765 steps are equal in both. The speed still falls below 60 in such places at 4x.

**Straight edges in smoke and dust.** Smoke and dust behind the car end in straight horizontal edges near the ground. 0.1.2 draws them the same: at
steps 600, 900 and 1200, 3x 16:9, both drawing on the CPU, 0 of 3,686,400 pixels differ. The game's own look.

**Clipping around the race start** (562 to 2,567 clipped samples a second in one run, 64 to 2,844 in another, for about 8 s): the game has one
DirectSound buffer, EACSND's own software mix, and the samples are already full scale in the data written into it. The port's mixer adds none. Not
changed; not compared on Windows; a lower in-game volume may help (not measured).

## 10. Settings menu and picture rows

The rows and their proof: [settings-audit-nfs4.md](settings-audit-nfs4.md). What every game gets (controls remap, a controller that goes away,
vibration, extra Glide rows, effects): [remaster-runtime.md](remaster-runtime.md).

- **Skip Logo Movies** leaves out `EATUMBLE.MAD` and `NFSTITLE.MAD` from the next start: main menu at about 7 s. Not verified through a race.
- Vibration is felt with a PS4 controller over Bluetooth.
- **Car window tint missing with Cut-out Edges on Smooth.** The smooth outline was cut at half of full alpha, which removed half transparent texels.
  The outline is now measured between the alpha of a hole and of a full texel of the same texture, so a half transparent one keeps it
  (`engine/pc/glide`). No before and after picture of the windows is recorded here.
- Not verified: the effect rows on a night track.

## 11. Version 0.2.0

The translator, the Windows layer, Glide, the Mac host and the settings menu come from the kit (`kit.lock`); Glide is drawn by Metal. The translation
has 6,065 functions of `nfs4.exe`, 221 of `eacsnd.dll` and 449 of `voodoo2a.dll`.

**The simulation equals 0.1.2.** One scripted race with gas and turns, 4,001 steps, lockstep; the positions of all 8 cars and the player's place in
every step against 0.1.2 with its Frame Rate at Original:

| Run | Equal steps |
|---|---|
| 0.1.2 again | 4,001 of 4,001 |
| this version | 4,001 of 4,001 |
| this version, 16:9 | 4,001 of 4,001 |
| 0.1.2, 16:9 | 4,001 of 4,001 |

The hash of the player's whole record is equal too. These runs were made before the 0.2 s wait after a scripted key was added (one second run parted
at step 1,289, just after a key) and are not repeated against 0.1.2 with it.

**The race picture**, the game standing at one race step (`NFSPC_TEST_FREEZE`):

- CPU drawing against 0.1.2's CPU drawing: 0 of 307,200 pixels differ at steps 300 and 1,000 (4:3, 1x), 0 of 3,686,400 at step 1,000 (16:9, 3x). Step
  2,000 is not compared.
- Metal against this version's CPU drawing (465 pipelines, none missing from the ones made ahead). Most differences are at the edges of the HUD's
  texts. The Metal picture is not compared with the 0.1.2 GPU picture.

| Step | Pixels that differ | Largest |
|---|---|---|
| 300, 4:3 1x | 116 (0.04 %) | not noted |
| 1,000, 4:3 1x | 2,871 (0.93 %) | 77 |
| 2,000, 4:3 1x | 3,395 (1.1 %) | 88 |
| 1,000, 16:9 3x | 14,836 (0.40 %) | 236 |

**Players' settings and saves**

- `settings.ini` with 28 changed values of 0.1.2: all kept, a second start changes nothing. `controls.ini` (pad swap, key swap, sticks) is kept.
- A saved `race_fps` of 60 or 120 is ignored: with such a file and a volume of 40, the other values are kept and the race is
  the same as without the file (4,000 steps and 8 pictures, for each of the two).
- A first start without `config.dat`: the 7 files both versions write are the same.
- A save with 16:10: both race at 768 x 480, 591 of 591 steps equal.
- A near-default save of 0.1.2 opened and left by both: 6 of 7 files the same, `config.dat` differs in one word (0xfec), as it does between runs of
  0.1.2. A race from it: 591 of 591 steps equal.
- Untouched low graphics details are raised once (section 7).

**In a window** (3x, 16:9): a new player with the pad (name, menu, race; gas, steering, brake, camera), and a keyboard race of about 60 race seconds
with four pauses and four resumes; the race clock went on correctly after each.

**Sound** (two runs each of 0.1.2 and this version, about 80 s, recorded before the Mac's mixer): 2 s of the menu music 9 s after the first sound are
equal in all 88,200 samples in every run. Before that, two runs of 0.1.2 part from each other too. In the race the loudness is in the same range; the
opponents differ from run to run, so it is not compared by samples.

**Menus**: Game Setup, the main menu, Player Car, Location, Opponent Car, Driving Assists, Options and Audio open and are drawn whole, on the CPU and
on Metal. They are not compared with 0.1.2 pixel by pixel: the moving pictures in them are random.

## Open and not verified

- Builds other than VEG's Modern Patch `nfs4.exe`, e.g. the official 4.50 patch executable: not seen, refused by SHA-1.
- The other pages of Options, the effect of most settings rows on the picture, a save with another track, a race driven along the road to its end.
- Speed: measured in one race only.
- Headlights at night; effect rows at night; Skip Logo Movies through a race.
- Network play, force feedback on a wheel, the software and Direct3D renderers, career, Knockout and Tournament, tracks other than Celtic Ruins and
  Hometown, cameras other than cockpit and chase.
- The cause of the disabled Screen Size row on the CD build.
- Race sound clipping is not compared on Windows.

## Environment variables (tests)

`NFSPC_SCALE=1..4`, `NFSPC_WIDE=0|1|2` (forces the game's Wide Screen flag; 2: on at 16:10), `NFSPC_KEYS` / `NFSPC_PAD` with `R<seconds>`,
`NFSPC_KEYS` steps `F<frame>:<vk>:<down>`, `NFSPC_KEYS_LOG=1`, `NFSPC_SHOT_AT` (also `F<n>`), `NFSPC_SHOT_RANGE=<from>-<to>` (a shot of every
presented picture in that range), `NFSPC_SIMLOG=1|2`, `NFSPC_SIMDUMP=<steps>`, `NFSPC_SIMDUMP_RANGE=lo-hi`, `NFSPC_TEST_FREEZE=<step>`,
`NFSPC_TEST_LOCKSTEP=1` (section 5), `NFSPC_RENDER_TRACE=1` (projections, clip rectangles, 3D part, HUD), `NFSPC_THRASH_CAPS=1` (the renderer's
capability report), `NFSPC_GLIDE_CPU=1` (draw on the CPU), `NFSPC_GLIDE_STATS=1`, `NFSPC_GLIDE_CALLERS=<frame>` with `NFSPC_GLIDE_CODE=lo-hi`,
`NFSPC_WATCH=addr,...[@ms]`. The others: [development.md](development.md#diagnostics).
