# Game notes: Need for Speed: High Stakes (Windows PC)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs4.md), the research before it:
[RESEARCH-nfs4.md](../RESEARCH-nfs4.md). Every address is for the program in the table of supported discs.

What is proven against 0.1.2 on Metal: section 11 of [the log](../PORTING-nfs4.md).

## The game

| | |
|---|---|
| Developer, publisher | EA Seattle; Electronic Arts ([source](https://en.wikipedia.org/wiki/Need_for_Speed:_High_Stakes)) |
| Year | 1999 |
| Engine | EA's own (porting kit: `docs/engines/ea-seattle-nfs2.md`) |
| Original picture and speed | 640 x 480 through 3Dfx Glide. 64 race steps a second, in pairs: the cars and camera move 32 times a second. A race draws 64 pictures a second or more |
| Files | `nfs4.exe`, `eacsnd.dll`, `drivers\glide3x\voodoo2a.dll`; `DATA/` |

## Supported discs

| Version | Installer | Program | SHA-1 of the program |
|---|---|---|---|
| Game folder with VEG's Modern Patch | accepted | `nfs4.exe` | `42de6dfda4a5f86d7b83474bb4f64af8fa5e1b98` |

The sums of the two libraries are in `games/nfs4/game.json`. Other versions are refused.

## What is special in this game

- **Addresses** are in `games/nfs4/addr.h`.
- **Controls.** A is the handbrake, a left stick press the horn, a right stick press the lights, Back resets the car.
- **Wide picture** is the game's own Wide Screen option, made to fill the width without black bars, in split screen too.
- **Screen Size** of the game stays at 640 x 480; Resolution Scale sets the real size.
- **Graphics details** of a new player are those of the fastest processor class; View Distance starts at Far, Full draws about 30 % more triangles.
- **Saves** are in `SaveData` (`config.dat`, 0x18a4 bytes, no checksum; the graphics block at offset 0x118, Wide Screen at 0x158).

## Traps

| What happens | Why | What to do |
|---|---|---|
| "files are corrupted" at start | registry values of the game's setup are missing | `nfs4.c` writes them |
| The game quits with Triple Buffer on | no video mode has 3 colour buffers | it is kept off |
| Two runs of one scripted race part | the race clock is a timer thread; the opponents come from `GetTickCount` | `NFSPC_TEST_LOCKSTEP=1` in both runs |
| Scripted menu taps land on the wrong screen | the menus run at the pace of the start-up | time them by frames (`F<n>`) |

## Addresses and hooks

The full list is `games/nfs4/hooks.txt`.

| What | Address | How we know |
|---|---|---|
| Race loop, one race step | `0x51c6d0`, `0x51bbe0` | read in the code |
| Race step counter; input tick (32 Hz) and its sampling | `0x853b5c`; `0x81a9b8`, `0x4df090` | read in the code |
| Cars (pointer list; 0xad4 bytes, position at +8) | `0x661a88` | read in the code |
| One race picture | `0x5113e0` | read in the code |
| Projection, clip rectangle, projection centre x | `0x453f10`, `0x453e60`, `0x680f98` | read in the code |
| 3D part of a view, HUD inside it | `0x510e30`, `0x4cf3c0` | read in the code |
| Wide Screen flag; split screen (1) | `0x7c3d5c`; `0x7c4bec` | read in the code |
| Graphics block; `config.dat` in memory; default graphics | `0x7c3d1c`; `0x7c3c04`; `0x4c2440` | read in the code |
| Race video mode; mode search | `0x487840`, `0x51a530` | read in the code |
| Default controls; player 1's 19 controls | `0x4e0360`; `0x7c4724` | read in the code |
| Random seed (`GetTickCount`) | `0x503ef0` | read in the code |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Second start quits silently | a stale last error at the single-instance check | `CreateMutexA` clears it | [section 1](../PORTING-nfs4.md#1-boot) |
| Race stays 4:3 with bars at a large Screen Size | the picture is built on 640 x 480 units | the race uses the 640 x 480 mode | [section 3](../PORTING-nfs4.md#3-resolution-and-screen-size-gamesnfs4renderc) |
| HUD panels or map out of place in wide races | the HUD was shifted with the 3D | drawn unshifted with the 4:3 centre | [section 4](../PORTING-nfs4.md#4-169-and-1610-in-races-gamesnfs4renderc) |
| Split screen or menus not using the wide picture | only a view at (0, 0) widened; the clip window of the start kept | every full-width view; the clip window is mapped again | [section 4](../PORTING-nfs4.md#4-169-and-1610-in-races-gamesnfs4renderc) |
| Lowest graphics details for a new player | processor class found with `cpuid` | the fastest class's values; untouched low saves raised once | [section 7](../PORTING-nfs4.md#7-the-games-graphics-settings) |
| Speed falls to about 30 at 4x | the drawing settings read for every pixel | compiled before the menu for the game's settings | [section 9](../PORTING-nfs4.md#9-race-frame-rate-speed-and-sound) |
| Car window tint missing with Cut-out Edges on Smooth | half transparent texels cut away | the outline is measured on the texture's own alpha | [section 10](../PORTING-nfs4.md#10-settings-menu-and-picture-rows) |

Open: at 4x the speed can still fall below 60 where many transparent surfaces cover the screen.
