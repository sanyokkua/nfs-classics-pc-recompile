# The Need for Speed SE (PC): port log

The Windows build of NFS SE (`NFS_WIN.EXE`) as a native Mac app by static recompilation. This page describes version 0.2.1: each problem, its cause, the fix in the code and the evidence. Status: playable, partly tested. Facts in short: [game notes](games/nfs1.md); the research before the port: [RESEARCH-nfs1.md](RESEARCH-nfs1.md). Unverified items say so. Measurements are from an Apple M1 Pro with macOS 27.

## Parts and pins

| What | Where |
|---|---|
| Lifter (PE and LE loaders, function scan, x86 to C) | `tools/recomp/`, the porting kit's shared code |
| x86 runtime, Win32 layer, Mac host, Metal, settings menu, installer | `engine/pc/`, `overlay/`, `installer/`, `mac/`, the kit's shared code (`kit.lock` names the kit commit and every file) |
| This game's code | `games/nfs1/`: set-up and input (`nfs1.c`), race picture (`render.c`), GPU rows (`gpu.c`), textured quads (`quads.c`), spans (`spans.c`), view distance (`distance.c`), 60 and 120 fps (`fps60.c`), hooks and patches (`hooks.txt`) |
| Decoder | Capstone 5.0.9 (BSD-3-Clause) |
| Developer test of the x87 lifting | `engine/pc/tests/x87_difftest.py` with Unicorn (GPL-2.0; test only, not shipped) |

Fixes go into the recompiler, the runtime or `games/nfs1`, never into generated code.

## The Windows program in the lifter and runtime

`NFS_WIN.EXE` (Windows 95, DirectDraw 1, Watcom 10.x, base 0x400000) is lifted whole: 2,266 functions, no unhandled instruction on the paths played.

| Symptom | Cause | Fix |
|---|---|---|
| sprintf called a heap address | `call [esp+n]` pushed the return address before reading the target | the lifter reads the operand first |
| hang after DirectDrawCreate | WaitForMultipleObjectsEx on handle 0 waited for ever; Windows fails at once (WAIT_FAILED, error 6) | invalid handles fail |
| null vtable call after CreatePalette | CreatePalette popped 4 arguments, it has 5 | 5 |
| endless list search in game code | `.bss` has raw offset 0 and a raw size: the loader copied the file header into it | sections without file data stay zero |
| exit after `paths.dat` not found | the retail flag (0x4c5ccc = 1) requires the installer's path table | the port writes it (below) |
| black screen during logos | fades only call IDirectDrawPalette::SetEntries | present when the primary's palette changes |
| primary surface not recognised | the game fills ddsCaps but leaves DDSD_CAPS out of dwFlags | ddsCaps is read always |
| scripted keys ignored | the game reads the scan code, and it was 0 | scripted keys carry the PC scan code |
| RACE does nothing | menu actions test the mouse position; keyboard navigation moves the cursor with SetCursorPos and relies on the WM_MOUSEMOVE that Windows sends | SetCursorPos posts WM_MOUSEMOVE; the host mouse works too |
| missing function at race start | Watcom jump tables `jmp cs:[ebx+table]` (pre-scaled index) and tables that start at index 2 (zero slots) | the scanner recognises both from the relocation table |
| loader and streaming threads never ended (17 TerminateThread calls a session) | TerminateThread did nothing | the thread is marked and leaves at its next poll, wait or sleep; a suspended one leaves without running, a waiting one is woken |
| mixer state changed under the game | on a single-CPU Win9x machine the `waveOut` WOM_DONE and `timeSetEvent` callbacks ran at interrupt time, and the mixer (channel set-up 0x497d5b, mixing 0x497cb2) has no lock | callbacks run to completion (`x86_atomic_depth`) |

### Set-up files the original installer wrote

`game_setup` (`nfs1.c`) writes them at the first start, only when they are missing. Without them the retail build exits, runs silent or ignores the pad.

| File | Content |
|---|---|
| `gamedata\config\paths.dat` | 19 path strings of 80 bytes, the order of the game's own defaults (code at 0x42a1f0). The movie path is on `D:`: the game checks GetDriveTypeA and that `title.tgv` is there; the runtime maps every drive letter to the game folder and reports `D:` as a CD |
| `nfs.cfg` | four words read at 0x432144: `YESSOUND VIDEO ENGLISH NOREMOTE` |
| `gamedata\config\joystick.cfg` | the joystick calibration (below) |

`simdata` is read-only, as on the CD (`game_cd_dirs`): the race start's `By_R&T` trap must fail as on the disc. Writing there changes how the car drives.

## Sound

The front end plays through `waveOut` (5 headers of 4 KB, refilled on WOM_DONE), not DirectSound. Movies (`.tgv`) are paced by the audio.

**The click in the menus is loud in the original data.** The confirm sound is sample 2 of `SIMDATA/SOUNDBNK/FRONT_MW.BNK` (EACS header: 16 kHz, 16-bit, mono, 0x800 samples at file offset 0xb20): a broadband clack with full-scale transients. The game mixes it at full volume (bank volume 0x7f) over music at about -30 dBFS RMS, so it peaks near 31000. The game plays its own data unchanged, and the ADPCM music decoder (0x4a55e4) decodes a dumped stream as a Python reference does. Not verified: how loud it was on a 1996 sound card. The game's Sound FX volume lowers it.

## Input

### Controller

The game reads joystick 0 through `winmm` (wrappers 0x48d040, 0x48d0b0, 0x48d1d0), once a picture (`joyGetPosEx`, before the picture's steps).

- **Cause of a dead pad:** the game uses a joystick only with a calibration in `gamedata\config\joystick.cfg` (92 bytes, copied to 0x4fce88; missing or of another size means the calibration screen at boot), and only for the devices chosen in `config.dat`.
- **Fix:** the port writes the calibration the game's own screen (0x43bc00) stores for an axis of 0..65535 centred at 32768 (16.16 scales `n/(range+1)`). Once per player folder (marker `.pad-defaults`) it selects analog steering (`config.dat` 0x5f36 = 1), analog gas and brake (0x5f38 = 1) and shifting with buttons (0x5f3a = 3). The player can change this in the game's Options. Without a pad at boot the game falls back to the keyboard.
- **Mapping** (`nfs1_pad`): left stick X/Y; RT gas (Z, 65535 at rest); LT brake (R); RB, LB, Y, X = joystick buttons 1 to 4 (shift up, shift down, view, the fourth). A = Enter, B and Start = Esc, d-pad = arrow keys: the game's joystick menu path moves left and right but not up and down in Control Central.
- **Rest position:** the game calibrates again when X or Y is more than 75 off centre at boot. The host's stick dead zone (12 % by default) gives exactly 32768 at rest, and the pad is opened before the game thread starts, because the game looks for joysticks once.
- A PS4 controller over Bluetooth works.
- A pad that is pulled out reads as a pad at rest and works again when it is back. The game drives force feedback only through `iforce.dll`, which reports no device: Vibration does nothing.

### A menu opens the screen behind the next one

- **Cause:** a menu acts on the key down, and the next screen reads which keys are held when it opens. On 1996 PCs it took longer to load than a press lasts; here it opens within milliseconds, so an ordinary press (about 100 ms) was still held and acted again (it opened Car Showcase from the name box).
- **Fix** (`nfs1_key`): Enter and Esc (pad A, B and Start too) reach the game as taps of 30 ms, or shorter when the key is released sooner; repeats are ignored. Other keys keep their real length. `NFSPC_NO_TAP=1` turns it off.

### Lost presses of Esc

- **Cause:** a race reads the key once a picture, so a slow picture missed the whole tap.
- **Fix:** the tap stays down until a race (0x4557f4) or a menu (0x464bd0) has read it, at most 1.5 s. `NFSPC_KEYS_LOG=1` names the taps nobody read.
- **Evidence:** on a heavily loaded Mac (about 5 pictures a second) the pause menu came after 1, 2, 3, 3 and 1 presses; in a second run 8 of 8 pauses opened and closed.
- **The game's own rule:** it ignores Esc for 180 ticks after a pause, about 3 s (`[0x513e54]` + 0xb4). The port leaves it.
- About 1 s of black after a pause is the game loading the race again, not a fault.
- Open: some presses were read and still did not pause. The 3 s rule at so few pictures is the likely reason, not proven.

## Installer

The DMG holds the installer app and a kit, no game code or data. `installer/installer.json` lists the game, `games/nfs1/game.json` describes it, `installer/install_steps.sh` does the work.

| Step | What |
|---|---|
| Check | the program is known by the SHA-1 of `NFS_WIN.EXE`: `1f35bdd742c12a9ce725e98f6a82217f76ed017e` (1,069,056 bytes). Folders with only `NFS_DOS.EXE` or `NFS.EXE` are refused with a message |
| Copy | `mac/import_disc.py` copies a disc image (ISO 9660 data track; `.iso`, or `.cue`/`.bin`) or a game folder to `~/Library/Application Support/The Need for Speed SE (PC)/game/` and checks the copy. The program is never changed |
| Translate | `mac/build_game.sh translate`: Apple's `/usr/bin/python3` runs the lifter with the kit's Capstone |
| Compile | `mac/build_game.sh compile`: Apple's clang, generated files at `-O1`, `engine/pc/win32/main.c` and `games/nfs1/*.c` at `-O2`, one job per performance core, linked with the kit's `libpc_runtime.a`, SDL3, Cocoa, Metal and QuartzCore |
| App | `mac/assemble_app.sh`: ad-hoc signed, bundle id `io.github.sanyokkua.nfs-classics-pc.nfs1`, macOS 15.0 or newer; the icon comes from the player's `NFSICONN.ICO` |

A Finder start has no environment: the game folder is then `game/` in the player folder (`NFSPC_GAME_DIR` wins when set).

Verified: from a test DMG in an empty home folder, without a window: install, change the car, leave through Exit, start, Rebuild, start and Remove all end without an error; the saved car is shown again after the restart and after Rebuild; the save files stay the same, also after Remove.

Not verified: macOS older than 27 (15 is by the load commands only), a Mac with only the Command Line Tools and no Xcode or Homebrew, the Gatekeeper path of a downloaded DMG, the installer's file dialogs.

## Race step clock

The simulation runs fixed steps: one every 3 ticks of the game's 100 Hz multimedia timer (33.3 a second). The step counter is the dword at 0x4c5590. The main loop (0x455e8a) runs the steps that are due, then draws one race picture (0x44cc74). One step is 0x45597c.

- **Problem:** races ran 11 % slow (29.7 instead of 33.3 steps a second).
- **Cause:** the game sets a one-shot `timeSetEvent` again inside its callback. The new delay counted from the late callback, not from its due time.
- **Fix** (`engine/pc/win32/winmm.c`): a timer set inside a callback counts from that callback's due time. The measured period over a race is about 30.03 ms.

## Race picture

`games/nfs1/render.c` draws the race's 3D at 1 to 4 times 640 x 480 into a bitmap of its own while the main camera is selected: the camera record (table 0x4b7080) is a scaled copy, and the projection is set from it. The sky pass (0x43af80) and the world (0x44b510) draw there. The game's 2D (dashboard, mirror, texts, map) stays at 640 x 480 and is laid over the 3D when the picture is shown. 16:10 and 16:9 keep the 4:3 focal length and show more at the sides (layout widths 768 and 854). The arrow over an opponent is drawn at 1x. The polygon fillers with edge tables for 600 or 768 rows draw a taller picture in bands. The game's 320 x 200 mode, menus and movies stay 1x. Only values used for drawing change, and they are restored after the world.

The game has no higher resolution of its own (its options are 640 x 480 or 320 x 200, window size F1, image quality F2, view distance F3, car detail, horizon F4), so **Race Resolution** is a row of the settings menu; it applies only at 640 x 480.

Two inner loops and the row copy are native C that writes the game's bytes: 0x4a070c (affine textured span), 0x4a02d8 (with a transparent colour) and 0x48cc49 (row copy through a column table), in `spans.c`; byte-identical to the game's code over 200,000 calls of each (`NFSPC_SPAN_CHECK`).

### Sky dropped in the big picture

With the horizon on, the sky (0x43af80, 0x43b298) is drawn as quads.

| Cause | Fix |
|---|---|
| A quad is dropped whole when a corner's screen x is beyond +-0x500 (twice the 640 width) | `hooks.txt` raises the 14 literals to +-0x2000; the fillers clip in x |
| A quad wholly right of the screen's right edge `[0x512024]` (640, set at 0x44c9a2) is dropped | `render.c` sets the edge to the big width while 0x43af80 runs |
| The textured triangle fillers (0x484ee8, 0x4859f8, 0x4a9b08) keep a table of texel offsets for a triangle's widest row at 0x52d3a8 (1556 dwords, shared with the 2D row copies) and drop a triangle of 1536 px or more (`cmp esi, 0x6000000`). At 4x the outer sky quads are about 1650 wide | the table moves to 0x18050000 (16384 dwords, 20 references) and the 3 limits are 12288 px |
| The horizon tables (column table 0x4fbcf0, row table 0x4fbb10, built at 0x43a028, read at 0x43a18c) are sized for 640 x 480 | moved to 0x18000010 and 0x18010000, with room for 4096 columns and 2048 rows |

Lesson: limits made for 640 x 480 drop whole polygons without a word. Fill the bitmap with a marker colour and look for what is left.

### Sky strip at the left edge in widescreen

- **Cause:** the sky (0x43b298) is a ring of 16 panels of 22.5 degrees (points stored twice, 32 entries), drawn from the panel 3 1/8 left of the camera's heading, 7 of them (the sky object's +0x20). That covers 4:3 only; at 16:10 and 16:9 a strip at the left was never drawn (old pixels, and a sliver under the leftmost panel when the camera rolls).
- **Fix:** `hooks.txt` starts the window one panel further left (0x43b2b3, 0x320000 to 0x420000) and `f_0043b298` draws one panel more.
- **Evidence:** marker test, 2x 16:9 chase view: 33,000 to 64,000 undrawn pixels before, none after; the 2x 4:3 picture is the same as without the fix.

### Scenery at the right vanished early at 2x to 4x

- **Cause:** 0x44a450 drops a scenery quad when any corner's screen x is outside -0x800..0x800 (1x units from the left edge). In the big picture x is k times larger.
- **Fix** (`f_0044a450`): while the big picture is drawn the limits are -0x800 x k .. (0x800 + width - 640) x k.
- **Evidence:** 4x 16:9, Rusty Springs, chase view: the buildings right of the arch are drawn that were missing.

### Widescreen HUD

`hud_column` chooses, for each output column and row, the 1x column the 2D comes from. Every piece keeps its shape.

- **HUD bar** (rows 0-31): times (x < 254) at the left edge, lap and position (x >= 404) at the right, speed and gear in the middle; column 403 fills the gaps.
- **Chase and bumper view:** the rev counter (x < 170, rows from 284) at the left edge, the map (x >= 512, rows from 300) at the right. The race picture shows where they were; the band below the 3D goes on with its own texture.
- **Cockpit:** the outer 48 columns of pillars and dash stretch to the screen's edges; where a stretched column shows a window, the 3D shows at its own place. In the map's rows (from 300) everything left of x 634 stays where it is and only columns 634-639 stretch to the right edge. Cause: some steering wheels reach under the translucent map (x 518-633, rows 304-445; the Diablo's rim to x 520, the Viper's to 510), so no column left of the map may move. Cost: the map is not at the right edge in the cockpit, and the strip right of it looks streaked.
- **Start lights:** they replace the HUD bar (5 boxes 120 wide, 10 apart, rows 1-28, rim 6). When the 1x picture shows them, they become 5 equal boxes over the whole width: rims unstretched, insides stretched.
- The pause menu is its own screen, so none of this touches it.

**Evidence:** shots at 1x to 4x, 16:9 and 16:10, cockpit, bumper and chase view; the cockpit wheel is round in all 8 cars at 1x; the start lights are 5 equal boxes; at 4:3 the layout code returns every column unchanged. Not checked: the replay after a race.

## View distance

The game draws the track `[0x504220]` slices ahead (a slice is 4 track nodes): 28 at most (set at race start from the detail option; F3 cycles 28 / 14 / 9). The row **View Distance** Long raises the most to 44 (idea from the DOS patch sebauer/nfsse-enhanced; no code taken). `hooks.txt` moves what grows with it:

| Data | From | To |
|---|---|---|
| four track vertex arrays (515 vertices each, no bound check) | 0x50503c, 0x506860, 0x508084, 0x510764 | 0x18080000-0x18098000, 2048 vertices |
| scenery arrays; scenery limit 180 (0x44a808; past it all scenery of the picture is dropped) | 0x4fd134, 0x4ffb64, 0x502594, 0x50bae4 | 0x180a0000-0x180d0000; limit 440 |
| road-detail table (32 dwords a road class, distances 0-27 filled) | 0x4bba64 | 0x18060000, 64 a class |
| texture level by distance (32 bytes) | 0x4c2f20 | 0x18070000 |
| slice streaming window (0x43e5c4: slices unpacked ahead of the camera into a ring of 64) | 30 | 46 |

`distance.c` fills the two tables once (distances past 27 take 27's value), and with Original `f_0043f540` keeps 28. The setting applies at the next race or F3. Without the wider streaming window the slices past 30 were stale (a far guardrail became giant strips across the sky).

Not raised: the detailed road (4 slices; its code assumes 11-vertex far slices), the car detail switch, the 35 nodes within which cars are drawn, the memory pool.

**Evidence:** 4x 16:9, same steps: Long adds far road and scenery (up to 6,558 px) and changes nothing else; no glitches in 27 steps; the car record is the same in both.

### Stop at the finish of an open road

Reported 2026-12-30 with 0.2.0, fixed in 0.2.1: City, head to head; the picture froze at 0.0 miles while the settings menu still worked.

- **Cause:** the wider streaming window (30 to 46), which is on with both choices of the row. An open road's file has `count` slices (word at `[0x5041fc]` + 6), and the game puts the finish at node `count * 4 - 181`, 45 slices before the end. From one slice behind the finish the loader asks for slice `count`. `0x43e244` checks each slice's tag `TRKD`; when it is missing it waits for a key (`0x477008`) and tries again, for ever. A stack sample of the stopped game shows this loop. With the original's 30 there was room. Circuits wrap around and are not affected.
- **Fix** (`distance.c`): `f_0043e244` does nothing for a slice past the end, as the game does before the road's start, and `f_0043f540` lowers the drawn distance to the slices that are left. The distance comes back when the view does (a replay).
- **Test:** `NFSPC_NFS1_NEAR_FINISH=250` moves the player's car over the real finish line at 50 m/s.
- **Evidence:** before: stopped in 4 of 4 runs with the player put on the opponent near the finish, and in 4 of 4 with the test switch. After: City, Coastal and Alpine, all 3 segments each with Long, City also with Original: results, next segment, end of the race. Also 30 nodes further behind the line, the replay twice around, a window at 4x 16:10, and 120 fps. The simulation equals the build before the fix for 1,200 steps (City; Transtropolis with Long).
- **Trap:** a hook that returns without the original must take the return address off the stack (`c->r[ESP] += 4`). Without it the race ended, but the next segment stopped with "findmemblock - BLOCK NOT FOUND".

## Analog steering has 64 steps (not changed)

The stick's X is scaled to -35..35 (16.16 scales at 0x4fce94 and 0x4fce98), less a dead zone of 3, clamped to -32..31 (0x43d645-0x43d6a3), stored at 0x4fce54 and packed into the 16-bit input word of the step (0x439206-0x439426: bits 0-5 steering, 6-11 throttle, 12 and up buttons), which the simulation, replays and network play read. Finer steering needs a wider input word and a new reading in the simulation: a change of the physics path, left alone.

## Race 3D on the GPU

The game has no 3D card path: the 3D is 8-bit palette indices filled by the program in painter's order (no depth buffer) into the current bitmap (descriptor 0x4c78b4). The port records every row the game would write and draws the rows on the GPU at the race resolution, in the same order.

| Writer | Recorded as |
|---|---|
| textured quads 0x487180 (opaque), 0x486950 (255 transparent), 0x4aa600 (255 transparent, 254 = `shade[destination]`, the 256-byte table at 0x4c6604) | affine texel rows (`quads.c`, a native copy of the fillers); each texture is copied once a picture |
| spans 0x4a070c and 0x4a02d8, row copies 0x48cc49 and 0x48c89a (sprites, horizon panorama) | literal bytes |
| rectangle fill 0x4829b0 (the sky's bands) | one colour a row |
| darkening rows 0x49f13c (shadows) | `shade[destination]` over the run |
| shape blit 0x496510 (trees, signs) | drawn twice, on 0 and on 255; the bytes that are equal both times are recorded |

The fillers of one colour (0x48274c, 0x48434e, 0x484389) are hooked for the bands of a tall picture; they had no calls in the measured scene.

- **2D over 3D:** the back buffer's 3D area gets one colour (the least used index of the last picture) before the game draws the 2D; what differs from it is laid over the 3D.
- **A quad's edge:** the game reads a texel or so outside a texture and draws what is there, while the GPU clamps. Such a row gets its own copy of the bytes it reads.
- **GPU or CPU:** the row **Race Drawing**. The CPU path is used without a window, with `NFSPC_NFS1_CPU=1`, and always at 1x 4:3.
- The shared part is `engine/pc/host/rows.mm`; the kit's host test compares it with a CPU drawing of the same rows.
- **Tests:** `NFSPC_ROWS_CHECK=1` reports any byte written into the big picture outside the recorded rows; `=2` draws every picture both ways; `NFSPC_NFS1_SHOT=step,step:prefix` writes shots at those steps; `NFSPC_ROWS_STATS=1`; `NFSPC_QUAD_CHECK=1` compares the native quads with the game's.

**Lesson:** all world-pass writers must go to the GPU in submission order: sprites are drawn between polygons, so a CPU background with GPU polygons on top is wrong.

## 60 and 120 fps

The row **Frame Rate**: Original (33 fps), 60 fps (experimental), 120 fps (experimental); `fps60.c`. The simulation keeps its 33.3 steps a second.

- **A step's pictures:** the game's own picture of the step is drawn but not shown, so that everything the drawing leaves behind is as without this. Then k + 1 pictures follow over the step (k = 1 for 60 fps, 3 for 120), picture i with the poses at t = i / (k + 1) between the previous step and this one. The last one is the step itself. The delay is one step (30 ms).
- **What moves:** transforms only. The view object (`[0x511fe0]`: position +0x10 and its copy +0x1c, matrix +0x94, mirror matrix +0xb8, heading +0x78) and every car (table 0x509e1c, count `[0x509e14]`: position +0/+4/+8, matrix +0x24..+0x44, vector +0x78/+0x7c, heading +0x10). Positions are linear, matrices are interpolated and made orthonormal again, 16-bit headings go the short way. Track slices, wheels, HUD, sky and map stay at this step.
- **Memory:** before a picture the view object and car records get the values they had before the step's own drawing (the drawing writes fields such as the drawn position copy at +0x359 and skips a car it marked drawn), and afterwards the values from before the picture. Timer and sound callbacks and the game's other threads wait. The sound streams' service (0x4640d0) is skipped in pictures.
- **Cuts:** no interpolation when the view changed (mode, camera, target, car count) or the camera moved more than 6 units or turned more than 30 degrees in one step. A car that moved more than 6 units or turned more than 45 degrees keeps this step's pose.
- **Check:** a picture must draw the same cars as the step's own drawing (0x45a724 a car's body, 0x45a768 the own car in the cockpit) and about half of its polygons at least; else this step's pose is drawn and shown.
- **Pacing:** the pictures must fit in the step after the game's own drawing (measured costs, 2 ms margin). When they do not, 120 drops to 60 and 60 to the step's own picture at once; it goes up again after about a second (33 steps) of fitting. Only whole levels.

**Lesson:** interpolate whole poses. Blending single memory words that move smoothly moved the camera's position without its rotation or the car's, and the car jumped or vanished for a picture.

**Lesson:** no value that the simulation or the game's drawing reads may be made up: a car's speed (+0x68) read wrongly gives a negative digit in the speedometer (0x41ee8c), and the game's fatal error routine (from 0x4970a4) waits for the timer that is held during a picture.

**Evidence:**

- Three forced races (60 fps at 1x 16:10 and 16:9, 120 fps at 2x 16:10): 598 comparable pictures, 0 cars vanished, jumped or out of line, 0 rejected.
- With constant input every car's state (+0..+0x100) is the same every 100 steps over 2,000 steps or more in Original, 60 and 120, chase and cockpit view. The per-step comparison with 0.1.2 is [below](#same-race-as-012).
- Speed, full screen, 3x 16:10, no other job running, 84 s each, the car standing: Original 33.5 pictures a second (31.5 to 34.0); 60: 66.9 (64.9 to 68.0). Driving about 35 s: Original 33.5 (lowest 31.4); 60: 66.9 (lowest 64.9).

Not verified: how even the pictures come, a person playing on a 120 Hz display, 120 fps speed on an idle Mac. The pictures can be uneven; Original is the tested mode.

Test switches: `NFSPC_FPS60=0|1|2`, `NFSPC_FPS60_FORCE=1` (every step gets its pictures whatever the time), `_ALPHA=<0..1>`, `_TRACE=1|2`, `_NOCHECK=1`, `_SIMLOG=1` (the cars and the player every 100 steps, in every mode), `_SIMLOG_EVERY=n`, `_SIMDUMP=1`, `_RAWDUMP=step:prefix`; `NFSPC_NFS1_SHOTS=lo-hi:prefix` writes every shown picture in those steps (`NFSPC_NFS1_SHOT1X=1` also the 1x picture); `NFSPC_RACE_PROFILE=1` logs the cost of a race picture in Original.

## Same race as 0.1.2

The lifter gives the same C as 0.1.2's (2,266 functions). Test race: Coastal, Ferrari 512TR, one opponent, constant gas and steering, two gear changes, partly off the road. The game seeds its random numbers with the time of day, so both run with a fixed clock (`NFSPC_TEST_CLOCK`). `tests/sim_compare.py` compares every car's position, matrix and speeds and the player's place at each step.

| Check against 0.1.2 | Result |
|---|---|
| Original, no window, CPU drawing | equal, 800 of 800 steps |
| 60; 120; 2x 16:9 (each without a window) | equal, 760 of 760 steps (the reference run ended at step 789) |
| Window: 1x; 60 at 2x; 4x 16:9 | equal, 760 of 760 steps |
| Race picture at 4x 16:9, 2x 16:10, and 3x 4:3 with Long view distance, steps 100, 300, 500, 750 | 0 pixels differ |
| Sound, same script, 75 s (`NFSPC_WAV`) | every sample equal from 9.7 s to the end, with the whole race; between 3.2 and 9.7 s, at the menu clicks, samples differ |
| `settings.ini` of 0.1.2 with twelve changed values | 27 of 27 values taken over; a second start changes nothing |
| A save folder of 0.1.2 | the saved car is shown; no save file changes |
| A `controls.ini` of 0.1.2 | the same pad and key assignments; the file stays |

Old settings keys (`sharpen=1`) are renamed at the first start to the kit's form (`NFSPC_SHARPEN=1`). Saves and `controls.ini` are used as they are.

The hash of the whole player record is not part of the proof: it differs in some steps at 60, 120 and wide, and also between two runs of 0.1.2.

## Open and not verified

- Orange streaks over the sky and the horizon too low for about 20 pictures after a camera change (4x 16:10, desert track): seen once, not reproduced with scripted camera changes. Cause unknown.
- An earlier version stopped responding once, place not noted. Probably the [finish of an open road](#stop-at-the-finish-of-an-open-road); not proven.
- Not verified: most tracks and cars, the settings rows that the [audit](settings-audit-nfs1.md) does not prove, a saved tournament (`.SAV`) of 0.1.2, two players, a tournament to its end, the sound by ear, split screen.
- Skip Logo Movies is not available: `TITLE.TGV` is the game's CD check and a missing `EA.TGV` stops it ("OPEN FAILED"), so skipping needs a code hook on the movie call.
