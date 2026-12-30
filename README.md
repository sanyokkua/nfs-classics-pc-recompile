<p align="center"><img src="docs/screenshots/nfs1/logo.webp" alt="The Need for Speed: Special Edition title screen" width="155"> <img src="docs/screenshots/nfs2/logo.webp" alt="Need for Speed II: Special Edition title screen" width="155"> <img src="docs/screenshots/nfs3/logo.webp" alt="Need for Speed III: Hot Pursuit title screen" width="155"> <img src="docs/screenshots/nfs4/logo.webp" alt="Need for Speed: High Stakes title screen" width="155"> <img src="docs/screenshots/nfs5/logo.webp" alt="Need for Speed: Porsche Unleashed title screen" width="155"></p>

# Need for Speed Classics PC for Mac

Five *Need for Speed* games (Windows PC, 1996 to 2000) as native apps for Apple Silicon Macs.

**[Download](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases/latest)** · [Install](#install) · [Controls and settings](#controls-and-settings) · [Player guide](docs/player-guide.md) · [Problems?](docs/troubleshooting.md)

More games ported to the Mac are on this site: **[Mac Game Ports](https://sanyokkua.github.io/porting-kit/)**

> [!IMPORTANT]
> This is an unofficial fan project, made in free time. No game files are included: you need your own copy of each game.

| Game | Year | Developer | Status | More |
|---|---|---|---|---|
| The Need for Speed: Special Edition | 1996 | EA Canada, EA Seattle | **Partly tested**, version 0.2.0: races played and saved; tournaments to the end and two players are not tested | [Game notes](docs/games/nfs1.md) |
| Need for Speed II: Special Edition | 1997 | EA Seattle | **Partly tested**, version 0.2.0: races played and saved; tournaments to the end and two players are not tested | [Game notes](docs/games/nfs2.md) |
| Need for Speed III: Hot Pursuit | 1998 | EA Seattle | **Partly tested**, version 0.2.0: races played and saved; tournaments to the end are not tested | [Game notes](docs/games/nfs3.md) |
| Need for Speed: High Stakes | 1999 | EA Seattle | **Partly tested**, version 0.2.0: races played and saved; career and tournaments to the end are not tested | [Game notes](docs/games/nfs4.md) |
| Need for Speed: Porsche Unleashed | 2000 | EA Canada | **Partly tested**, version 0.2.0: races played and saved; Evolution and Factory Driver to the end are not tested | [Game notes](docs/games/nfs5.md) |

Publisher: Electronic Arts. Ported from: Windows PC. Runs on Macs with Apple Silicon (M1 or newer) and macOS 15 or newer. Status: **Partly tested**, version 0.2.0.

## About

You race sports cars against other drivers, on your own or in a tournament. In some of the games the police chase you.

This port turns the original Windows programs into Mac programs. It is not an emulator. An installer on your Mac builds each game from your own copy. The tracks, cars, music and movies come from your copy.

What is added:

- a sharper 3D picture in races, up to 4 times the original size;
- races in 16:10 or 16:9 that show more at the sides;
- an optional 60 or 120 fps (experimental) in NFS SE;
- picture effects, all off by default;
- a settings menu over the game;
- any controller that macOS supports, or the keyboard.

The project is worked on when there is free time, so answers and fixes can take a while.

## Screenshots

<details open><summary>The Need for Speed: Special Edition</summary>

| | |
|---|---|
| ![Main menu of The Need for Speed: Special Edition](docs/screenshots/nfs1/01-menu-main.webp) | ![A black car and a red car on a road by the sea, seen from behind, in 16:10](docs/screenshots/nfs1/02-gameplay-chase.webp) |
| Game mode menu | Start of a race in 16:10 at 3x |
| ![The cockpit view with the road ahead, in 16:10](docs/screenshots/nfs1/03-gameplay-cockpit.webp) | ![The settings menu open over The Need for Speed: Special Edition](docs/screenshots/nfs1/04-settings-graphics.webp) |
| Cockpit view | Settings menu |

</details>

<details><summary>Need for Speed II: Special Edition</summary>

| | |
|---|---|
| ![Main menu of Need for Speed II: Special Edition](docs/screenshots/nfs2/01-menu-main.webp) | ![A dark car on a road at night, seen from behind, in 16:10](docs/screenshots/nfs2/02-gameplay-chase.webp) |
| Main menu | Night race in 16:10 |
| ![The car scrapes along a wall with sparks](docs/screenshots/nfs2/03-gameplay-sparks.webp) | ![The settings menu open over Need for Speed II: Special Edition](docs/screenshots/nfs2/04-settings-graphics.webp) |
| Sparks at the wall | Settings menu |

</details>

<details><summary>Need for Speed III: Hot Pursuit</summary>

| | |
|---|---|
| ![Main menu of Need for Speed III: Hot Pursuit](docs/screenshots/nfs3/01-menu-main.webp) | ![Cars leave the checkered start line on a country road, in 16:9](docs/screenshots/nfs3/02-gameplay-start.webp) |
| Main menu | Start of a race in 16:9 |
| ![The cockpit view of a Chevrolet Corvette on a country road](docs/screenshots/nfs3/03-gameplay-cockpit.webp) | ![The settings menu open over Need for Speed III: Hot Pursuit](docs/screenshots/nfs3/04-settings-graphics.webp) |
| Cockpit view | Settings menu |

</details>

<details><summary>Need for Speed: High Stakes</summary>

| | |
|---|---|
| ![Game setup menu of Need for Speed: High Stakes](docs/screenshots/nfs4/01-menu-main.webp) | ![A dark car leaves a tunnel, with a castle on the hill, in 16:9](docs/screenshots/nfs4/02-gameplay-castle.webp) |
| Game setup menu | Castle road in 16:9 |
| ![A dark car beside a street lamp below a village house](docs/screenshots/nfs4/03-gameplay-village.webp) | ![The settings menu open over Need for Speed: High Stakes](docs/screenshots/nfs4/04-settings-graphics.webp) |
| Village road | Settings menu |

</details>

<details><summary>Need for Speed: Porsche Unleashed</summary>

| | |
|---|---|
| ![Main menu of Need for Speed: Porsche Unleashed](docs/screenshots/nfs5/01-menu-main.webp) | ![A white Porsche 356 between rocks, seen from the front, in 16:9](docs/screenshots/nfs5/02-gameplay-porsche-356.webp) |
| Main menu | Porsche 356 in 16:9 |
| ![Two cars ahead on a road above the sea at sunset](docs/screenshots/nfs5/03-gameplay-coast.webp) | ![The settings menu open over Need for Speed: Porsche Unleashed](docs/screenshots/nfs5/04-settings-graphics.webp) |
| Coast road at sunset | Settings menu |

</details>

**The macOS security warning.** It comes once, when you open the installer ([what to do](docs/troubleshooting.md#macos-blocks-the-installer)). The picture is an example: your installer has another name.

<img src="docs/screenshots/macos/2-open-anyway.webp" width="260" alt="macOS asks whether to open the installer, with the buttons Open Anyway and Done">

**Resolution Scale**, the same place in High Stakes:

| 1x (original) | 2x | 4x |
|---|---|---|
| ![High Stakes at 1x](docs/screenshots/nfs4/compare-scale-1x.webp) | ![High Stakes at 2x](docs/screenshots/nfs4/compare-scale-2x.webp) | ![High Stakes at 4x](docs/screenshots/nfs4/compare-scale-4x.webp) |

**Aspect Ratio**, the same place in High Stakes:

| 4:3 (original) | 16:9 | 16:10 (MacBook screen) |
|---|---|---|
| ![High Stakes in 4:3](docs/screenshots/nfs4/compare-picture-4x3.webp) | ![High Stakes in 16:9](docs/screenshots/nfs4/compare-picture-16x9.webp) | ![High Stakes in 16:10](docs/screenshots/nfs4/compare-picture-16x10.webp) |

## Install

**You need:**

- a Mac with Apple Silicon and macOS 15 or newer;
- your own disc image or game folder of the game, in the version shown in the table;
- Apple's free Command Line Tools. The installer tells you if they are missing and how to get them;
- 1.5 GB of free disk space for each game, 2.5 GB for Porsche Unleashed.

| Game | Version that works |
|---|---|
| The Need for Speed: Special Edition | PC CD-ROM, the Windows program `NFS_WIN.EXE` |
| Need for Speed II: Special Edition | PC CD-ROM, `NFS2SEA.EXE` (3Dfx), or one other known `nfs2sea.exe` (no intro movie) |
| Need for Speed III: Hot Pursuit | PC CD-ROM `NFS3.EXE`, or a game folder with VEG's Modern Patch (`nfs3.exe`) |
| Need for Speed: High Stakes | game folder with VEG's Modern Patch (`nfs4.exe`) |
| Need for Speed: Porsche Unleashed | game folder updated to 3.5 (`Porsche.exe`). For the movies and the music, put your disc image into this folder |

The installer checks the game's program and refuses other versions. The exact files are in the game notes.

**Steps:**

1. Download [`nfs-classics-pc-recompile.dmg`](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases/latest/download/nfs-classics-pc-recompile.dmg), always the newest version, and open it. What is new and the checksum: [Releases](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases/latest).
2. Open the installer in the window that appears. macOS blocks it the first time, because the app is not checked by Apple. Close the message, open **System Settings > Privacy & Security**, scroll down and click **Open Anyway** ([steps with pictures](docs/troubleshooting.md#macos-blocks-the-installer)).
3. Drop your disc image or game folder on the window. The installer shows which game it found. Click **Continue**.
4. Check the folders, click **Install** and wait. It takes 1 to 6 minutes, depending on the game and on how busy your Mac is.
5. Play. The game is in your Applications folder. Open the installer again to add another game.

To update, download the new installer, open it and choose **Rebuild**. To remove the game, open the installer and choose **Remove**. Your saves are kept unless you choose to delete them. More: [Player guide](docs/player-guide.md#update-and-remove).

## Controls and settings

These controls are the same in all five games. Extra buttons, such as the horn and lights, are in the [Player guide](docs/player-guide.md#controls).

| Action | Controller (Xbox / PlayStation) | Keyboard |
|---|---|---|
| Steer | Left stick | Left and right arrows |
| Gas | Right trigger (R2) | Up arrow |
| Brake | Left trigger (L2) | Down arrow |
| Gear up, down (manual) | RB, LB (R1, L1) | as set in the game's menu |
| Change view | Y (Triangle) | as set in the game's menu |
| Accept in menus | A (Cross) | Return |
| Back, pause | B (Circle) or Start (Options) | Esc |
| **Open the settings menu** | **Back + Start** (Share + Options) | **F1** or **Cmd+,** |

On a MacBook, press **fn+F1**.

The settings menu opens over the game, and most changes work at once. Each setting has a short explanation.

| Section | What you can change |
|---|---|
| Graphics | full screen, resolution scale, aspect ratio, smoother edges, frame rate (NFS SE), effects, colors |
| Sound | master volume, mute |
| Controls | controller layout, menu keys, controller test, vibration |
| Tweaks (II SE) | rain, car detail, view distance, gauges, mirror, music |
| Other | open the folders with game files, saves and logs; reset all settings |

All settings, saves and folders are described in the [Player guide](docs/player-guide.md).

## Known issues

- NFS SE ignores Esc, **B** and **Start** for about 3 seconds after a race goes on from the pause menu, as on the PC. On a very busy Mac a press can still get lost.
- The intro movies of NFS SE cannot be skipped. Wait until they end.
- NFS SE writes changes made in its own options only when you leave the options or the game's menu with **Exit**. **Cmd+Q** can lose them.
- 60 and 120 fps in NFS SE are experimental. Use **Original** if the movement is uneven. The other four games have no such setting: they usually draw more than 60 pictures a second by themselves. In High Stakes the cars and the camera still move only 32 times a second, as in the original.
- Up to version 0.2.0, NFS SE stops responding at the finish line of City, Coastal and Alpine. The next version fixes it.
- In the cockpit of NFS SE at 16:9 and 16:10, the strip right of the map looks stretched.
- High Stakes at 4x can fall below 60 pictures a second for a few seconds when many transparent surfaces cover the screen. A lower Resolution Scale makes this less likely.

Full list and solutions: [Troubleshooting](docs/troubleshooting.md).

## Build the installer yourself

You need the items from [Install](#install), plus [Homebrew](https://brew.sh).

```sh
git clone https://github.com/sanyokkua/nfs-classics-pc-recompile.git
cd nfs-classics-pc-recompile
brew install cmake ninja
python3 -m venv .venv && .venv/bin/pip install capstone==5.0.9
tools/build_deps.sh --sdl3-only
tools/make_dmg.sh <game folder>
```

The installer is in `build/dmg/`. To build only the program of The Need for Speed SE and run it from Terminal:

```sh
brew install sdl3
.venv/bin/python tools/recomp/x86lift.py <game folder>/NFS_WIN.EXE <gen folder>/rec.c --hooks games/nfs1/hooks.txt
cmake -S . -B build -DNFSPC_GAME=nfs1 -DNFSPC_GEN=<gen folder> && cmake --build build
NFSPC_GAME_DIR=<game folder> build/nfs1
```

`<game folder>` holds the files of your disc; `<gen folder>` is an empty folder outside the repository. Tests and debugging: [Development](docs/development.md).

## What is in this repository

| Folder | What is inside |
|---|---|
| `games/` | code and settings made for each game |
| `engine/` | the replacement for Windows and the PC: system, graphics, sound, controllers |
| `overlay/` | the settings menu |
| `installer/`, `mac/` | the installer and the steps it runs on your Mac |
| `tools/`, `tests/` | build tools and checks |
| `docs/` | documentation |

| Document | For |
|---|---|
| [Player guide](docs/player-guide.md) | all controls and settings, saves, folders, update, remove |
| [Troubleshooting](docs/troubleshooting.md) | known issues, solutions, how to report a problem |
| [Architecture](docs/architecture.md) | how the port works |
| [Development](docs/development.md) | build, run, test, release |
| Game notes: [NFS SE](docs/games/nfs1.md), [II SE](docs/games/nfs2.md), [III](docs/games/nfs3.md), [High Stakes](docs/games/nfs4.md), [Porsche](docs/games/nfs5.md) | supported discs and checksums, facts about the games, fixes |
| [All documents](docs/README.md) | the full list, with the notes about each game |
| [Changelog](CHANGELOG.md) | what changed in each version |

This port is made with the [porting kit](https://github.com/sanyokkua/porting-kit), shared by all ports in this series.

## Credits

| Project | Author | Used for | License |
|---|---|---|---|
| [Capstone](https://github.com/capstone-engine/capstone) | Capstone team | reading the Windows programs | BSD-3-Clause |
| [SDL3](https://github.com/libsdl-org/SDL) | SDL team | window, sound, controllers | Zlib |
| [Dear ImGui](https://github.com/ocornut/imgui) | Omar Cornut | drawing the settings menu | MIT |
| [Roboto](https://fonts.google.com/specimen/Roboto) | Google | font of the settings menu | Apache-2.0 |

Full list with license texts: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

This project is under the [MIT license](LICENSE). Versions 0.1.0 to 0.1.2 are under GPL-3.0-or-later; their source is at those tags. Details: [NOTICE](NOTICE). The license covers this project's code only, not the game.

## Legal notice

This project is not affiliated with or endorsed by Electronic Arts, Porsche or Microsoft. *Need for Speed* is a trademark of Electronic Arts Inc. *Porsche* is a trademark of Dr. Ing. h.c. F. Porsche AG. Windows is a trademark of Microsoft. All other trademarks belong to their owners.

This repository and its downloads contain no game code and no game files. You need your own legally obtained copy of the game. Please do not ask for game files.
