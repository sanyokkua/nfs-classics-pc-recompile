# Game notes: Need for Speed II: Special Edition (Windows PC)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs2.md), the research before it:
[RESEARCH-nfs2.md](../RESEARCH-nfs2.md). Every address is for the program in the table of supported discs.

The game installs, races and saves. What is open: [the log, section 11](../PORTING-nfs2.md).

## The game

| | |
|---|---|
| Developer, publisher | EA Seattle; Electronic Arts ([source](https://en.wikipedia.org/wiki/Need_for_Speed_II)) |
| Year | 1997 |
| Engine | EA's own (porting kit: `docs/engines/ea-seattle-nfs2.md`) |
| Original picture and speed | 640 x 480 through 3Dfx Glide. A race runs 32.5 steps a second; positions move in half steps, so 65 different pictures a second (median 63.9 measured) |
| Files on the disc | `NFS2SEA.EXE`, `EACSND.DLL`; `FEDATA/`, `GAMEDATA/` |

## Supported discs

| Version | Installer | Program | SHA-1 of the program |
|---|---|---|---|
| CD-ROM, 3Dfx build | accepted | `NFS2SEA.EXE` | `b71687d01966171bcdd5d653a9beaaf028fc1e2d` |
| Another known build (no intro movie) | accepted | `nfs2sea.exe` | `e7e03d8a945607fe825dff3a4571d91100ac3247` |
| Software-rendering build `NFS2SEN.EXE` | refused | | |

`EACSND.DLL`: SHA-1 `1d46eac05c8a474d40b3d2db3c60852e45432f29`. The installer knows the game by these sums (`games/nfs2/game.json`).

## What is special in this game

- **Install file.** The game reads `install.win`: the language, the install type and the data folders.
- **Controls.** The port gives a pad a layout on the first run: A is the handbrake, a left stick press the horn.
- **Race keys.** The game's race keys (rain, car detail, view distance, horizon, HUD, mirror, music, effects, brightness) are rows under Tweaks. They show the game's own values and press its keys; nothing of them is in `settings.ini`.
- **Cut-outs.** Trees and fences use a colour key and the alpha test; Cut-out Edges filters both.
- **Far terrain** missing at the side comes from the game's own View Distance (F3).

## Traps

| What happens | Why | What to do |
|---|---|---|
| Menus and the pause screen draw hundreds of pictures a second | the game loop draws as fast as it can outside races | hold them to 60 a second (`glide_pace`) |
| Two runs of one scripted race differ | the race loop catches up with a timer: steps and half-steps come in another order when it is late | `NFSPC_TEST_LOCKSTEP=1`: the pictures move the race's clock |
| "MOVIE FILE NOT FOUND", the game ends | the intro's file was refused, as Skip Logo Movies does in other games | skip it at the movie player (`0x422830`) |

## Addresses and hooks

The full list is `games/nfs2/hooks.txt`.

| What | Address | How we know |
|---|---|---|
| Race loop | `0x470070` | read in the code |
| One race picture | `0x46dc90` | read in the code |
| Projection, clip rectangle | `0x431e20`, `0x431f50` | read in the code |
| 130 Hz timer callback; its counts (130, 65, 32.5 a second) | `0x451d00`; `0x50fc24`, `0x50fc28`, `0x50fc2c` | read in the code |
| The tick thread: controls of a tick, then the race's input record | `0x451d5a`: `0x45a060`, `0x459fe0` | read in the code |
| Ticks given, steps done; half-steps wanted, done | `0x51080c`, `0x53ed1c`; `0x53ed00`, `0x53ed04` | read in the code |
| Movie player | `0x422830` | read in the code |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| The pause's camera turned too fast | the paused race draws as fast as it can, and the camera turns 2.1 degrees a picture | the pause draws at most 60 pictures a second | [section 4](../PORTING-nfs2.md) |
| Moving down a menu with the d-pad entered sub-menus | the menus take a held joystick button as select, and the d-pad was also reported as buttons | the d-pad is the hat and the arrow keys only | [section 2](../PORTING-nfs2.md) |
| Pause menu texts and tyre smoke missing with Cut-out Edges on Smooth | half transparent draws were cut as holes | Smooth cuts only where the alpha test cuts holes | [section 3](../PORTING-nfs2.md) |

Open: the step-by-step car records with changed race rows have not been compared.
