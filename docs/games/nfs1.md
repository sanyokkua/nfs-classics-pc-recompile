# Game notes: The Need for Speed: Special Edition (Windows PC)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs1.md), the research before it:
[RESEARCH-nfs1.md](../RESEARCH-nfs1.md). Every address is for the program in the table of supported discs.

## The game

| | |
|---|---|
| Developer, publisher | EA Canada, EA Seattle; Electronic Arts ([source](https://en.wikipedia.org/wiki/The_Need_for_Speed)) |
| Year | 1996 (the program is dated 1996-06-17) |
| Engine | EA's own, one code base with the DOS build; Watcom compiler, whole-number and fixed-point race code |
| Original picture and speed | 640 x 480 or 320 x 200 in 8-bit color, drawn by the program itself (no 3D card). A race runs 33.3 steps a second and draws one picture for each |
| Files on the disc | `NFS_WIN.EXE`; `FRONTEND/`, `GAMEDATA/`, `SIMDATA/`; movies `.TGV`, pictures `.QFS`/`.FSH`, sounds `.BNK` |
| Windows parts it uses | DirectDraw (2D), `waveOut` and DirectSound, WinMM joystick and timers |

## Supported discs

| Version | Works | Program | SHA-1 of the program |
|---|---|---|---|
| Special Edition CD-ROM, Windows build | yes | `NFS_WIN.EXE`, 1,069,056 bytes | `1f35bdd742c12a9ce725e98f6a82217f76ed017e` |
| Folders with only `NFS_DOS.EXE` or `NFS.EXE` (the DOS build) | no, refused with a message | | |

The installer knows the game by the SHA-1 of `NFS_WIN.EXE` at the top of the disc image or folder (`games/nfs1/game.json`).

## What is special in this game

- **No 3D card.** The other four games draw with 3Dfx Glide; this one fills its polygons itself, in painter's order, into an 8-bit bitmap.
  The port records every row the game would write and draws them on the GPU at 1 to 4 times the size. The 2D (dashboard, mirror, texts,
  map) is drawn by the game at its own size and laid over the 3D.
- **Clock.** A step every 3 ticks of a 100 Hz timer. The step counter is at `0x4c5590`. The timer is a one-shot that the game sets again
  inside its callback: the new delay must count from the time it was due, else a race runs 11 % slow.
- **Pictures a second.** Original draws one picture a step (33.5 measured). **Frame Rate** 60 and 120 (experimental) draw 2 or 4 pictures for each step (66.7 and 133.3 a second; 60 measured at 66.9), with the cars and the camera placed between two steps.
- **Wide picture.** More is seen at the sides, the height stays. The HUD pieces go to the screen's edges. In the cockpit the outer 48 columns
  of the dashboard are stretched; in the map's rows only the last 6 columns, right of the map.
- **Saves and setup.** At its first start the port writes what the game's installer wrote: `paths.dat`, `nfs.cfg`, and the joystick's
  calibration in `gamedata\config\joystick.cfg`. Without that calibration the game ignores a controller.
- **`simdata` is read-only**, as on the CD (`game_cd_dirs`). Keep it so: writing there changes how the car drives.
- **Tested.** In one test race the simulation and the race picture equal 0.1.2's
  ([the log](../PORTING-nfs1.md#same-race-as-012)). Most tracks and cars, a tournament to its end and two players are not tested.
- **Vibration** does nothing: the game drives only the old `iforce.dll`.

- **When it saves.** `config.dat` (cars, options) is written by `0x42a504`: when the player leaves through the game's Exit or changes options. Quitting
  with Cmd+Q can lose the changes since then.

## Traps

| What happens | Why | What to do |
|---|---|---|
| Two runs of one scripted race differ | The pad is read once a picture, so on a busy Mac a changing input reaches another step | Compare with constant input, held from race time 0.1 s; log every step (`NFSPC_FPS60_SIMLOG_EVERY=1`) |
| The car's record differs between two equal runs, for example at `+0x340`, `+0x394`, `+0x602`, `+0x60a` | The drawing writes these words | Compare position, matrix and speeds (`+0` to `+0x100`) |
| A key planned for after a pause never comes | `R<seconds>` counts the game's steps, which stop in the pause | Use times since the start for keys in the pause menu |
| A menu opens the screen behind the next one | The next screen opens in milliseconds while the key is still held | Enter and Esc reach the game as short taps, which stay down until a race or a menu has read them (`nfs1_key`, hooks at `0x4557f4` and `0x464bd0`) |
| Esc does nothing just after a pause | The game's own rule: 180 race ticks must pass after a resume (`0x513e54`, `0x513e70`), about 3 s | Wait in scripts; the port leaves the rule alone |
| Holes or old pixels in a big picture | Limits made for 640 x 480 drop whole polygons without a word | Fill the bitmap with a marker color first and look for what is left |
| The game's error routine waits for ever in a picture between steps | It waits for a timer that is held while such a picture is drawn | No value the simulation reads may be made up; poses only |

## Addresses and hooks

How we know: read in the code and seen in runs. The full list, with every changed number, is `games/nfs1/hooks.txt`.

| What | Address | Used for |
|---|---|---|
| Main loop: the steps that are due, then one picture | `0x455e8a` | 60 and 120 |
| One simulation step | `0x45597c` | the step log |
| One race picture | `0x44cc74` | size, wide picture, 60 and 120 |
| Select the camera; the camera's set-up; camera records | `0x40586c`, `0x405154`, `0x4b7080` | size, wide picture |
| Sky and horizon; the sky's 16 panels; the world | `0x43af80`, `0x43b298`, `0x44b510` | first and last 3D drawing of a picture |
| Polygon fillers with texture | `0x487180`, `0x486950`, `0x4aa600` | rows on the GPU |
| Fillers of one color, shadows, rectangles, sprites | `0x48274c`, `0x48434e`, `0x484389`, `0x49f13c`, `0x4829b0`, `0x496510` | rows on the GPU |
| Texture rows; row copies through a column table | `0x4a070c`, `0x4a02d8`, `0x48cc49`, `0x48c89a` | own C with the same bytes |
| Scenery test at the picture's sides | `0x44a450` | size, wide picture |
| Track slices in view | `0x43f540`, count at `0x504220` | View distance |
| Unpacks one track slice | `0x43e244`, slice count at `[0x5041fc]` + 6 | the end of an open road |
| Cars: count and table | `0x509e14`, `0x509e1c` | poses, the step log |
| The view: position, matrices, heading | `0x511fe0` | poses |
| Sound streams' service | `0x4640d0` | once a step, not in pictures between |
| Cars' bodies; the own car in the cockpit | `0x45a724`, `0x45a768` | the check of a picture between steps |
| Race keys; the menus' key routine | `0x4557f4`, `0x464bd0` | Enter and Esc taps |
| Arrow over an opponent | `0x459064` | drawn at 1x |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Races 11 % slow | the one-shot timer counted from a late callback | counts from its due time | [step clock](../PORTING-nfs1.md#race-step-clock) |
| A menu opened the screen behind the next one | the next screen read the key still held | Enter and Esc reach the game as short taps | [input](../PORTING-nfs1.md#a-menu-opens-the-screen-behind-the-next-one) |
| Presses of Esc were lost in slow races | a picture could miss the whole tap | the tap waits until it is read | [Esc](../PORTING-nfs1.md#lost-presses-of-esc) |
| A dead controller | no calibration, keyboard chosen in `config.dat` | the port writes both | [controller](../PORTING-nfs1.md#controller) |
| Parts of the sky missing or old at 2x to 4x | limits for a 640 wide picture | limits and tables enlarged | [sky](../PORTING-nfs1.md#sky-dropped-in-the-big-picture) |
| A strip without sky at the left edge | 7 sky panels cover only 4:3 | one panel more | [sky strip](../PORTING-nfs1.md#sky-strip-at-the-left-edge-in-widescreen) |
| Scenery at the right vanished early | the side test used the small picture's limits | limits follow the size | [scenery](../PORTING-nfs1.md#scenery-at-the-right-vanished-early-at-2x-to-4x) |
| Steering wheel stretched in the cockpit | the stretched columns reached the wheel | only columns right of the map stretch | [HUD](../PORTING-nfs1.md#widescreen-hud) |
| Six start lights instead of five | the wide HUD cut them | the lights have a layout of their own | [HUD](../PORTING-nfs1.md#widescreen-hud) |
| A car vanished or jumped at 60 and 120 | single memory words were blended | whole poses, with a check of each picture | [60 / 120](../PORTING-nfs1.md#60-and-120-fps) |
| The game stopped at the finish of City, Coastal and Alpine | the longer look-ahead of View Distance asked for track behind the road's end | slices past the end are not loaded and not drawn | [finish](../PORTING-nfs1.md#stop-at-the-finish-of-an-open-road) |

Open: [known issues](../troubleshooting.md#known-issues) (streaks after a camera change, uneven 60 and 120, the intro cannot be skipped).
