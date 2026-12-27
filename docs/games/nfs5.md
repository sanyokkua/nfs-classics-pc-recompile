# Game notes: Need for Speed: Porsche Unleashed (Windows PC)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs5.md), the research before it:
[RESEARCH-nfs5.md](../RESEARCH-nfs5.md). Every address is for the program in the table of supported discs.

## The game

| | |
|---|---|
| Developer, publisher | EA Canada; Electronic Arts ([source](https://en.wikipedia.org/wiki/Need_for_Speed:_Porsche_Unleashed)) |
| Year | 2000 |
| Engine | EA's REAL library, MSVC 6 |
| Original picture and speed | 640 x 480 through 3Dfx Glide. A race runs 64 steps a second (measured in races). Between two steps the game draws again as often as it can: the picture rate is not capped (median 86 a second at 4x in a scripted race) |
| Files | `Porsche.exe`, `Drivers/voodoo2z.dll`; `FEData/`, `GameData/` |

## Supported discs

| Version | Installer | Program | SHA-1 of the program |
|---|---|---|---|
| Game folder updated to 3.5 | accepted | `Porsche.exe` | `2dc8a38aae19bf485deeb93ff72682466c655464` |

`Drivers/voodoo2z.dll`: SHA-1 `1d318694185b7b8eec6bec1741268a2b8678f7bc`. Other versions are refused.

## What is special in this game

- **Data on the CD.** An installed game leaves movies, music and Porsche Chronicle pictures on the CD (`cd_data` in
  `game.json`). The installer takes only those files from a disc image of the game in the chosen folder. Without them the
  game plays with no movies, no music and empty pictures.
- **Menus** are worked with the mouse. The port moves the pointer with the left stick or D-pad, A clicks, also in a
  race's pause menu.
- **Controller.** A player starts on the keyboard. With a pad connected, `padsetup.c` switches each player to the pad once,
  as the game's Options > Controllers does with Gamepad and then "reset defaults". The switched players are listed in
  `pad_switched.txt` beside `settings.ini`. A player set back to the keyboard and saved is not switched again.
- **Details.** The game picks a new player's details from the processor it thinks it runs on. The port answers as a fast
  computer, and tells the game of 16 MB of texture memory.
- **Drawing settings.** `glide_settings.h` lists 108 settings from drives on four tracks. Tracks locked in a new career
  were not driven; a setting that is missing is drawn slower and named in the log.
- **Saves.** The game writes a player's save when it quits through its own exit; a new start loads it.

## Traps

| What happens | Why | What to do |
|---|---|---|
| Sound repeats in a loop or echoes | the game leaves its old sound buffer behind, and sleeps 50 ms between fills while the front end loads | the last release of DirectSound silences its buffers; the write cursor leads by the game's own sleep |
| "Create player" fails | seen in a copy of a game folder that already holds players; cause not found | see [the log](../PORTING-nfs5.md) |

## Addresses and hooks

The full list is `games/nfs5/hooks.txt`.

| What | Address | How we know |
|---|---|---|
| One race step, one world tick | `0x414ff0`, `0x4a45d0` | read in the code |
| Step counter of a race | `0x606ac4` | read in the code, watched in a race |
| A race | `0x4152e0` | read in the code |
| Camera perspective | `0x5391b0` | read in the code |
| Race set-up (wide screen) | `0x413cf0` | read in the code |
| Game's wide screen flag | `0x657d5c` | data dumps with the option off and on |
| A player's save: load, write | `0x4de9b0`, `0x4deda0` | read in the code |
| Best details for this computer | `0x44e370`, `0x44e410`, `0x44e480`, `0x44e5f0`, `0x44e670` | read in the code |
| Sound thread, its sleep in ms | `0x58f880`, byte `0x6b48e1` | read in the code, watched |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| The game quit as a race began on a screen size wider than 1024 | a fixed linear frame buffer | the buffer follows the mode | [section 5](../PORTING-nfs5.md) |
| New players got the lowest details | the processor was not recognised | the port answers the game's detail questions | [section 6](../PORTING-nfs5.md) |
| Sound echoed or looped | write cursor too close; an old buffer kept playing | longer lead; the buffer is stopped with its DirectSound | [section 8](../PORTING-nfs5.md) |
| Intro movies choppy, sound crackled | GPU waits under the guest lock; a starved critical section | the lock is dropped; the section goes to its waiter | [section 9](../PORTING-nfs5.md) |

Open: tracks locked in a new career were not driven; a few of the race's steps a second were not shown on a 120 Hz screen
(not measured with Metal); a short sound glitch while loading.
