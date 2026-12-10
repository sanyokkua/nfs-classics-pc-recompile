# Need for Speed Classics PC for Mac

Five of Electronic Arts' PC *Need for Speed* games (1996-2000), running natively on Apple Silicon Macs.

## What it is

The game's own program, translated from x86 Windows code into C and compiled for your Mac. It is not an emulator: there is
no virtual PC, the game runs as a normal Mac app, with the disc's own tracks, cars, voices, music and movies. A runtime
stands in for Windows and the PC (DirectDraw, DirectSound, 3Dfx Glide, joystick), with a settings menu over the game. On
top of that it adds what makes the games play well on a Mac: a sharper picture (1-4x the original resolution), 16:9 and
16:10 races without black bars, effects (bloom, sharpening, FXAA and more), a controller from the first run, and an
experimental 60 and 120 fps mode.

| Game | Edition this port needs | App |
|---|---|---|
| **The Need for Speed: Special Edition** | PC CD-ROM, 1996: the Windows build `NFS_WIN.EXE` | The Need for Speed SE (PC) |
| **Need for Speed II: Special Edition** | PC CD-ROM, 1997: the 3Dfx build `NFS2SEA.EXE`, or another known build of `nfs2sea.exe` | Need for Speed II SE (PC) |
| **Need for Speed III: Hot Pursuit** | PC CD-ROM, 1998: `NFS3.EXE` (3Dfx Voodoo 2 renderer), or an installed game with VEG's Modern Patch (`nfs3.exe`) | Need for Speed III Hot Pursuit (PC) |
| **Need for Speed: High Stakes** | PC CD-ROM, 1999 (USA), installed and updated with VEG's Modern Patch (`nfs4.exe`) | Need for Speed: High Stakes (PC) |
| **Need for Speed: Porsche Unleashed** | PC CD-ROM, 2000 (USA), installed and updated to 3.5 with a `Porsche.exe` without copy protection | Need for Speed Porsche Unleashed (PC) |

One installer builds any of them; the copy you choose says which.

Built on:
- [Capstone](https://github.com/capstone-engine/capstone) by Nguyen Anh Quynh: the x86 decoder of the lifter;
- [SDL3](https://github.com/libsdl-org/SDL) and [MoltenVK](https://github.com/KhronosGroup/MoltenVK): window, input, sound, Vulkan on Metal;
- [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut and the design of [SpeedBreaker](https://github.com/SpeedBreakerProject): the settings menu;
- [NFSU2Deadware](https://github.com/LeoDeadware/NFSU2Deadware) by LeoDeadware: the installer model.

The PlayStation versions of these games are in a separate project:
[nfs-classics-ps1-recompile](https://github.com/sanyokkua/nfs-classics-ps1-recompile). This repository is made with the
[porting kit](https://github.com/sanyokkua/porting-kit).

## Status

**Version 0.1.2** (2026-12-10, Porsche Unleashed fixes: race start, sound, intro movies, gamepad; 0.1.0 was the first public release; [Releases](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases)).
Tested on an M1 Pro with a controller and the keyboard. All five games are playable at the **Original** frame rate.

| Game | Status |
|---|---|
| The Need for Speed SE | Playable. It hung once in a play-test (cause not found yet). In the cockpit at 16:9 and 16:10 the dash strip right of the map is stretched (streaky) |
| Need for Speed II SE | Fine |
| Need for Speed III Hot Pursuit | Fine |
| Need for Speed: High Stakes | Fine |
| Need for Speed Porsche Unleashed | Playable (play-tested 2026-12-10). A few of the game's steps a second are not shown (measured), see Known issues |

- **60 and 120 fps are experimental in every game.** Pacing can be uneven and pictures can be dropped. **Original** is the
  tested mode and the default in every game. The in-game labels say "(experimental)".
- Not checked: whole championships, every track and car, network and split-screen play.
- It is an experiment, worked on when time allows; it is **not actively supported**.
- Apple Silicon and **macOS 15 or newer** only, and only the PC editions in the table above (not the PlayStation discs).

How it was made, step by step: [NFS SE](docs/PORTING-nfs1.md), [NFS II SE](docs/PORTING-nfs2.md), [NFS III](docs/PORTING-nfs3.md), [NFS High Stakes](docs/PORTING-nfs4.md), [NFS Porsche Unleashed](docs/PORTING-nfs5.md). Changes per version: [CHANGELOG.md](CHANGELOG.md).

## Install and play

You need:
- an **Apple Silicon Mac** (M1 or newer) with **macOS 15 or newer**;
- **Apple's Command Line Tools** (the installer offers to install them);
- free disk space: about 1 GB per game (the game's files, 460-570 MB; the translated code and its build are removed after
  the install);
- your own copy of one of the games above (see "Supported copies" below). Nothing of the games is included: the installer
  builds the game on your Mac from your copy.

1. Download `nfs-classics-pc-recompile-<version>.dmg` from [Releases](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases), open it and drag
   **Need for Speed Classics PC Installer** to Applications.
2. **Open it.** The installer isn't notarized by Apple, so the first time macOS refuses. Close that message (don't move it
   to the Trash), go to **System Settings > Privacy & Security**, scroll to the message about it, click **Open Anyway** and
   confirm.
3. **Apple's Command Line Tools.** The game is compiled with them. If they aren't installed, macOS offers to install them:
   click Install, and the installer goes on by itself when they are there.
4. **Choose your copy**: Disc image or Game folder. The installer checks which game it is (by the SHA-1 of its
   executable), copies the files into `~/Library/Application Support/<game>/game`, translates the game's program and
   compiles it. This is done once (on an M1 Pro about 30 seconds for NFS SE and NFS II SE, 2 minutes for NFS III, under a
   minute for High Stakes and about 40 seconds for Porsche Unleashed), and a window shows how far it is.
   A copy whose game program has copy protection (the original High Stakes and Porsche Unleashed CD executables) is
   refused with a message: use an unpacked copy, or one updated with a patch whose game program has no copy protection.
5. **The game's app** (names in the table above) is put in Applications (in `~/Applications` when Applications isn't
   writable) and opens. Play it from there. You can delete the disc image and the installer afterwards; opening the
   installer again offers Play or Rebuild (no disc needed) or adds another game.

The app's icon is the game's own (`NFSICONN.ICO`, `NFS2SEA.ICO`, `NFS3.ICO`, `NFSHS.ICO` or `NFS5.ico` from your copy).

### Supported copies

A disc image is an `.iso`, or the `.cue` of a data track. A game folder is an installed or copied game with the executable
from the table in it (or in a folder inside it, such as `Game Files`). The installer identifies each executable by its
SHA-1; any other build is refused with a message that lists what it takes.

Copy-protected executables (the original High Stakes and Porsche Unleashed CD executables, `NFSHS.ICD` and
`PORSCHE.ICD`) can't be recompiled, and the installer refuses a copy that has only those. Unpacked copies, or copies
updated with a patch whose executable has no copy protection, should work.

| Game | Disc image | Game folder |
|---|---|---|
| NFS SE | the CD with `NFS_WIN.EXE` | `NFS_WIN.EXE`. A folder with only the DOS build (`NFS.EXE`, `NFS_DOS.EXE`), such as many unpacked copies, is not supported |
| NFS II SE | the CD with `NFS2SEA.EXE` | `NFS2SEA.EXE`, or another known build of `nfs2sea.exe` (no intro movie). A folder with only the software build `NFS2SEN.EXE` is not supported |
| NFS III | the CD with `NFS3.EXE` | `NFS3.EXE`, or VEG's Modern Patch (`nfs3.exe`; the patch's own resolution menu has no effect: use the Resolution row) |
| High Stakes | not supported (the CD's executable is copy-protected) | VEG's Modern Patch (`nfs4.exe`) |
| Porsche Unleashed | not as the game itself (the CD's executable is copy-protected); as the source of the movies, music and Chronicle pictures, yes (below) | 3.5: `Porsche.exe` without copy protection |

An installed Porsche Unleashed leaves its movies, music and Porsche Chronicle pictures on the CD: with only its folder the
installer says which are missing and asks for the disc image as well. Without it the game plays with no movies, no music
and empty Chronicle pictures.

### Controls

A controller works from the first run: left stick steers, **RT** gas, **LT** brake, **RB/LB** shift up/down, **Y**
camera, **X** look behind; in NFS II SE and NFS III **A** is the handbrake and a left stick press the horn; in NFS III
**Back** resets the car and a right stick press drops a spike strip (pursuit); in High Stakes **A** is the handbrake, a
left stick press the horn, a right stick press the lights and **Back** resets the car. In menus **A** is Enter, **B** and
**Start** are Esc, the d-pad moves. The keyboard and mouse work as in the original games, and each game's own Options
screen can change the controls. The settings menu's Controls page remaps the pad and the keys of the game you play, and has
Vibration and Reset Controls. In Porsche Unleashed the menus (and a race's pause menu) are worked with a pointer: the left
stick or d-pad moves it and **A** clicks. In races (RT gas, LT brake, A handbrake): with a pad connected, a player whose controls are on the
keyboard is switched to the pad once, as the game's Options > Controllers does with **default controller** > **Gamepad**
and **reset defaults**; the game saves it with the player. The port notes each switched player in its own file
(`pad_switched.txt` beside `settings.ini`); once the game has saved that player, it never switches the player again, so
controls set back to the keyboard in the game's Options stay. (Closed before the game saved it, the switch is done again
at the next start.)

### The settings menu

| | Controller | Keyboard and mouse |
|---|---|---|
| Open and close | **Back + Start** together | **F1** (on a MacBook **fn+F1**) or **Cmd+,** |
| Choose a setting | D-pad or left stick up/down | arrows up/down, or the mouse |
| Change it | D-pad or left stick left/right, **A** | arrows left/right, Return, or click the arrows |
| Change page | **LB / RB** | Q / E |
| Close | **B** | Esc |

While the menu is open the game gets no input. Under the list, the chosen setting says what it does and when it applies.
At the bottom: **Reset page**, **Close** and **Quit Game**.

Every row was proven in a race of that game: [NFS SE](docs/settings-audit.md), [NFS II SE](docs/settings-audit-nfs2.md),
[NFS III](docs/settings-audit-nfs3.md), [NFS High Stakes](docs/settings-audit-nfs4.md), [NFS Porsche Unleashed](docs/settings-audit-nfs5.md).

| Page | Setting | Choices | What it does |
|---|---|---|---|
| Display | Display | Window, Full Screen | Cmd+F or Alt+Enter also switch it for this run |
| Display | Aspect Ratio | Keep Shape, Stretch, Integer Scale | how the picture fills the window: at its own shape with bars, stretched to the window, or at a whole-number multiple of its size |
| Display | Scaling Filter | Nearest, Bilinear, Sharp Bilinear | how the picture is scaled to the window |
| Display | VSync, Show FPS | Off, On | wait for the display; the game's frame counter beside or under the picture |
| Display | Skip Intro Movies | Off, On | the logo and intro movies at the start are not played; next start (NFS II SE: only with the CD's `NFS2SEA.EXE`) |
| Graphics | Resolution | 1-4 x 640 x 480 | the race drawn sharper (NFS SE: the 3D only, dashboard and texts stay 1x) |
| Graphics | Aspect | 4:3, 16:10, 16:9 | wide races show more at the sides (same height of view); 16:10 fills a MacBook screen. In High Stakes it is the game's own Wide Screen option, split screen included; in Porsche Unleashed it replaces the game's own wide screen (a letterbox), which then has no effect. NFS SE calls the rows Race resolution and Race aspect and has a third, Race drawing (GPU or CPU) |
| Graphics | Race frame rate | Original (the game's own rate), 60 fps (experimental), 120 fps (experimental) | pictures at the screen's rate, with the cars and the camera placed between the game's last two steps; the race itself is unchanged, and a camera cut shows the game's own picture. NFS SE and NFS II SE: between the game's ~33 steps a second (NFS SE 60 and 120 are 66.7 and 133.3 pictures a second, 2 or 4 per step). NFS III: between its 64 steps a second. High Stakes and Porsche Unleashed: between their 32 steps a second. Original is the tested mode; the pause menu works at every rate |
| Graphics | Race resolution, Race aspect, Race drawing | as Resolution and Aspect; GPU, CPU | NFS SE only: the 3D picture of a race at 1-4 x 640 x 480, its aspect, and whether the GPU or the CPU draws it |
| Graphics | View distance | Original, Long | NFS SE only: Long draws the track and scenery 44 slices ahead instead of 28, at the game's far view (F3) |
| Graphics | Fast loading | Off, On (default On) | NFS III only: the menu music no longer fades out for about a second before a race or movie loads |
| Graphics | Anisotropic Filtering, Anti-Aliasing (MSAA), Cut-out Edges | Off-16x, Off-4x, Original or Smooth | NFS II SE, NFS III, High Stakes and Porsche Unleashed (the games drawn through Glide): sharper road and walls at a low angle, smoother polygon edges, smoother tree and fence outlines |
| Graphics | Post Anti-Aliasing (FXAA), Sharpening, Bloom, Vignette, Debanding, Lens Flare, Chromatic Aberration, Film Grain | Off, On (FXAA); Off, Low, Medium, High | effects over the finished picture |
| Graphics | Color Style, CRT Effect | Original, Vivid, Warm, Cool, Cinematic; Off, Scanlines, CRT | the picture's colours; scanlines, or scanlines with a shadow mask and darker corners |
| Graphics | Brightness, Contrast, Saturation, Gamma | -3 to +3, 0 is Original | the finished picture |
| Graphics | Remaster Preset, Original Look | Apply buttons | Remaster Preset sets Sharpening, Bloom and Debanding to Low and, in the Glide games, Anisotropic Filtering 8x, MSAA 4x and smooth cut-out edges (colours, vignette, grain and lens effects stay off); Original Look turns every picture effect off again (resolution and aspect stay) |
| Race | Rain, Car Detail, View Distance, Horizon, HUD, Rear-View Mirror, Music, Sound Effects, Game Brightness | the game's own values (F1-F10) | NFS II SE only: the game's race keys as rows; outside a race the choice waits for the next race |
| Audio | Master Volume, Mute | 0-100 %, Off or On | the game's sound |
| Controls | Pad rows, Key for ... rows | any pad control or key | remap the pad (the sticks, the triggers, the buttons the game uses) and the keys; the control it had goes to the one you took. Saved in `controls.ini` in the player folder |
| Controls | Vibration | Off, On | the pad's rumble when the game asks for force feedback |
| Controls | Reset Controls | Reset button | every pad control, the sticks and the keys back to the default layout |
| Controls | Full Screen, Settings | information | the keys that switch full screen and open this menu |
| About | Saves, Logs | Open buttons | the game's `save/` folder and its log, in Finder |

### Saving and quitting

Each game saves as on the PC (settings, records, championships), into its player folder's `save/` folder; the files
from your copy are never changed. Quit with the game's own Quit, **Quit Game** in the settings menu, Cmd+Q or by
closing the window.

### Your files

| Folder | What |
|---|---|
| `~/Library/Application Support/<game>/game/` | the game's files (the disc's, or your folder's) |
| `.../save/` | the game's saves and its own settings |
| `.../player/settings.ini` | the settings menu's choices |
| `.../logs/` | the game's logs |
| `~/Library/Application Support/Need for Speed Classics PC Installer/` | the installer's `logs/install.log` and work folder |

`<game>` is the app's name, which ends in "(PC)" (for example `Need for Speed Porsche Unleashed (PC)`), so the PS1
ports of the same games get their own apps and folders.

To remove a game, delete its app from Applications and its folder.

## Screenshots

| Game | Race | Race | Settings menu |
|---|---|---|---|
| NFS SE | ![NFS SE, cockpit view in the Lamborghini Diablo](docs/screenshots/nfs1-race.webp) | ![NFS SE, chase view at the start](docs/screenshots/nfs1-race-2.webp) | ![NFS SE, settings menu](docs/screenshots/nfs1-settings.webp) |
| NFS II SE | ![NFS II SE, a race](docs/screenshots/nfs2-race.webp) | ![NFS II SE, a race](docs/screenshots/nfs2-race-2.webp) | ![NFS II SE, settings menu](docs/screenshots/nfs2-settings.webp) |
| NFS III | ![NFS III, Corvette cockpit view](docs/screenshots/nfs3-race.webp) | ![NFS III, chase view](docs/screenshots/nfs3-race-2.webp) | ![NFS III, settings menu](docs/screenshots/nfs3-settings.webp) |
| High Stakes | ![High Stakes, a race](docs/screenshots/nfs4-race.webp) | ![High Stakes, a race](docs/screenshots/nfs4-race-2.webp) | ![High Stakes, settings menu](docs/screenshots/nfs4-settings.webp) |
| Porsche Unleashed | ![Porsche Unleashed, cockpit view](docs/screenshots/nfs5-race.webp) | ![Porsche Unleashed, chase view](docs/screenshots/nfs5-race-2.webp) | ![Porsche Unleashed, settings menu](docs/screenshots/nfs5-settings.webp) |

## Known issues

- **60 and 120 fps are experimental** in every game: pacing can be uneven and pictures can be dropped. Use Original for
  the tested experience.
- **NFS SE:** it hung once in a play-test (cause not found yet). After a camera switch (4x 16:10, desert track) orange
  streaks showed over the sky for about half a second in a play-test; not reproduced yet. In the cockpit at 16:9 and
  16:10 the strip right of the map is the dash's edge stretched (streaky). The intro (about 80 s in a window) cannot be skipped:
  Escape, Space and Return do nothing and the port has no skip-intro setting. 60 and 120 are 66.7 and 133.3 pictures a
  second by design; at 120 the FPS counter shows 133 while about 95 are shown. At Original it shows 34 a second with a
  few hitches over 50 ms (14 to 19 in 15 s). With Race drawing set to CPU, 3x and 4x drop frames (measured 2026-12-07).
- **Porsche Unleashed:** the race's motion is not fully even: the game moves the cars 64 times a second and draws about
  100 pictures a second, so on a 120 Hz screen a few steps a second are never shown. A short sound glitch can be heard
  while the game loads (its own sound thread pauses). After "continue" at the start there are about 3 s without a
  picture: the game's own speed test of the computer.  The game's own
  "create player" fails in a copy of an installed game folder that already holds players.
- **NFS III in 16:9 and 16:10:** the in-car cockpit is stretched to the screen's width (1.2x at 16:10, 1.33x at 16:9);
  the top panels, mirror and standings stay in the 4:3 middle, and the start-light bar under the mirror sits a little to
  the left of it. Track shapes changing a short way ahead (pop-in) come from the game's View Distance at Far: Options >
  Graphics > Advanced > View Distance Full keeps full detail. High Stakes also defaults to Far: View Distance Full there
  keeps full detail too.
- **Windowed pacing at 60 and 120 fps** (measured 2026-12-09 on an M1 Pro, 120 Hz screen, other work running on the Mac):
  the picture follows the game's clock, not the screen's refresh, so some pictures made are never shown. NFS III at 120
  makes about 120 a second and shows 82; at 60 it shows 58.5. NFS II SE at 120 shows 85 to 88. High Stakes "60" shows 75
  to 101 a second; at 120 it shows 99 to 108.
- **"Settings..." in the app menu is greyed out.** Cmd+, and F1 open the settings menu.
- **Install log:** it does not record which executable variant the installer found. In a bug report, say which copy you used.
- **Not supported:** the PlayStation versions (see the sibling project above), the NFS SE DOS build, the NFS II SE software
  build, NFS III's software and Direct3D renderers (and High Stakes'), network/modem/serial play.
- **Not checked one by one:** every track, car and mode (whole championships, the Hot Pursuit modes, split screen), every
  movie, external displays.
- In the settings menu, a long help text can run over the Reset page / Close / Quit Game buttons (the help box has a fixed height).

## How it works

These games are 32-bit x86 Windows programs (DirectDraw, DirectSound, 3Dfx Glide, DirectInput/WinMM joystick). A Mac
has neither the x86 CPU nor Windows. The port's own lifter (`recomp/`, with Capstone) translates the game's executable
once into C; clang compiles it for arm64. The runtime (`runtime/`) supplies what the program expects: x86 state and
memory (`x86/`), the Windows calls (`win32/`), 3Dfx Glide (`glide/`, drawn on the CPU or on the GPU), and the host
(`host/`: window, Vulkan picture with the effects, SDL3 input and sound). Each game's own fixes (resolution, 16:9, frame
blending, pad defaults) are in `games/<id>/`, explained in the porting logs.

## Architecture

### From your disc to the app (once, when you install)

```mermaid
flowchart LR
    ISO["your disc image<br/>or game folder (PC)"] -->|"import, check every file"| GAME["the disc's files<br/>Application Support"]
    GAME -->|"main executable"| RC["recompiler<br/>(in the kit, arm64)"]
    RC --> SRC["the game's code as C/C++"]
    SRC --> CLANG["clang<br/>(Command Line Tools)"]
    KIT["installer kit: the runtime as compiled objects,<br/>libraries"] --> CLANG
    GAME -->|"title image"| ICON["the app's icon"]
    CLANG --> APP["the game's .app"]
    ICON --> APP
```

### While you play

```mermaid
flowchart TB
    subgraph host["host (runtime/host, overlay)"]
        EV["window, keyboard, controllers (SDL3)"]
        MENU["settings menu (Dear ImGui)"]
        PLAYER["player folder, settings.ini"]
    end
    subgraph game["the game (translated to C)"]
        CODE["the game's functions<br/>+ per-game hooks (games/id)"]
    end
    subgraph runtime["PC runtime"]
        X86["x86 state and memory"]
        WIN["Windows calls: files, threads, DirectDraw,<br/>DirectSound, joystick"]
        GLIDE["3Dfx Glide"]
    end
    EV --> WIN --> CODE
    EV -->|"Back+Start, F1"| MENU
    CODE --> X86
    CODE --> WIN --> SND["SDL3 sound"]
    CODE --> GLIDE --> VK["Vulkan on Metal (MoltenVK)<br/>+ effects"]
    MENU -->|"drawn over the frame"| VK
    VK --> SCREEN["your screen"]
```

### The repository

| Folder | What |
|---|---|
| `recomp/` | the x86 lifter (Python, Capstone) |
| `runtime/` | the x86 runtime, Windows layer, Glide and host |
| `games/` | each game's `game.json` (title, executable hashes) and its own code |
| `overlay/` | the settings menu (Dear ImGui; Metal or Vulkan backend), its options table and font |
| `installer/`, `mac/` | the installer app and the scripts it runs on the player's Mac (disc import and check, build, icon, app) |
| `tools/` | the installer kit and DMG, the publish check |
| `tests/` | unit tests and `dmg_no_game_code.sh`: the DMG holds no game code or data |
| `docs/` | how the port was made, the settings audit, where the vendored upstream came from (`upstream-patches/`) |

Everything the port is built from is in this repository; nothing is cloned at build time. The repository and the DMG hold no
game files and no translated code.

### Build from source (macOS, Apple Silicon)

```sh
tools/build_deps.sh      # SDL3 for macOS 15, MoltenVK, Capstone -> build/deps
tools/make_dmg.sh        # the installer DMG, checked by tests/dmg_no_game_code.sh
tools/publish_check.sh   # before a push: no game files, nothing large, no secrets
```

**Diagnostics.** The installer: `NFSPC_IMPORT_ISO=<iso, cue, bin or game folder>`, `NFSPC_INSTALL_DIR=<folder>`,
`NFSPC_REBUILD=<game id>`, `NFSPC_NO_UI=1`, `NFSPC_BUILD_JOBS=<n>`, `NFSPC_IMPORT_CD=<disc image>` (with a game folder: the
movies, music and pictures an installed game leaves on its CD, taken from that disc). `tools/make_dmg.sh` makes the DMG
(`NFSPC_DEV_DMG=1` for a local test DMG, `NFSPC_BUILD_DIR=<folder>`). The overlay:
`NFSPC_OVERLAY_SCRIPT="<seconds>:<action>,..."` and `NFSPC_OVERLAY_SHOT=<prefix>`.

## Thanks

To everyone whose work this is built on:

| Project | Author | What it gives this port | License |
|---|---|---|---|
| [NFSU2Deadware](https://github.com/LeoDeadware/NFSU2Deadware) | LeoDeadware | the installer model, kit and icon scripts the series adapts | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | Omar Cornut | the settings menu's drawing | MIT |
| [SpeedBreaker](https://github.com/SpeedBreakerProject) | project(u) and contributors | the settings menu's design | GPL-3.0-or-later |
| [Capstone](https://github.com/capstone-engine/capstone) | Nguyen Anh Quynh | the lifter's x86 decoder | BSD-3-Clause |
| [SDL3](https://github.com/libsdl-org/SDL) | SDL contributors | window, input, gamepads, sound | Zlib |
| [MoltenVK](https://github.com/KhronosGroup/MoltenVK) | the Khronos Group | Vulkan on Metal | Apache-2.0 |

The license texts are in [LICENSES/](LICENSES/) and in the installer (`Contents/Resources/kit/licenses/`); details in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

GPL-3.0-or-later ([COPYING](COPYING), [NOTICE](NOTICE)). The vendored files keep their authorship; where they came from is in
[docs/upstream-patches/](docs/upstream-patches/). The development history was squashed into the 0.1.0 commit. This port patches
no vendored upstream, so there is nothing to list. **If you reuse this code,
keep the credit to those projects and their links.**

## Legal notice

Unofficial fan project, not affiliated with or endorsed by the games' developers or publishers (Electronic Arts) or by Microsoft.
Need for Speed is a trademark of Electronic Arts Inc. Windows is a trademark of Microsoft. This repository and its releases
contain no game code and no game data: you need your own legally obtained copy of the game, and the game is built from it
on your own Mac.
