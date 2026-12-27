# Game notes: Need for Speed III: Hot Pursuit (Windows PC)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs3.md), the research before it:
[RESEARCH-nfs3.md](../RESEARCH-nfs3.md). Every address is for the program in the table of supported discs.

**Tested.** In the compared test races the simulation equals 0.1.2
([the log](../PORTING-nfs3.md#the-same-race-steps-as-012)); what was not checked is listed in the log.

## The game

| | |
|---|---|
| Developer, publisher | EA Seattle; Electronic Arts ([source](https://en.wikipedia.org/wiki/Need_for_Speed_III:_Hot_Pursuit)) |
| Year | 1998 |
| Engine | EA's own (porting kit: `docs/engines/ea-seattle-nfs2.md`) |
| Original picture and speed | 640 x 480 through 3Dfx Glide. A race runs 64 steps a second and draws one picture for each |
| Files on the disc | `NFS3.EXE`, `VOODOO2A.DLL` (renderer), `EACSND.DLL` (sound); `FEDATA/`, `GAMEDATA/` |

## Supported discs

| Version | Installer | Program | SHA-1 of the program |
|---|---|---|---|
| CD-ROM | accepted | `NFS3.EXE` | `87872783b8d09a27ae5a1b2a7de4f69b7fbb4a39` |
| Game folder with VEG's Modern Patch | accepted | `nfs3.exe` | `93d46b5561d30ff74243facd5a2a608dc7f3e7d9` |

The sums of the two libraries of each version are in `games/nfs3/game.json`.

## What is special in this game

- **Install file.** The CD version reads `install.win`; the Modern Patch reads `nfs3.ini` and has its own hook list (`hooks-modern-patch.txt`).
- **Libraries.** The renderer and the sound driver are translated too and loaded as modules.
- **Controls.** A is the handbrake, a left stick press the horn, a right stick press drops a spike strip, Back resets the car.
- **Wide Screen.** The game's own option is the 16:9 switch; the width (16:10 or 16:9) is in `wide_shape.ini` in the save folder.
- **View Distance** of the game defaults to Far on the CD: track shapes change a short way ahead. Full keeps full detail.
- **16:9 and 16:10.** The cockpit picture is stretched to the width; the top panels, mirror and standings stay in the 4:3 middle.

## Traps

| What happens | Why | What to do |
|---|---|---|
| "files are corrupted" at start | the game reads the version resource of its own program | the runtime serves it |
| No title movie | line 1 of `install.win` is "remote" | write "local" |
| Two runs of one scripted race differ | the race clock is a timer thread; the opponents are drawn from a tick count (`0x6fd3b4`); menus and effects share `rand()` | `NFSPC_TEST_LOCKSTEP=1` in both runs |
| A key script stops before the Main Menu | after the race type the game asks for the player's name | press Enter until the Main Menu stands; no button is lit there, so one Enter too many does nothing |
| A scripted click misses in the menus | the menu pointer is the game's own and moves relatively | arrow keys and Enter; wait for a color before the next key |
| A scripted key moves to another item in the pause menu | the pause menu also follows the mouse, and the window can open under the real pointer | keep the pointer away, or run again |

## Addresses and hooks

For `NFS3.EXE`. The full list is `games/nfs3/hooks.txt`.

| What | Address | How we know |
|---|---|---|
| Race loop, one race step | `0x4c4e40`, `0x4c48d0` | read in the code |
| One race picture | `0x4bc680` | read in the code |
| Projection, clip rectangle | `0x4bf260`, `0x4bf1b0` | read in the code |
| Timer callback (128 Hz) | `0x42dc60` | read in the code |
| Sampling of the controls (32 Hz, own thread) | `0x48f550` | read in the code |
| Split screen (1); night; weather | `0x6fd3b0`; `0x6fd4c8`; `0x6fd4cc` | read in the code; night and weather pick the horizon file (`0x478340`) |
| Settings block saved as `config.dat` (0x20f0 bytes, no checksum); the car in it | `0x6fbb40`; offset `0x177c` | a changed car was kept over a restart |
| Wide Screen flag | `0x6fbc4c` (`config.dat` offset `0x10c`) | switched in the game's menu and watched |
| Choice of the opponents; the tick count it uses | `0x474640`; `0x6fd3b4` | read in the code; fixed in the test race |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Map route left of the map box, needles off the dials in wide races | 2D drawing shifted with the 3D | those routines are not shifted | [the log](../PORTING-nfs3.md#169-and-1610-hor) |
| Blue side bars in 16:9 races | a game Screen Size above 640 x 480 | the game's list holds 640 x 480 only | [the log](../PORTING-nfs3.md#resolution) |
| Letterbox and blue bars with the game's Wide Screen | its own 640 x 320 view without sky | the flag drives the port's wide view | [the log](../PORTING-nfs3.md#the-games-wide-screen-is-the-169-switch) |
| Car stats in the right bar after a race | front-end panels past x 640 on a wide picture | wide only inside the race loop | [the log](../PORTING-nfs3.md#the-games-wide-screen-is-the-169-switch) |
| Modern Patch: no sky, smeared 16:9 | it picks detail and size by a CPU class | class 5 and 640 x 480 | [the log](../PORTING-nfs3.md#vegs-modern-patch-build) |

Open: the start-light bar sits a little left of the mirror in wide races.
