# The Need for Speed SE (PC): port log

The DOS build of NFS SE as a native Mac app by static recompilation, on this repo's own x86 lifter and DOS runtime.
Every number is measured; unverified items say so. Status (2026-12-09): playable; see the README for known issues.

## Sources (pinned)

| What | Where | Pin |
|---|---|---|
| Lifter | own: `recomp/le.py` (LE loader), `recomp/x86scan.py` (function discovery), `recomp/x86lift.py` (x86 to C) | this repo |
| Runtime | own: `runtime/x86/x86.h` (CPU state, flags, memory) | this repo |
| Decoder | capstone 5.0.7 (BSD-3-Clause, pip) | 5.0.7 |
| Test oracle | Unicorn 2.1.4 (GPL-2.0, pip; test-only, not shipped) | 2.1.4 |
| Game | `NFS_DOS.EXE` from the NFS SE disc, or an unpacked `NFS.EXE` (same layout) | layout check in the importer (to do) |

## 1. Spike (2026-12-06)

Goal: decide whether our own x86-to-C lifter can carry the DOS build. Result: **go**.

| Step | Result (measured on `NFS_DOS.EXE`, M1 Pro) |
|---|---|
| LE loader (`recomp/le.py`) | 4 objects, entry 0x94444, 27,308 fixups applied (27,304 32-bit offsets, 4 16:32 pointers) |
| Function scan (`recomp/x86scan.py`; seeds: entry, call targets, relocated pointers into code) | 3,126 functions, 219,235 instructions, 110 jump tables (1,708 targets), 2.6 s. The unpacked copy's `NFS.EXE` gives the same 3,126 functions |
| Instruction mix | x87 90 (0.04 %): the race code is integer/fixed point. `in` 239, `out` 323, `int` 116, `cli` 82, `iretd` 20 (interrupt handlers), `rep movs/stos` 172 |
| Lift (`recomp/x86lift.py`) | 2,835 of 3,126 functions to C. Not lifted: data seeded as code (relocated pointers into tables inside the code object: `hlt`, `arpl`, BCD, undecodable) and real gaps: x87, `rcl`/`rcr`, `loop*` family, `outs*`, `bswap`, `lidt`/`sldt`/`lsl`/`lar`, `cr0` |
| Differential test (a one-off spike script, not kept in the public repo): 625 leaf functions, lifted C vs Unicorn on the original bytes, 10 random states each, registers + flags + every written byte | 4,214 trials equal, 121 different, 1,915 skipped (Unicorn faulted: divide by zero, unmapped random pointers). The 16 functions with a difference: 9 are data seeded as code (`ret 0xf001`), the rest are harness artefacts (segment register values in `segread`, a random 4 GB `memset` count, `push es` writing 2 vs 4 bytes below `esp`, zf after `idiv` which x86 leaves undefined). No lifter error remains in this set |
| Lifter bugs the test found and fixed | a function whose shared epilogue lies before its entry started at the epilogue (now `goto` the entry); `push`/`pop` of a segment register moved `esp` by 2 instead of 4 |
| Whole program to C, clang -O2, 19 files in parallel | 41 s wall (210 s CPU), 27 MB objects (every flag computed; flag liveness will cut this). 2 files fail on data seeded as code |

DOS and hardware services the code uses (a one-off spike script, AH/AX from the instructions before each `int`):
DOS file I/O (3C-43, 4E/4F find), memory (48/49/4A), vectors (25/35), date/time (2A/2C), DPMI (`int 31`), VESA set
mode and 64 KB bank switching (`int 10` 4F02/4F05), text/VGA BIOS calls, mouse (`int 33`), and ports: PIT 40/43, PIC
20/21/A0/A1, keyboard 60/61/64, VGA 3C4/3C7-3C9/3CE/3D4, DMA (0-8, 0A-0C class), Sound Blaster (base+0xE etc.), game
port 201.

Next (dependency order): seed only real code (call targets, data-object pointer tables, jump tables; drop relocated
pointers into code-object data) and lift the missing instructions; DOS/DPMI runtime with file access to the imported
folder; timer/PIC with the game's interrupt handlers called at the programmed rate; VESA banked frame buffer + palette
to a window (Metal); keyboard, then gamepad as the 0x201 joystick; Sound Blaster DSP + DMA to SDL3 audio; boot to the
title screen; then a replay gate.

## 2. Windows build boot (2026-12-06)

NFS_WIN.EXE (Windows 95, DirectDraw 1, Watcom 10.x, base 0x400000) lifted whole: 2,266 functions, no unhandled
instruction on the paths played so far. Reached: EA logo, title, menus, Control Central, a Head to Head race on
Coastal (cockpit view, race clock in real time). Headless runs with scripted keys (`NFSPC_KEYS`) and shots.

Blockers and causes (each fixed in the recompiler or runtime, never in generated code):

| Symptom | Cause | Fix |
|---|---|---|
| sprintf called a heap address | `call [esp+n]` pushed the return address before reading the target | lifter reads the operand first |
| hang after DirectDrawCreate | WaitForMultipleObjectsEx on handle 0 waited forever; Windows fails at once (WAIT_FAILED, error 6) | invalid handles fail |
| null vtable call after CreatePalette | CreatePalette popped 4 arguments, it has 5 | 5 |
| endless list search in game code | `.bss` has raw offset 0 and a raw size: both loaders copied the file header into it | sections without file data stay zero |
| exit after `paths.dat` not found | the retail flag (0x4c5ccc = 1) requires the installer's path table | `games/nfs1` writes paths.dat (19 × 80 bytes); movie path on `D:` passes the CD test (GetDriveTypeA + title.tgv) |
| black screen during logos | fades only call IDirectDrawPalette::SetEntries | present when the primary's palette changes |
| primary surface not recognised | the game fills ddsCaps but leaves DDSD_CAPS out of dwFlags | read ddsCaps always |
| scripted keys ignored | lParam had scan code 0; the game reads the scan code | scripted keys carry the PC scan code |
| RACE does nothing | menu actions test the mouse position; keyboard navigation moves the cursor with SetCursorPos and relies on the WM_MOUSEMOVE Windows sends | SetCursorPos posts WM_MOUSEMOVE; host mouse added |
| missing function at race start | Watcom jump tables `jmp cs:[ebx+table]` (pre-scaled index) and tables starting at index 2 (zero slots) | scanner recognises both from the relocation table |

CD check (verified in code): the game does not read the disc. It checks that the drive letter of the movie path
in paths.dat is a CD drive and that `title.tgv` exists there. No executable patch is needed.

Not verified yet: sound output, joystick/gamepad in game, all tracks and modes, long runs.

### Sound and movies (2026-12-06)

- `nfs.cfg` (installer output, four words) gates sound and FMV; missing means silent. `games/nfs1` writes
  `YESSOUND VIDEO ENGLISH NOREMOTE`.
- The game plays through `waveOut` (5 headers of 4 KB, refilled on WOM_DONE), not DirectSound, in the front end;
  FMV (`.tgv`) is paced by audio. Headless runs need a real-time audio clock (host null-audio thread).
- Verified by capture (`NFSPC_WAV`): logo jingle and intro music, mean −15 dB, peak −0.9 dB; EA, Pioneer and intro
  movies play. Not yet checked: in-race sound (engine, DirectSound?), music in menus.

### First play-test follow-ups (2026-12-06)

The owner played a full race windowed: picture, sound, keyboard and mouse fine; gamepad dead; a short noise on menu
clicks.

- **Menu click noise.** The confirm sound is sample 2 of `SIMDATA/SOUNDBNK/FRONT_MW.BNK` (EACS header: 16 kHz,
  16-bit, mono, 0x800 samples at file offset 0xb20). Its data is a broadband "clack" with full-scale transients. The game
  mixes it at full volume (bank volume 0x7f) over music at about -30 dBFS RMS, so it peaks near 31000. Measured with a
  WAV capture (`NFSPC_WAV`) and the channel arguments from lldb (`f_00497d5b`): the game plays its own data unchanged.
  The ADPCM music decoder (0x4a55e4) decodes a dumped stream identically to a Python reference. No lifter fault was
  found; the loudness is the game's. Unverified: how loud it was on a 1996 sound card (the in-game Sound FX volume
  lowers it).
- **Callbacks run to completion.** waveOut `WOM_DONE` and `timeSetEvent` callbacks now run with `x86_atomic_depth`
  raised, so a loop poll inside them does not hand the CPU to the game thread. On the single-CPU Win9x machines these
  callbacks ran at interrupt time and the game's mixer (channel set-up at 0x497d5b vs mixing at 0x497cb2) has no lock.
- **TerminateThread** was ignored (17 calls per session: streaming/loader threads). It now marks the thread; the
  thread leaves through its exit `longjmp` at the next point it holds the guest lock (a poll, a wait, a sleep), a
  suspended one leaves without running, a waiting one is woken. Race checked after the change (4 terminations).
- **Gamepad.** Cause: the game only uses a joystick that has a calibration in `gamedata\config\joystick.cfg`
  (92 bytes) and only for the devices chosen in `config.dat` words 0x5f36/0x5f38/0x5f3a (steering, gas/brake,
  shifter; the disc copy has the keyboard). Fix: `game_setup` writes the calibration the game's own screen (0x43bc00)
  would store for a 0..65535 axis centred at 32768 (16.16 scales `n/(range+1)`), and once per player folder (marker
  `.pad-defaults`) selects analog steering, analog pedals and button shifting in `config.dat`. The player can change
  it in Options; the game falls back to the keyboard when no pad is found at boot. Pad profile (`games/nfs1/nfs1.c`):
  left stick X/Y, RT = gas (Z, 65535 at rest), LT = brake (R), RB/LB = buttons 1/2 (shift up/down; Space/Enter in
  menus), Y = button 3, X = button 4; A = Enter, B/Start = Esc, d-pad = arrow keys (the game's joystick menu path
  moves left/right but not up/down on Control Central). Host: 12 % radial stick dead zone (exactly 32768 at rest:
  the game re-calibrates when X/Y are more than 75 off-centre at boot), 8 % trigger dead zone, the pad is opened
  before the game thread starts (the game enumerates joysticks once). Verified headless with the virtual pad
  (`NFSPC_PAD`): menus, race start, gas, shift N→1→2, steering. Not verified: a physical pad by a person, the meaning
  of buttons 3/4 in the race.

## Installer (2026-12-06)

The release is a DMG with `Need for Speed Classics PC Installer.app` and a kit; no game code or data
(the porting kit's release model, same flow as the PS1 ports' installer). The installer
is one for all games of the repo: `games/<id>/game.json` is the per-game table (title, executable name, accepted SHA-1s, other
executables to name in a refusal, icon file); NFS2/NFS3 are added by a folder with that file and the game's `.c` files.

| Step | What | Where |
|---|---|---|
| Copy | A disc image (ISO 9660 data track, 2048-byte or raw 2352/2336-byte sectors; `.iso`, or `.cue`/`.bin` of one track) or a game folder is copied whole to `~/Library/Application Support/The Need for Speed SE (PC)/game/`; the game is found by the SHA-1 of `NFS_WIN.EXE` at the top level; the copy is checked again after writing; the executable is never changed | `mac/import_disc.py` |
| Lift | `/usr/bin/python3` (3.9) runs `recomp/x86lift.py` with the kit's Capstone 5.0.9 (the published `py3-none-macosx_11_0_arm64` wheel: Python module and `libcapstone.dylib`, minos 11.0) | `mac/build_game.sh` |
| Compile and link | Apple's clang, generated files at `-O1`, `runtime/win32/main.c` and `games/<id>/*.c` at `-O2`, one job per performance core, linked with the kit's `libpc_runtime.a` (x86 runtime, Win32 layer, host with compiled shaders, Dear ImGui overlay), SDL3 and `-lobjc -framework Foundation`; MoltenVK is loaded at run time from the app's `Frameworks/` | `mac/build_game.sh` |
| App | `The Need for Speed SE.app`, ad-hoc signed, bundle id `io.github.sanyokkua.nfs-classics-pc.nfs1`, minimum macOS 15.0; icon from the copy's `NFSICONN.ICO` (32x32, 4 bit, scaled by whole factors) | `mac/assemble_app.sh`, `tools/ico_icon.py` |

The loader now defaults the game folder to `game/` in the player folder when `NFSPC_GAME_DIR` is not set (a Finder launch has no
environment); the variable still wins.

Accepted builds (`games/nfs1/game.json`): `NFS_WIN.EXE` 1,069,056 bytes, SHA-1 `1f35bdd742c12a9ce725e98f6a82217f76ed017e` (the
disc's). No other Windows build is known.

### Unpacked copy (decision with evidence)

The downloaded "unpacked" folder holds `NFS.EXE` (SHA-1 `b474d903abd1841df9387ef95c260e221606f9b1`), `DOS4GW.EXE`, `BE.EXE`,
`JCU.EXE` and the disc's data folders. `NFS.EXE` is `NFS_DOS.EXE` with 6 bytes changed (same size 1,254,591), another
build of the **DOS** executable. It has **no `NFS_WIN.EXE`**, and
this port runs the Windows build (the DOS/DPMI runtime is not built), so it is not a patched variant of the supported
executable: the importer refuses it (exit 5, "has NFS.EXE (the DOS build ...), but this installer needs NFS_WIN.EXE"). A patched
`NFS_WIN.EXE` of the same size would be refused until its SHA-1 is added to `exe_sha1`; the lifter's seeds and hooks are address
based, so a few changed bytes in code that is not on a seeded path are lifted as they are (the owner's earlier decision), but no such
file has been seen, so no hash was added. Not verified: an installed (not disc) Windows copy; the folder import was tested with a
copy of the disc's files.

### Verified (Apple M1 Pro, macOS 27, scratch `HOME`, `NFSPC_NO_UI=1`)

- `tools/build_deps.sh`: SDL3 3.4.20 built from source (minos 15.0), MoltenVK from Homebrew (minos 12.0), Capstone wheel by SHA-256 (minos 11.0).
- `tools/make_dmg.sh` (dev mode, uncommitted sources): DMG 5.8 MB, `tests/dmg_no_game_code.sh` PASS: 84 files, 1,385 known game file hashes
  and 55 executable windows checked against an imported folder. The test FAILS on a DMG with `NFS_WIN.EXE` renamed to `notes.dat` (hash and
  55 windows), on `rec_00.c` (by name, 351 lifted function names) and on `rec_00.c` renamed `readme.txt` (351 lifted function names).
- Disc image `.iso` (514 MB, 1,602 files): installer end to end 28 s (lift 7.5 s, 19 files compiled in parallel). The 1,602 files equal an
  independent extraction with `bsdtar` (`diff -r`: only an empty `GAMEDATA/SAVEGAME` directory is not created).
- Game folder (a copy of the imported files): 27 s; `NFSPC_REBUILD=nfs1`: rebuild without a disc works.
- The unpacked DOS-only folder: refused, nothing written to the player folder but the log.
- The built app, headless 20 s (`NFSPC_HEADLESS=1 NFSPC_SECONDS=20`, Esc tapped by `NFSPC_KEYS` to skip the movies): the Game Mode menu
  (Single player, Modem/serial, Network, Exit) is on the last frame; the same frame from the disc-image and the folder install (byte-identical
  PPM); windowed 8 s: Vulkan swapchain on the M1 Pro, no error. `codesign -v --deep --strict` OK, ad hoc, minos 15.0.
- Not verified: macOS older than 27 (minimum 15 is by the load commands only), a Mac with only the Command Line Tools and no Xcode or
  Homebrew (the build Mac has both; the installer uses `/usr/bin/python3`, `xcrun clang` and the kit's files only), the Gatekeeper path for a
  downloaded DMG (quarantine), the file dialogs (`NFSPC_NO_UI` skips them), a physical play session from the installed app.

## Race picture, timing and 60 fps (2026-12-06/07)

### Race step clock

- The race simulation runs fixed steps: one every 3 ticks of the game's 100 Hz multimedia timer (33.3 steps/s); the step
  counter is the dword at 0x4c5590. The main loop (0x455e8a) runs due steps, then draws one race frame (0x44cc74).
- Bug fixed (winmm): the game re-arms a one-shot `timeSetEvent` from inside its callback. Counting the new
  delay from when the callback ran (late) instead of from its due time made races run at 29.7 steps/s, 11 % slow. Now
  33.3; the period measured over a race is about 30.03 ms.
- With the scripted test race the race clock starts about 41.3 s after launch; test input with `R<seconds>` steps
  (`NFSPC_KEYS`, `NFSPC_PAD`) follows the race clock, applied on the game thread. The game reads the pad once a frame
  (joyGetPosEx before the frame's steps), so changing input reaches the same step only when every frame runs the same
  steps: on an idle machine a scripted race repeated exactly, on a loaded one (2026-12-09) not even Original against
  Original. Constant input (held from race time 0.1 s) repeats exactly on a loaded machine too.

### Race picture (upscaling, 16:9, 16:10)

`games/nfs1/render.c`: the race's 3D drawn at 1-4 x 640 x 480 into a big bitmap of our own while the main camera is
selected (scaled camera record, projection globals from it); the game's 2D (dashboard, mirror, texts, map) stays 1x and
is composed over it at present time. 16:9 and 16:10 are Hor+ (the 4:3 focal, wider sides); in cockpit view the dashboard is
stretched at its outer edges to reach the screen sides (see "Owner's video" below). Low-res mode (320 x 200), menus and movies stay 1x.

### Performance (Release build, M1 Pro)

| Change | Effect |
|---|---|
| 0x4a070c (affine textured span) and 0x48cc49 (row copy through a column table) as native C (`games/nfs1/spans.c`) | byte-identical to the game's code over 200,000 calls of each (`NFSPC_SPAN_CHECK`) |
| 0x4a02d8 (transparent span) native (a589737) | byte-identical over 200,000 calls; 4x picture 1-2 ms faster |
| HUD composite in 16 bands on GCD (`dispatch_apply_f`, user-interactive QoS) | |
| Together | race picture 3.1 -> 2.0 ms at 1x, 11 -> 4.4 ms at 2x |

The rest of the frame's CPU time in profiles is the game's own spin-wait between steps (0x475c14, 0x455a5c).

### 60 / 120 fps (`games/nfs1/fps60.c`, rebuilt 2026-12-09)

The simulation keeps its 33.3 steps/s. The step's frame is drawn as the game draws it but not shown; then k + 1
pictures follow over the step (k = 1 at 60 fps, 3 at 120 fps), picture i with the cars and the camera at t = i / (k + 1)
between the previous step and this one. The last picture (t = 1) is the step itself. Delay: one step (30 ms).

- **Bug (play-test 2026-12-08)**: at 60/120 fps the car vanished or jumped for single pictures. Cause: the old method
  blended every memory word that moved smoothly over the last steps, each on its own. The camera's position (view
  object +0x10) was blended but its rotation matrix (+0x94) was not, and neither were the car slice bytes and the
  misaligned fields the drawing derives the drawn pose from: camera and car disagreed for a picture.
  Measured before (forced 60 fps, 1x 16:10 chase, weaving race, steps 250-860): 13 of 182 comparable pictures without
  the car, 2 size spikes, 1 out of line (evidence sheet: step 444 has no car).
- **Now: transforms, not memory words.** Per step the poses are read: the view object ([0x511fe0]: position +0x10 and
  its copy +0x1c, main matrix +0x94, mirror matrix +0xb8, heading +0x78) and every car (table 0x509e1c, [0x509e14]:
  position +0/+4/+8, matrix +0x24..+0x44, vector +0x78/+0x7c, heading +0x10). A picture writes the poses at t:
  positions linear, matrices row by row then made orthonormal again (lengths kept), 16-bit headings the short way
  round. Everything else stays at this step: track slices, draw windows, wheels, HUD, sky, map (the HUD is the step's).
- **Memory around a picture**: before it, the view object and the car records get the values they had before the
  step's own drawing (the drawing writes per-step fields into them, such as the drawn position copy at +0x359, and
  skips a car it marked drawn); after it, the values from before the picture. Timer and sound callbacks and the
  game's other threads wait while a picture is drawn; the sound streams' service (0x4640d0) is skipped in pictures.
- **Cuts**: no interpolation when the view changed (mode, camera object, target car, car count), the camera moved more
  than 6 units (0x60000) or turned more than 30 degrees in one step; a car that moved more than 6 units or turned more
  than 45 degrees (a reset) keeps this step's pose.
- **Confidence check**: a picture must draw the same set of cars as the step's own drawing (hooks on 0x45a724, a car's
  body, and 0x45a768, the own car in the cockpit) and at least about half its polygons; otherwise this step's pose is
  drawn and shown instead (counted as rejected in `_TRACE`).
- **Pacing**: k + 1 pictures must fit after the game's own drawing within the step (measured costs, a 2 ms margin).
  When they do not, 120 drops to 60 and 60 to the step's own picture at once; it goes up again after a second (33
  steps) of fitting. The levels are whole: no partial steps (no judder from 1-2-1 pictures a step).
- **After (same race and settings)**: 273 comparable pictures with the car: 0 vanish, 0 jump, 0 size spike, 0 out of
  line; 0 rejected, 0 cuts.
  Three races (forced; weaving, chase view): 60 fps 1x 16:10 (273 comparable pictures with the car), 60 fps 1x 16:9
  (209), 120 fps 2x 16:10 (116): 0 vanish, 0 jump, 0 size spike, 0 out of line; 0 rejected, 0 cuts. A fourth race at
  60 fps 2x 4:3 with real pacing stayed at the step's own picture (33 fps) on the loaded machine.
- **Simulation unchanged** (2026-12-09): with constant input (gas and shift held from race time 0.1 s; the player's
  car stays at the start, the 7 others drive the race), each car's state (+0..+0x100 of every car record: position,
  matrix, speeds) every 100 steps over 2,100 steps is identical in Original x2 (1x 4:3 and 2x 16:10), 60 fps (1x
  16:10) and 120 fps (2x 16:9), chase view.Cockpit view: identical over 2,000 steps in Original x2 (4:3
  and 16:10), 60 fps (16:10) and 120 fps (2x 16:9), repeated once more for Original against 120 fps. The player's
  record (0x800 bytes) also differs between two Original runs at +0x394 (every checkpoint, 1x 4:3 against 16:10) and
  once at +0x340: picture-side words, not the car's state.
  Scripted races with changing input are not comparable across runs on a loaded machine, not even Original with
  Original: the game reads the pad once a frame (joyGetPosEx before the frame's steps), so input reaches the steps
  according to how many steps each frame runs. The step log is now written at exact steps (hook on 0x45597c).
- Test switches: `NFSPC_FPS60=0|1|2`, `_FORCE=1` (every consecutive step gets its k + 1 pictures whatever the time:
  for a loaded machine; the pacing never reaches 60 there), `_ALPHA=<0..1>`, `_TRACE=1|2` (statistics every 300
  steps; 2 also every rejected picture), `_NOCHECK=1` (no confidence check), `_SIMLOG=1` (each car's hash and the
  player's car every 100 steps, `_SIMLOG_EVERY=n`), `_SIMDUMP=1` (the player's record), `_RAWDUMP=step:prefix` (data
  and heap at 6 steps). `NFSPC_NFS1_SHOTS=lo-hi:prefix` writes every shown picture while the step is in lo..hi.
- GPU against CPU, same picture (`NFSPC_ROWS_CHECK=2`, window, vsync off): 0 px at 1x 16:10 cockpit, forced 60 fps,
  steps 300, 450 and 600 (in-between pictures).
- Not verified: frame pacing on an idle machine (this machine ran at load 40-130 during the work, so 60/120 fps were
  tested forced; real pacing fell to 33 there), so no new fps table; a person playing on a 120 Hz display; GPU against
  CPU in chase view and at 2x (windowed runs stopped in the intro at 522 frames while the display slept; headless
  runs are CPU only).

### Installer with the race hooks (2026-12-07)

`games/nfs1/*.c` (now with `spans.c`, `fps60.c`) and `hooks.txt` (0x4a070c, 0x48cc49, 0x4640d0) are built on the
player's Mac by the installer. DMG 5.8 MB, `tests/dmg_no_game_code.sh` PASS against the imported game folder (88 files,
1,387 known file hashes, 55 executable windows). Clean install in a scratch `HOME` from the game folder: 25 s. The
installed app ran the scripted race in Original, 60, 120 fps, 1x and 2x, 4:3 and 16:9 with the same simulation as the dev
build.

## Copy-protection trap: simdata is read-only (2026-12-07)

At each race start the game loads the car's spec (`.PBS`), checks its byte sum, and then (0x4402ce-0x440344) creates
`simdata\carspecs\By_R&T` for writing. When that succeeds it writes 4 bytes and sets the spec's field +0x3c to 0: the
car barely moves (1st gear, 1 mph at 12 s of the scripted race instead of 2nd gear, 75 mph). On the CD the folder is
read-only, the create fails and the trap never fires. Before NFS2's runtime merge the create failed by accident (the
save folder had no `simdata\carspecs`); the merge made copy-on-write create the save folder's subfolders, and the trap
fired in every mode. Fix: `game_cd_dirs` (kernel32.c) lists the folders that are on the CD; writing there fails with
access denied. NFS1 sets `simdata`. Verified: 8 races after the fix (Original x2, 60 x2, 120, 16:9, 2x, 4x 16:9) give
the pre-merge car at every checkpoint (4x 16:9 logs one checkpoint at step 701, a slow picture; the rest agree).

## Owner's video: scaling, 16:9 and menu keys (2026-12-08)

A 4.5-minute screen recording of the owner playing (windowed, Stretch, Sharpening and Bloom high, Vivid) showed:

| Time | Setting | Symptom |
|---|---|---|
| 1:01-1:18 | 4x 4:3 | most of the sky black; quads of sky pop in and out |
| 3:01-3:10 | 2x 16:9 | right part of the sky black or holding an old picture (the stands smear into it) |
| 3:33-3:39 | 16:9 cockpit | dashboard 4:3 in the middle; orange blocks in the bottom corners |
| 1:40, 3:46-4:27 | menus | Enter or pad A goes one screen too far (Car Showcase opens from the name box) |
| 3:45 | 1x 16:9, 60 fps | counter shows 33 fps |
| after pause | all | about 1 s of black before the race comes back |

### Sky dropped in the big picture

Cause: with the horizon on, the sky (0x43af80 -> 0x43b298) is drawn as quads, and a quad is dropped whole when (a) a
corner's screen x is beyond +-0x500 (1280, twice the 640 width), or (b) it lies wholly right of the screen's right edge
`[0x512024]` (set to 640 at 0x44c9a2) or wholly left of `[0x51202c]`. In a picture up to 3416 wide both tests dropped
the right part of the sky; nothing drew there, so the bitmap kept black or the previous picture.
Fix: `hooks.txt` raises the 14 `+-0x500` literals to `+-0x2000` (the fillers clip in x); `render.c` sets `[0x512024]`
to the big width while 0x43af80 runs and restores it after.
Evidence: the same race moments before/after: 4x 4:3 sky complete (was mostly black), 2x and 1x 16:9 right sky
complete (was black or stale). 1x pictures are unchanged.
Left: at 4x 16:9 the outer top corners stay black. The corner strip of sky (about -3000..+540 px) never reaches the
filler; raising the limit to 0x6000 or 0x7fff did not help. Not found. A faint seam at the far right at 4x 4:3.

### Sky edges stale at 4x (second video, fix/nfs1-video2)

Cause (the "Left" above): the corner quads did reach the filler. The textured triangle fillers (0x484ee8, 0x4859f8,
0x4a9b08) build a table of texel offsets along a triangle's widest row at 0x52d3a8 (1556 dwords, shared with the 2D
row copies) and drop a triangle whose widest row is 1536 px or more (`cmp esi, 0x6000000`). At 4x the outer sky quads
are about 1650 wide, so they were dropped: the picture's left and right edges kept stale pixels (the black top corners
at 4x 16:9; at 4x 4:3 a strip ~30 px (1x) wide holding an old picture or black, the "seam").
Fix: `hooks.txt` moves the table to 0x18050000 (16384 dwords; 20 references) and raises the 3 limits to 12288 px.
Evidence: the big picture pre-filled with a marker colour (CPU path): before, marker strips x < 118 and x > 2442 at 4x
4:3 bumper view and the black corners at 4x 16:9; after, none. Same-frame GPU vs CPU shots 0 pixels differ (4x 16:9,
4x 4:3, 3x 16:9 at 60 fps, 2x 4:3); car record identical at 4x 16:9 60 fps.
Left (game's own): with the camera rolled a thin sliver under the tilted leftmost sky panel is not drawn by the band
fills (865 px at 4x 16:9 in one frame; it scales with the picture).

### Race aspect 16:10 (feat/nfs1-1610)

Why: a MacBook screen is 16:10; with 16:9 it shows bars, with Stretch the picture is squashed. NFS II SE has the same row.
How (`render.c`): the race aspect is 0 (4:3), 1 (16:9) or 2 (16:10) (settings.ini `race_aspect`, `NFSPC_WIDE`, the
existing values unchanged). The 1x layout width is 768 for 16:10 (854 for 16:9): the same Hor+ widening, cockpit stretch
and band below the 3D, only narrower; the picture's shape is 16:10 on both paths.
Evidence (Rusty Springs, scripted race, 60 fps, GPU window with `NFSPC_ROWS_CHECK=2`):
- Shots at 1x-4x in cockpit, bumper and chase view: sky, road and scenery reach both edges; in the cockpit the dash and
  pillars reach the edges, gauges, mirror and map keep their shape.
- Same-frame GPU vs CPU: 0 px differ in 81 of 84 shots. The other 3 (1x and 2x, step 400, bumper and chase view) differ
  by 200-860 px on a roadside building at the left edge; the same frame at 1x 16:9 differs too (508 px): not 16:10's.
- Car x/y/z/angle at every 100th step (14 checkpoints) identical to 16:9 at 1x and 4x. The record hash differs in one
  word, +0x394, fixed for the run and set by the aspect alone (4:3 ffff4d00, 16:10 ffff6b00, 16:9 ffff7a00); 4:3 and
  16:9 already differed there.
- 4x 16:10 60 fps, GPU, windowed: median 60, 5% low 58 (4x 16:9 in the same session: 59.1 / 56).

### Widescreen HUD layout (feat/nfs1-ws-b)

Why: at 16:9 and 16:10 the HUD stayed a 4:3 block in the middle, and in the cockpit the map's right part was stretched
with the dash edge (about 1.5x wide at 16:10).
How (`render.c`, `hud_column`): per output column and row, the 1x column the 2D comes from; every piece keeps its shape
and goes to the screen's edges. HUD bar (rows 0-31): times to the left edge, lap and position to the right, speed and
gear in the middle, gaps from a text-free bar column. Chase and bumper view: rev counter to the left edge, map to the
right; where they were, the race picture shows (Hor+); the band below the 3D goes on with its own texture instead of a
repeated edge column. Cockpit: pillars and dash edges stretched as before; in the map's rows the map and the dash right of
it go to the right edge unstretched and dash columns 464-511 stretch over the gap (since 2026-12-09 only 492-511: see
"Cockpit wheel at 16:9 and 16:10"). Places measured in the game's 1x
pictures (2D vs 3D mask): rev counter x 10-165 from row 289, map x 518-633 from row 304, bar groups split at 254 and 404.
The pause menu is its own screen (not the race frame), so it is not affected.
Evidence: shots at 1x 16:9 and 16:10 in cockpit, bumper and chase view; same-frame GPU vs CPU 0 px at 4x 16:9 cockpit,
4x 16:10 chase, 2x 16:9 chase, 2x 16:10 cockpit (steps 60-1000); car record and hash identical to 16:9 (13 checkpoints).
Not checked: the replay after a race (its bar may sit in the rows that move).

### Cockpit wheel at 16:9 and 16:10 (2026-12-09)

Bug (play-test 2026-12-08): in the cockpit at 16:9 and 16:10 the steering wheel's right rim was stretched wide. Cause:
in the map's rows (300-479) the dash columns 464-511 stretched over the gap left of the map, and the rim lies there.
Measured: the rim's rightmost column in the game's 1x pictures (`NFSPC_NFS1_SHOT1X=1` with `_SHOTS`, pixels that change
between pictures in rows 300-479, x < 512) over 184 pictures from full left to full right lock: x 489 at most (rows
430-450). Columns 490-511 are plain dash. Fix (`render.c`, `hud_column`, `DASH_X0` 492): only dash columns 492-511
stretch over the gap; the wheel keeps its shape. Evidence: shots at 1x and 2x, 16:10 and 16:9, wheel centred, full left
and full right lock (steps 215, 300, 430), before and after: the rim is round after. 4:3: the dash rows of the same
shots are identical before and after (124 pixels of the map's moving opponent dot differ at one step).

### Play-test 2026-12-09: lights, wheel, right-side scenery, camera-switch streaks (fix/nfs1-widescreen)

- **Start lights at 16:9 and 16:10.** The lights replace the HUD bar before the start: 5 boxes 120 wide, 10 apart,
  x 0-639, rows 1-28, a 6-column rim. The bar's widescreen layout (times left, lap right, column 403 in the gaps) cut
  them into 6 uneven boxes. Fix (`render.c`, `lights_shown`, `lights_column`): when the 1x picture shows the lights
  (rim and gap columns of all 5 boxes in all 28 rows; never true for the bar, checked at steps 110 and 200), the bar
  rows show 5 equal boxes over the whole width, rims unstretched, insides stretched, 10-wide gaps. Evidence: steps 110,
  1x 16:9 and 16:10, Diablo and others: 5 equal boxes; before 6.
- **Cockpit wheel.** The fix of 2026-12-09 measured one car: the rim reaches x 489. The Diablo's reaches x 520 and the
  Viper's x 510, under the translucent map (x 518-633, rows 304-445), so moving the map to the right edge with a
  stretched dash band (492-511) tore those wheels. Fix (`hud_column`): in the map's rows every column left of x 634 stays
  in place (wheel and map too); only columns 634-639 stretch to the right edge, as the outer 48 columns already do in
  the rows above. Evidence: all 8 cars, cockpit, step 300, 1x 16:9 and 16:10: the wheel is round in every car. Cost: the
  map no longer sits at the right edge in the cockpit, and the stretched strip right of it shows horizontal streaks of
  the dash (like the pillars at the left edge).
- **Scenery at the right vanished early at 2x-4x.** 0x44a450 drops a scenery quad when any corner's screen x lies
  outside -0x800..0x800 (1x units: x counts from the left edge, so the right margin is 0x800-640). In the big picture
  the x are k times larger, so at 4x anything past 1x x 512 was dropped. Fix (`f_0044a450`, in `hooks.txt`): while the
  big picture is drawn the same test with the 1x margins on both sides: -0x800*k .. (0x800+w1-640)*k. Evidence: 4x 16:9,
  Rusty Springs, RX-7, chase, steps 345-440: the buildings right of the arch are drawn after, missing before. Also at
  4x 4:3 (not a same-frame pair: input landed on other steps). At 1x 4:3 the limits are the game's own.
- **Streaks after a camera switch (not reproduced).** The owner's recording (4x 16:10 GPU, desert track, RX-7, cockpit
  to bumper at timer 5.0) shows orange streak bands over the sky and the mesa too low for about 20 frames (timer
  5.5-6.1), then clean. Scripted switches (C at steps 340-375, cockpit, bumper, chase) on the CPU path (4x 16:9) and the
  GPU path (4x 16:10, `NFSPC_ROWS_CHECK=2`, GPU vs CPU 0 px) showed no streaks in any picture. Open.

Simulation: `NFSPC_FPS60_SIMLOG=1`, RX-7 on Rusty Springs driven by the pad (RT, RB shifts), 4x 16:9: the player's
car hash is identical before and after at all 19 checkpoints (steps 100-1900), and in a second run after.

Test notes: headless runs are scripted on wall-clock times; with a load average near 60 (other builds) the menus
went astray (wrong race, wrong car). Two runs of one binary differ already without input: the opponent's car hash and
the 2x 4:3 picture at the same step (about 1,700 px). The 4:3 picture before/after differs by the same amount, so it
proves nothing either way; at 4:3 `hud_column` returns the column unchanged and the lights test is off.

### Sky strip at the left edge in widescreen (feat/nfs1-ws-b)

Cause: the sky (0x43b298) is a ring of 16 panels (22.5 degrees each; the points stored twice, 32 entries) drawn as
quads from the panel 3 1/8 left of the camera's heading on, 7 of them (the sky object's +0x20). That covers 4:3; at
16:10 and 16:9 the screen's left edge lies past the first panel (2x 16:9: panel's left edge at x 203), so a strip of
the sky there was never drawn: stale pixels on the CPU path, the GPU's last picture (the GPU vs CPU differences at the
left edge noted in 16:10's evidence), and the "sliver under the tilted leftmost panel" when the camera rolls.
Found with the big picture pre-filled with two marker colours (pixels that differ between the two runs were not drawn)
and a log of each panel's corners. Fix: `hooks.txt` starts the window one panel further left (0x43b2b3, 0x320000 ->
0x420000) and `f_0043b298` draws one panel more, so the right side is the same.
Evidence: marker test, 2x 16:9 chase: 33,000-64,000 undrawn pixels at steps 375-450 before, none after; same-frame GPU vs
CPU now 0 px at 1x 16:9 chase and 2x 16:10 bumper at those steps (before: 200-860 px); 2x 4:3 picture identical to the
build without it (5 steps).

### View distance (feat/nfs1-ws-b)

The game draws the track [0x504220] slices ahead (a slice is 4 track nodes): 28 at most (the race start sets it from the
game's detail option; F3 cycles 28 / 14 / 9). A community DOS patch (sebauer/nfsse-enhanced, ideas only) uses 44. In
NFS_WIN.EXE the limits were found by reading the code; `hooks.txt` raises the most to 44 and moves what grows with it:
- the four track vertex arrays (515 vertices each, no bound check: 0x50503c, 0x506860, 0x508084, 0x510764) to
  0x18080000-0x18098000 (2048 vertices);
- the scenery arrays (0x4fd134, 0x4ffb64, 0x502594, 0x50bae4) to 0x180a0000-0x180d0000 and the scenery limit 180 -> 440
  (0x44a808; past it the game drops all scenery for the frame);
- the road-detail table (0x4bba64, 32 dwords a road class, distances 0-27 filled) to 0x18060000 with 64 a class and the
  texture level by distance (0x4c2f20, 32 bytes) to 0x18070000; `distance.c` fills both, distances past 27 taking 27's;
- the slice streaming window (0x43e5c4: slices unpacked 30 ahead of the camera into a ring of 64) to 46. Without it the
  slices past 30 were stale: at step ~1050 a far guardrail came out as giant strips across the sky.
Overlay row Graphics > View distance: Original (default; `f_0043f540` keeps 28 at most) or Long (44). Applies at the next
race or F3. Not raised: the detailed road (4 slices; its code assumes 11-vertex far slices), car LOD switch and the 35
nodes within which cars are drawn, the memory pool.
Evidence (Rusty Springs, 4x 16:9, Original 33 fps, same steps): Long draws far road and scenery Original leaves out (up to
6,558 px at 4x, e.g. a stretch of road behind a dune at step 550); 0 px elsewhere; no glitches in 27 steps 100-1400. Car
record and hash identical to 16:9's reference in both settings (14 checkpoints, 60 fps); 4x 16:9 60 fps GPU: median 59,
5% low 55 (Original 59 / 53.9 in the same session).

### Analog steering: 64 steps (not changed)

The stick's X is scaled into -35..35 (the calibration's 16.16 scales at 0x4fce94/0x4fce98), less a dead zone of 3, and
clamped to -32..31 (0x43d645-0x43d6a3), stored at 0x4fce54 and packed into the game's 16-bit input word for the step
(0x439206-0x439426: bits 0-5 steering, 6-11 throttle, 12+ buttons), which the simulation, replays and network play
read. Finer steering means a wider input word and a new reading of it in the simulation: a physics-path change, left
for the owner's decision.

### 16:9 cockpit dashboard

Cause: the cockpit's 2D (dash, pillars, mirror) is 640 wide and was centered; the 3D was drawn under the dash line to
fill the sides, and in the bottom corners the game's ground fill showed through (the orange blocks).
Fix (`render.c`, `compose_band`): in cockpit view (the 3D clip is the full 640 width and under 360 rows high) the 2D
rows below the top 26 HUD rows are mapped to the wide screen: the middle keeps 1:1, the outer 48 columns stretch to the
screen edges (`cockpit_column`). The 3D is no longer drawn under the dash. In chase view the HUD stays 4:3 and the band
below the 3D continues its edge column.
Evidence: cockpit 16:9 at 1x/2x: dash and pillars reach the edges, gauges, texts, mirror and map keep their shape, no
orange corners; chase view unchanged.

### Menu keys go through the next screen

Cause: a menu acts on the key down, and the next screen reads which keys are held when it opens. On 1996 PCs the next
screen took longer to load than a key press lasts; here it opens within milliseconds, so an ordinary press (about 100 ms,
keyboard or pad A/B/Start) was still held and acted again. Scripted: 20-60 ms taps stay on their screen, 100 ms goes
through.
Fix (`nfs1.c`, `nfs1_key`): Enter and Esc reach the game as 30 ms taps (key up sent 30 ms after the down, or at the
real key up if sooner; repeats ignored). Pad A, B and Start map to these keys, so they get the same tap. Other keys keep
their real length. `NFSPC_NO_TAP=1` turns it off.
Evidence: the menu script with 100 ms presses (keyboard, and pad-only: d-pad and A) reaches the race on the first try;
before, it opened Car Showcase. In the race: Esc pauses and Esc resumes; pad B pauses and Start resumes.

### Not changed

- Black after pause: about 1 s in the old and new build alike (the game reloads the race); not a regression.
- 33 fps at 1x 16:9 in the video: headless at the same setting gives 60 fps (1.79 pictures a step). The likely cause
  is CPU load while recording (blended pictures run only when two fit in a 30 ms step). Windowed not measured.
- Game's own options: Screen resolution (640 x 480 or 320 x 200), window size (F1), image quality (F2), view distance
  (F3), car detail, horizon (F4). The game has no higher resolution, so Race resolution stays an overlay row; it applies
  only at 640 x 480, so the two never scale twice. Adding real modes to the game's menu would need new menu art and
  strings: not done.
- Overlay defaults: windowed, 4:3, bilinear, vsync on, every effect off, colour Original; race 1x, 4:3, Original 33 fps.

### Frame rate (headless Release, M1 Pro, 2 runs in parallel, scripted race)

| Race setting | Pictures a step | fps | ms a picture |
|---|---|---|---|
| Original, 1x | 1 | 33 | 3.4 |
| 60, 1x 4:3 | 1.80 | 60 | 3.2 |
| 60, 1x 16:9 | 1.79 | 60 | 3.7-4.1 |
| 60, 2x 4:3 | 1.75-1.78 | 58-59 | 6.2-6.6 |
| 60, 2x 16:9 | 1.67-1.73 | 56-58 | 6.8-7.5 |
| 60, 3x 4:3 | 0-0.93 | 33 | 11.5-12 |
| 60, 4x (4:3 or 16:9) | 0 | 33 | 16-19 |
| 120, 1x | 3.33-3.45 | 111-115 | 3.0-3.2 |
| 120, 2x 16:9 | 1.83-2.36 | 61-79 | 7.4-8.1 |

60 fps holds at 1x (both aspects) and nearly at 2x; 3x and 4x stay at 33 (two pictures do not fit in a step).

### Simulation unchanged

`NFSPC_FPS60_SIMLOG=1` with the car driving (RT and RB shifts): car x/y/z/angle identical at every common 100th step
(13 checkpoints, about 1,300 steps) in Original 1x, Original 2x 16:9, 60 1x, 120 1x, 120 2x 16:9 and 60 4x 16:9. The
record hash differs only in the known words at +0x602/+0x60a.

Test note: `R<seconds>` steps follow the game's step counter, which stops while the game is paused: a key scheduled
after a pause never fires, and a pad button pressed at the moment of pausing stays held for the host (its release never
comes). Use launch times for keys that act on the pause menu.

## Race 3D on the GPU: feasibility (2026-12-08)

Verdict: possible, but it is a GPU rasterizer for the game's own draw routines (there is no 3D API to hook, unlike NFS II
SE's Glide). Built the same day (next section); measured on Rusty Springs, scripted race, headless, M1 Pro.

### What draws the race 3D

Everything is 8-bit palette indices drawn in painter's order (no depth buffer) into the current bitmap (descriptor
0x4c78b4). Four kinds of writers, found by skipping each in the big picture and looking at what is left:

| Kind | Routine | Notes |
|---|---|---|
| Polygon fillers | 0x486950 (span 0x4a02d8: colour 255 transparent), 0x487180 (span 0x4a070c: opaque) | 144 and 110 a frame. Arguments: shape header, texture, 4 screen points (x, y only); the texture steps are built inside the filler. Edge tables on the stack (768 rows), drawn in 512-row bands when taller (`render.c`, `banded`) |
| | 0x4aa600 (span 0x4ac280) | translucency: `dst = shade[dst]` where the texel is 254 (a 256-byte table at 0x4c6604; corrected 2026-12-08, first read as a 64K table), 255 transparent |
| | 0x48274c, 0x48434e, 0x484389 (n points; spans 0x49f13c, 0x4a0290, 0x484254) | flat; 0x49f13c shades the destination through the same table. 0 calls in this scene; 0x484389 also draws the opponent arrow and sky quads |
| Sprites | not identified yet | trees, billboards, fences: transparent scaled images drawn between the polygons in the world pass (0x44b510) |
| Horizon panorama | row copy 0x48cc49 (column table; shared with the 2D layers) | in the sky pass (0x43af80) |
| Sky and ground | 0x43af80 / 0x43b298 fills | in the sky pass |

Skipping only the polygon fillers still leaves the trees and billboards, so sprites interleave with polygons: a CPU
background with GPU polygons on top would draw them in the wrong order. All world-pass writers must go to the GPU in
submission order.

### Costs at 4x 4:3 (60 fps mode, `NFSPC_FPS60_TRACE=1`)

| Run | ms a picture | Pictures a step |
|---|---|---|
| As shipped | 13-18 | 0 (33 fps) |
| Both textured fillers skipped | 5.3-6.8 | 1.4-1.8 (about 60 fps) |
| Either filler skipped | 12-14 | 0 |
| 0x4a070c span loop skipped (fillers run) | 12.6-13.9 | 0-0.24 |
| Native 0x4a02d8 (a589737, byte-identical over 200,000 spans) | 12.5-14 | 0 |

The span loops are 1-3 ms; most of the fillers' cost is their lifted edge and row setup, repeated for each band. A
GPU path for the polygons (and the sprites drawn among them) would bring 4x to about 6 ms, enough for 60 fps. 1x and 2x
already reach 60 fps.

### Step plan

1. Take the host scene hook (`vkr_set_scene`, `host_count_frame`; from the NFS II SE branch). No change to
   `runtime/glide`.
2. Identify the sprite routine(s) of the world pass; for every writer record its arguments and decode them into
   screen points, texture rectangle and steps, transparency and table mode. Check each against the CPU result one
   polygon at a time (draw the decoded quad in C and compare bytes, as `NFSPC_SPAN_CHECK` does for spans).
3. Record the 3D pass as an ordered command list (sky/panorama rows as images, polygons as quads with affine
   texture coordinates, sprites as quads), texture pages uploaded by address and content hash. The CPU keeps drawing the
   1x picture as now (the 2D mask and the back buffer need it); the big picture is not drawn on the CPU.
4. GPU: R8 index target at the big size, draw in order with `noperspective` texture coordinates; transparent 255 by
   discard; the 64K table modes need the destination index (input attachment / framebuffer fetch). Palette resolve, then
   the 2D (rows that differ from the 1x 3D, as `compose_band` does) on top, handed to the scene hook.
5. Fallback switch (CPU path) for headless runs and `NFSPC_NFS1_CPU=1`; 60/120 fps works unchanged (each blended
   picture records its own list).
6. Verify: pictures against the CPU path at 1x (mean difference), fps at 1x-4x / 4:3 / 16:9, the car record identical
   (`NFSPC_FPS60_SIMLOG=1`).

## Race 3D on the GPU (2026-12-08, branch feature/nfs1-gpu)

The race's 3D pass is recorded as pixel rows in drawing order and drawn on the GPU at the race resolution; the 2D (dashboard,
mirror, texts) is drawn by the game at 1x as before and laid over it. Default: GPU. Overlay "Race drawing" = CPU,
`NFSPC_NFS1_CPU=1`, or a headless run use the CPU path (unchanged).

### How

- **Shared runtime** (5 new files, no existing runtime file changed): `runtime/host/rows_vk.cpp/.h` and shaders
  `rows.vert`, `rows.frag`, `rows_compose.frag`. An R8 index image at the race size; each row is a horizontal run with a
  mode: affine texels (opaque, colour 255 transparent, 254 = `shade[dst]`), literal bytes (opaque or keyed), one colour,
  or `shade[dst]` over the run. Rows that read the destination use an input attachment, with a barrier where needed.
  The compose pass palettes the index image and lays the 1x overlay on top (alpha 0 = the 3D picture), handed to the
  existing scene hook (`vkr_set_scene`). The first frame clears, later frames keep the old pixels (as the game's bitmap
  does: a crack between polygons shows the last frame there, not black). Three frame slots, the newest wins.
- **Capture** (`games/nfs1/gpu.c`, 467fbf0): between 0x43af80 (sky pass) and the end of 0x44b510 (world pass), only
  when the current bitmap is the big picture (`nfs1_gpu_here`). Writers: the textured quad fillers
  (0x487180, 0x486950, 0x4aa600; native row lists from 00625ba) as affine rows with textures copied once a frame; the
  span routines 0x4a070c/0x4a02d8, the column-table row copy 0x48cc49 and 0x48c89a as literal bytes; the rectangle fill
  0x4829b0 as one-colour rows (clipped like 0x496510); 0x49f13c as shade rows; the shape blit 0x496510 (sprites:
  trees, signs) drawn twice on a rectangle filled with 0 and with 255, the bytes equal both times recorded. Frames
  drawn only for timing (60/120 fps hidden frames) record nothing.
- **2D over 3D**: the back buffer's 3D area is set to one colour (the least used index of the last picture) before the
  game draws the 2D; cells that differ from it are the overlay. The opponent arrow is drawn at 1x over the 3D (its
  outline routine is not recorded).
- Test switches: `NFSPC_ROWS_CHECK=1` (canary: any byte written into the big picture outside the recorded rows is
  reported; 0 at 2x), `NFSPC_ROWS_CHECK=2` (every frame drawn both ways, so the GPU and CPU pictures of the same moment
  can be compared), `NFSPC_NFS1_SHOT=step,step:prefix` (shots at those steps; with `_CHECK=2` also `.cpu.ppm`),
  `NFSPC_ROWS_STATS=1`.

### Look: same-frame shots

`NFSPC_ROWS_CHECK=2`, shots at steps 70-2000, GPU picture against the CPU picture of the same frame: pixel-identical at
1x 16:9, 2x, 3x and 4x in 4:3 and 16:9, chase and cockpit view, tracks 0-3 (desert, alpine, city, autumn). Exception:
2-12 pixels at step 70 (the first frames' cracks show different older pixels; gone later).
Installed-app check after the merge: a diagonal line of 49 pixels, one per row, at the lower edge of the
player's car in chase view at 4x 16:9. The game reads a texel or so outside a texture at a quad's edge and draws what
is there; the GPU clamped to the texture. Fix: such a row gets its own copy of exactly the bytes it reads. After it the
chase, cockpit and bumper views at 4x 16:9 and 24 shots over 4 tracks and 2x-4x are pixel-identical, including step 70
(those crack pixels were the same edge reads). 1x 4:3 always uses the CPU
path (nothing to scale).

### Frame rate (windowed, M1 Pro, 80 s scripted race on Rusty Springs, machine otherwise idle; fps median / 5% low)

| Setting | GPU | CPU |
|---|---|---|
| Original, 4x 4:3 / 16:9 | 33.5 / 31.5, 33.5 / 32.0 | 33.5 / 31.9, 33.5 / 31.6 |
| 60, 1x 16:9 | 60.0 / 59.0 | 60.0 / 59.0 |
| 60, 2x 4:3 / 16:9 | 60.0 / 58.9, 59.9 / 59.0 | 60.0 / 58.0, 60.0 / 58.9 |
| 60, 3x 4:3 / 16:9 | 60.0 / 59.0, 60.0 / 57.9 | 60.0 / 57.1, 59.9 / 58.0 |
| 60, 4x 4:3 / 16:9 | 60.0 / 58.0, 60.0 / 57.9 | 59.1 / 57.0, 53.1 / 33.4 |
| 120, 2x 16:9 | 118.0 / 114.2 | 111.1 / 102.0 |
| 120, 4x 4:3 / 16:9 | 100.2 / 97.8, 98.4 / 89.9 | 66.9 / 64.9, 64.9 / 33.5 |

The GPU path holds 60 fps at 4x in both aspects (1.80 blended pictures a step) and reaches about 100 fps at 4x in the
120 fps mode. Recording costs about 0.07 ms a frame (10-18k rows, 0.8-1 MB a frame at 2x).
The overlay row switches live: `NFSPC_TEST_SET=@40:race_drawing=cpu` at 4x 16:9 60 fps went from 59-61 fps (GPU) to
44-55 fps (CPU) mid-race.

### Simulation unchanged

Car record hash (`NFSPC_FPS60_SIMLOG=1`, 0x800 bytes at 0x203362d0, every 100th step, 14 checkpoints) identical GPU vs
CPU in all 12 settings above, and across scales and frame rates within an aspect (16:9 differs from 4:3 only in the
known word at +0x394).

### Bug found on the way: a fake byte-shifted field

At 60/120 fps the GPU path stopped in about half the runs at step 666-670 (Rusty Springs, car scraping a wall): the
speedometer (0x41ee8c) split the car's speed (+0x68) into digits, a digit came out negative, the shape table gave an
empty shape and 0x4970a4 called the game's fatal error routine, which waits for the timer while blended pictures hold
the callbacks. The speed held garbage because the second blend pass (misaligned fields) took a "field" at +0x69 across
two real fields, the speed and the previous speed (+0x6c), when the first pass had left the aligned speed word out
(it wants two smooth steps in a row). The CPU path has the same logic but never showed it in 26 runs
(which words the first pass takes depends on which steps got a blend list, so on timing; why the CPU path escaped is
not proven). Fix: no misaligned field where either aligned word under it is smooth on its own. After it, 5 of 5
2x 60 fps runs and all 12 settings above finished; the speed was never garbage. `NFSPC_FPS60_SIMLOG_EVERY=n` logs every
n steps. A transient difference at step 794 in a word at +0x35c (low bytes) appears in both paths between runs: a field
the drawing writes, not the simulation.

### Shared runtime change and the other games

The only shared change is the 5 new files in `runtime/host` and `shaders`, the shader list and `pc_runtime` sources
in CMakeLists. NFS II SE and NFS III built from this branch and from the base without it (both lifted fresh): headless 1x 4:3 car
logs identical (NFS II 16 lines, NFS III 31), and a windowed scripted race at their default settings gives the same
fps (NFS II 59.6 median / 57.6 low against 59.6 / 57.3; NFS III 63.8 / 62.9 against 63.7 / 63.1), 0 errors.

### Not done / not verified

- A person playing on a 120 Hz display; every track at every setting (4 tracks checked for the look, 1 for fps).
- Split screen (not in this build).

## Remaster rows (shared runtime, 2026-12-08)

Details and proofs: [remaster-runtime.md](remaster-runtime.md). Controls remap and pad hot-unplug work as in the other games (the input the game receives is the same with a remap,
and a pulled pad reads as a pad at rest). The game drives no force feedback, so Vibration has nothing to do. The FPS
counter sits under the game's top bar (`host_set_fps_spot`). Skip Intro Movies has no hook: TITLE.TGV is the game's CD
check and a missing EA.TGV stops it, so skipping needs a code hook on the movie call. Not verified: car logs under load
(two runs of one binary diverge after the first input).
