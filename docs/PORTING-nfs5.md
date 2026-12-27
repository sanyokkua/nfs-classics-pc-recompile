# Need for Speed: Porsche Unleashed (PC): port log

The 3Dfx path of the game (EA's THRASH renderer `voodoo2z.dll` over Glide 3) as a native Mac app by static recompilation,
on the porting kit's translator and PC layer, with Glide drawn by Metal (on the CPU in runs without a window). This log
holds each problem, its cause, the fix and the evidence. Measured on an M1 Pro; unverified items say so. Research:
[RESEARCH-nfs5.md](RESEARCH-nfs5.md) (identity, hashes, engine, references, decision).

## Sources

| What | Where |
|---|---|
| Translator | `tools/recomp/pe.py`, `x86scan.py`, `x86lift.py` |
| Runtime | `engine/pc/` (`x86`, `win32`, `glide`, `host`), `overlay/` (settings menu) |
| Game | `games/nfs5/`: `nfs5.c`, `render.c`, `padsetup.c`, `simtest.c`, `hooks.txt`, `addr.h`, `glide_settings.h`, `game.json` |

`engine/pc/`, `tools/recomp/` and `overlay/` are shared code of the porting kit (`kit.lock`).

## 1. The accepted program

| Build | Executable (SHA-1) | How | Hooks |
|---|---|---|---|
| 3.5 | `Porsche.exe` `2dc8a38aae19bf485deeb93ff72682466c655464` | lifted as it is | `games/nfs5/hooks.txt` |

The renderer `Drivers\voodoo2z.dll` (SHA-1 `1d318694185b7b8eec6bec1741268a2b8678f7bc`) is lifted as a module at
0x10a00000. Any other `Porsche.exe` is refused (exit 5, the message names the SHA-1 found). `game_setup` sets the
registry values `Thrash Driver` (`voodoo2`), `Install Dir` (`C:\NFS`) and `CD Drive` (`D:\`).

## 2. Boot and Windows calls

| Symptom | Cause | Fix |
|---|---|---|
| jump tables of MSVC 6 `memcpy` not found | `jmp [ecx*4 + table - 4]` (index 1..3) and `jmp [ecx*4 + end]` with ecx -4..-1 | `x86scan.py` reads both forms |
| updater, voice capture, `gimme.dll` | `mrbupd.dll` calls, `dsound.dll` #6, `gimme.dll!ConvertFile` | `engine/pc/win32/stubs.c`: no update, no capture device, not converted |
| saved profiles not listed | `FindFirstFileA` saw only the save folder | it lists the save folder and the same folder in the game folder |
| functions reached only through vtables are not found | their body holds an assert's `int3`, so the scan rejects the pointer-only seed | `seed` lines in `hooks.txt` |
| `fxam` at 0x5a4d44 on the way into a race | x87 classify was not translated | the translator and `x87.h` |
| `lock` prefix on read-modify-write instructions | one guest thread runs at a time | the translator drops the prefix |

## 3. Menus

- The menus are worked with the mouse (hover and click; `.lay` layouts); keys type names. Test aid: `NFSPC_KEYS` steps
  `t:m:x:y:button:down` click at 640x480 coordinates.
- Popups (create player, name entry) were invisible. Cause: they are drawn at 16-bit depth 65536 with LEQUAL against the
  65535 clear; a Voodoo clamps the iterated z to 0..65535 before and after the depth bias (MAME does the same). Fix: the
  same clamp in `glide_raster.c` and `glide_metal.mm`.
- The window got none of the activation messages Windows sends for a shown window. Fix: `user32.c` posts
  `WM_ACTIVATEAPP`, `WM_ACTIVATE`, `WM_SETFOCUS` once, at `ShowWindow` or at `CreateWindowExA` with `WS_VISIBLE`.
- The intro movies are `earts-av.mad` and `inPC-av.mad`; the Skip Logo Movies row leaves them out (`nfs5.c`).

## 4. How a race runs, and the determinism gate

- The world tick 0x4a45d0 runs on the game's timer thread (0x565270), 128 times a second (two races with Metal: 2,560 ticks
  in 20 s). Each tick advances the clocks at 0x6559e8 ([+0]
  each tick, [+4] every 2nd, [+8] every 4th); every 4th tick samples the controls (0x413800, into the ring at 0x5e99dc,
  count at 0x5cc818). Each race frame (loop at 0x41540e) runs the steps 0x414ff0 up to twice the samples (target at
  0x606a9c; 0x606ac4 counts the steps from the race's load), so 64 steps a second, and then draws one picture. The race function is 0x4152e0.
- So how many steps a frame runs, and after which step a picture is drawn, follow the host's timing, as on Windows. The
  steps themselves only see the samples.
- Randomness: `srand(time)` at 0x418100 (time from `GetLocalTime`); `GetTickCount` is read at 0x4ae723, 0x4ae746 and
  0x48fd97 (opponents). The set-up also uses the C library's `rand` (0x5a17c9, per thread), for example the opponents'
  liveries (`rand() % 8` at 0x4eedb1); its state depends on how many menu particles were drawn before.

The gate is a test mode (`simtest.c`); it changes nothing in a normal run.

| Switch | Does |
|---|---|
| `NFSPC_TEST_LOCKSTEP=<n>` | the timer thread runs n ticks per race frame, at the frame's top (0x4b0fa0 called from 0x41540e), while the frame waits. At the race's start the clocks first run on to the tick before a sample (clock modulo 4 = 3) |
| `NFSPC_TEST_SEED=<n>` | from the race's first car set-up (0x4eeda0) to the race load's `srand` (return 0x418105), `rand()` gives the MSVC sequence from seed n |
| `NFSPC_SIMLOG=1` (`2`: every tick and frame) | every 64th tick: an FNV-1a hash of each car's position (+0x330) and orientation (+0x364) through the car table 0x628cdc (records of 0x1244 bytes; 5 cars in a quick race), or of `NFSPC_SIMLOG_RANGE` |
| `NFSPC_TEST_FREEZE=<tick>` | the timer thread stops at that tick: a still race picture |
| `NFSPC_TEST_DUMP=<file>`, `NFSPC_TEST_DUMP_TICKS` | the data section at tick 128, or data and heap at the listed ticks |
| `NFSPC_TEST_WATCH=<car>` | the camera goes along with that car, so a picture can be taken anywhere on a track |
| `NFSPC_SHOT_AT=R<seconds>`, `NFSPC_KEYS` with `R<seconds>` | pictures and keys at R seconds of 64 ticks, which are half a second of the race each; the race waits for a picture |
| `NFSPC_TEST_CLOCK=<unix seconds>`, `NFSPC_TEST_TICK_CALLERS=<hex return addresses>` | a fixed `GetLocalTime`; a fixed `GetTickCount` for those callers |

With `NFSPC_TEST_LOCKSTEP=4 NFSPC_TEST_SEED=1` and a freeze at tick 1,700, 5 pairs of scripted quick races gave the same
hashes at every logged tick and the same frozen picture (0 of 2,764,800 pixel values differ). Lesson: a data range is
not a usable hash (0x614000-0x618000 differed between runs with equal pictures); hash the cars.

## 5. Picture size and shape

- Resolution Scale 1-4x of 640 x 480 (default 3x) and Aspect Ratio 4:3 / 16:10 / 16:9 (default 16:9): `render.c`.
- Hor+ through the camera perspective (0x5391b0): the x scale is divided by the widening, the horizontal visibility plane
  is opened, and the Glide layer stretches perspective vertices back about the game's centre (`glide_set_x_scale`). At
  16:9 there is more road at the sides and the same vertical view; HUD and menus stay in the middle 640 x 480; the
  rear-view mirror stays centred and filled. The game's own screen size 1024 x 768 works (HUD drawn smaller).
- The game's Options > Graphics > wide screen is a letterbox (640 x 336 view). With a wide Aspect Ratio it drew bars and a
  second set of gauges at the sides. Fix: its flag 0x657d5c is held at 0 from the race set-up (0x413cf0) on while the
  aspect is not 4:3. The flag was found by dumping the data section at race tick 128 with the option off and on.
- A race on a screen size wider than 1024 quit at its start. Cause: the Glide layer's linear frame buffer was a fixed
  2048 bytes x 1024 rows; at 1600 x 1200 a row is 3200 bytes and there are 1200 rows. Fix (`glide.c`): the stride is 2048
  bytes up to 1024 pixels wide, else 4096, with at least 1024 rows, sized again when the game opens a larger mode.
  Lesson: size guest buffers by the mode the game opens.
- Test switches: `NFSPC_SCALE`, `NFSPC_WIDE` (0: 4:3, 1: 16:9, 2: 16:10), `NFSPC_RENDER_TRACE`.

## 6. The details of a new player

- **Cause.** The game picks the details from its idea of the processor. It looks for CPUID by flipping bit 21 of the
  flags, the lifted code drops that bit, and a slow timing loop gave the lowest class: view distance 0 of 3, sky 1, all
  others 0.
- **Fix.** `padsetup.c` answers the game's five questions (0x44e370, 0x44e410, 0x44e480, 0x44e5f0, 0x44e670) with the
  highest values. A loaded player whose six values are exactly the old answers is raised once, through the game's own
  variables, when its save loads; `player/details_raised.txt` notes it.
- **Evidence.** A player with the low values (car chrome, car detail, sky, effects, textures, view distance:
  0, 0, 1, 0, 0, 0) was raised to 2, 2, 2, 3, 2, 3 in the save the game then wrote. A player made now has these values
  from the start. 9,500 ticks of one race with the camera on an opponent: the cars are equal at every tick at 4:3 and 16:10.
- **Picture.** The coast, 16 moments, view distance 0 against 3 at the same steps: at 0 the hills ahead end in a straight
  cut at three moments (race clock 0:41, 1:01, 1:02); at 3 they are whole, at 4:3 and 16:10. The forest of large squares
  came from the low textures: at the highest it is gone, with Cut-out Edges off and on.
- **Tried and left out:** the list of scenery (0x47f210) made as wide as the 16:10 picture. At view distance 3 no pixel
  changed by more than 24 of 255; at 0, 26 pixels in 2 of 16 pictures, none at the sides.
- **Texture memory.** At the highest details the game loaded up to 13,317 textures in 2 s again and again, because the
  port told it of 4 MB. Now 16 MB (`glide_texture_memory`, `nfs5.c`): at most 27 in 2 s. 9,500 ticks equal; 14 of 16
  pictures equal, two differ in 22 pixels at most, by 3 of 255.

## 7. Speed

- **Picture rate.** The game draws the race again as often as it can between two steps; the picture rate is not capped.
  A scripted race at 4x: median 86 pictures a second (154 readings, one run).
- **Drawing settings.** `glide_settings.h` lists 108 Glide settings the game draws with. Metal gets a pipeline for each
  before the menu, about four times cheaper a pixel than the general function. A setting that is not listed is drawn right
  but slower, and the log names it ("not in the game's list"): add it there. The list comes from drives on four tracks
  (Côte d'Azur, Pyrénées, Normandie, Monte Carlo Circuit 3); the race's textured surfaces (`..823423`) are in it with all
  four clamp modes, for other tracks. The pipelines take 0.8 s at the first start, later 0.01 s.
- **Highest against lowest details** (measured before the list, not repeated): along the coast at 4x 16:10, full screen,
  16x anisotropic filtering, smooth cut-outs, FXAA, Sharpening and Bloom High: median 74.7 pictures a second with low
  details (lowest 66.0), 69.1 with the highest (lowest 58.7; 2 of 266 readings under 60).

## 8. Sound

The game has its own mixer thread (0x58f880). It streams into one looping DirectSound buffer (51200 bytes, 32 kHz stereo
16-bit, 400 ms; 25600 bytes at 16 kHz while the front end loads). Its loop: enter critical section 0x6b1800, fill
(0x58f8f0), leave, `Sleep` the milliseconds in byte 0x6b48e1 (8 at 32 kHz, 50 at 16 kHz). The fill reads only the write
cursor (`GetCurrentPosition`) and writes from its last end to the write cursor plus dword 0x6ad790 (5 ms), in blocks of
1280 bytes.

| Symptom | Cause | Fix | Evidence |
|---|---|---|---|
| echo, pieces repeating | the port mixed 1024 frames (23 ms) at a time with the write cursor 10 ms ahead: one pull passed what the game had written, and the old lap of the ring played again | the host asks SDL for 256-frame periods (5.8 ms); the write cursor is one device period plus 15 ms ahead (`dsound.c`) | stale frames in menus and races: 536 to 2153 before, 0 after |
| menu clicks looping while the front end loads | the game sleeps 50 ms between fills and writes 5 ms past the write cursor | `dsound_fill_interval_ms`: the game's own sleep byte is added to the lead (`nfs5.c`), about 28 ms at 32 kHz and 70 ms at 16 kHz, at most half the buffer | 16 kHz phase: 4200 stale frames a second before, 0 after |
| a 400 ms loop through the race load and the pause menu | the game releases its DirectSound object to restart its sound at another rate, without releasing its looping buffer; the port kept playing it | the object's last `Release` stops its buffers, as on Windows (`dsound.c`) | before, one identical 400 ms block for 5 s and 13 s; after, silence, one buffer mixed |

Lessons: the write-cursor lead follows the game's own wait, not a fixed value; a headless run did not show the third loop,
a real-time windowed run did. Test aids: `NFSPC_AUDIO_LOG=1` (lead and stale frames; `2`: what the game wrote and every
buffer mixed), `NFSPC_WAV` (records before the volume), `NFSPC_WATCH=<hex address>`.

## 9. Intro movies

- The movies show 15 pictures a second (MAD frame time 0x42aaab/65536 = 66.7 ms). The game writes each picture into the
  front buffer through `grLfbLock` (a write lock, then a read lock), in two writes (even rows, then odd rows), and never
  swaps buffers, so the FPS counter does not count them.
- **Choppy picture, crackling sound.** Two causes. Each lock read the picture back from the GPU with the guest lock held,
  which starved the sound thread. And the movie loop and the sound thread share critical section 0x6b1800: the busy owner
  took it again before a waiter woke.
- **Fix.** `glide.c`: waits for the GPU drop the guest lock, and a lock skips the readback while the game's own LFB writes
  are all that changed the picture. `win9x_more.c`: `LeaveCriticalSection` hands a section to the waiting thread.
- **Lesson.** A blocking driver call must not hold the guest lock; hand a critical section to its waiter.
- With Metal the films play. Their pacing and sound are not measured again on it.

## 10. Controller

- The game reads the joystick only when the player's controls are on it. A player starts on the keyboard. In Options >
  Controllers, picking default controller Gamepad changes nothing by itself; "reset defaults" after it puts the joystick
  on every control. The player's save (`<slot><name>.sav`) holds the controls, and the game writes it when it quits
  through its own exit. An input variable's binding (+0x14) is kind 3 for a key, 1 for a joystick.
- **Pad layout** (`pad_profile`, `nfs5.c`), so the game's Gamepad defaults are a modern layout: the triggers are the
  joystick's Y axis (accelerate, brake), the left stick steers, A handbrake, X look behind, Back reset car, Y cameras,
  RB and LB shift. B and Start are Esc. The Controls page of the settings menu remaps them.
- **Set up once per player** (`padsetup.c`). A hook on the player's save load (0x4de9b0) notes the player. On the next
  front-end frame, if the game lists a joystick (0x51f050, 0x51f080) and accelerate is on a key, the port calls the
  game's "reset defaults" (0x51d1d0) for it and writes `<save name> pending` into `player/pad_switched.txt`. A hook on the
  save write (0x4deda0) turns it into `saved`. A pending player still on the keyboard is switched again; a saved one never,
  so Keyboard picked in Options stays. The default player `XXDefXX` is skipped.
- **Menus and pause.** The menus take only the mouse. `host_pad_pointer`: the left stick moves the pointer (full: across
  the screen in about a second), the d-pad at half that speed, A clicks. It is on outside a race and while a race stands
  still (step counter 0x606ac4 unchanged for 250 ms: pause menu, results).
- **Evidence** (test pad `NFSPC_PAD`): a fresh player is switched and the right trigger drives (about 100 km/h at 0:22);
  quit without the game's exit: switched again at the next start; after the game's exit: kept. A on "continue" opens the
  main menu and, in the pause menu, resumes the race. No pad: nothing changes. The car hashes did not change. A race was
  also played with a PS4 controller over Bluetooth.

## 11. Installer and the data on the CD

- The installer is the porting kit's; it copies the game with `mac/import_disc.py`, from a game folder (the game may be up
  to two levels down, for example `NFS_5/Game Files`) or a disc image.
- An installed game leaves three sets on the CD (`cd_data` in `game.json`): `FEData/Movies` (12 movies, 127 MB),
  `GameData/Music/ZZZYMUS.VIV` (112 MB) and `FEData/Chron` (182 Porsche Chronicle pictures, 27 MB).
- Without them every open fails and the game goes on: no intro movies, a black movie ring in the menu, no music, empty
  picture tiles in the Chronicle; a quick race loads and drives.
- If a disc image of the game lies in the chosen folder (or one folder below), the missing files are taken from it; only
  data, never its program. Else the installer's log names what is missing. `import_disc.py --cd <image>` does the same
  from any image and refuses another game's disc (exit 6) before anything is copied.
- Tests: `tests/import_disc_test.py`.

## 12. The proof against 0.1.2

- One driven race (gas, two bends each way, brake), 3,200 ticks, the hash of the cars at every tick: equal between 0.1.2
  (at its Original, 60 and 120 fps) and this code drawn by the CPU and by Metal. Drawn by the CPU, the race picture is the
  same as 0.1.2's.
- A save folder of 0.1.2 loads and races, all 3,200 ticks equal. A saved `race_fps` of 60 or 120 is ignored: with it the
  other settings are kept, and 3,200 ticks and 9 pictures equal a run without the file. Low details are raised once
  (section 6).
- Installed copy: the opening films play, the menu comes up, a race runs with the game folder's player, the game saves and
  ends; the second start loads that save and races again.

## Not verified / open

- Not checked: 16:9 against 0.1.2, pause, sound, the other menus and the settings rows on the current code; screen sizes
  wider than 1024 with Metal.
- Tracks that are locked in a new career were not driven: their drawing settings may be missing from the list.
- "Create player" failed ("there was an error trying to create that player") in a copy of an installed game folder that
  held players of its own; without its `SaveData` it worked, and the copy's players could be continued. Cause not found.
- A few of the race's steps a second were not shown on a 120 Hz screen (not measured again on 0.2.0). Cause: the game's 64
  steps, its own picture rate and the screen's 120 Hz do not line up, so the steps are unevenly spaced.
- A few ms of stale sound can play when the game's sound thread pauses at loads (40-80 ms).
- Two runs of one build can differ in 5 to 18 pixels around one place and in one more picture, by 1 of 255. The cause is
  not known; the steps of the race do not differ.
- The pad pointer was checked with the test pad only. A player set back to the keyboard by hand in the game's page was not
  tried (with a pad the page lists only Gamepad). A player still pending who picks Keyboard and closes without the game's
  exit is switched again.
- Sound, movies and pause-menu pad were checked windowed with the built-in output, not fullscreen on 120 Hz.
- After "continue" at the start there are about 3 s with no picture: the game's CPU benchmark (0x5560b0), as in the
  original. Where the time of a race picture goes, apart from the picture size, is not measured.
- Without a window the front end runs unthrottled (about 250 pictures a second).
