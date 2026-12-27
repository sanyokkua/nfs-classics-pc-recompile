# Architecture

How the port works. Building it: [Development](development.md). Facts about one game: [its notes](README.md#for-developers-and-ai-agents).

## In short

The games are 32-bit x86 Windows programs. A translator turns a game's program into C once, and clang compiles it for the
Mac. The runtime answers what the program asks of Windows and the PC: files, threads, DirectDraw, DirectSound, 3Dfx
Glide, keyboard, mouse and joystick. Hand-written code in `games/<id>/` changes only what a Mac or a wider, sharper
picture needs. The picture is drawn with Metal.

## From your disc to the app

Once, when the player installs:

```mermaid
flowchart LR
    ISO["disc image or game folder<br/>(Windows PC)"] -->|"check, copy"| GAME["the disc's files"]
    GAME -->|"the game's program"| RC["translator"]
    RC --> SRC["the program as C"]
    SRC --> CLANG["clang<br/>(Command Line Tools)"]
    KIT["from the installer: runtime,<br/>settings menu, libraries"] --> CLANG
    CLANG --> APP["the app"]
    GAME -->|"the game's icon"| APP
```

The installer's code is in `installer/` and `mac/`. How to make it:
[Development](development.md#make-the-installer).

## While you play

```mermaid
flowchart TB
    INPUT["controller, keyboard, mouse<br/>(SDL3)"] --> MENU["settings menu"]
    INPUT --> CODE["the game's program<br/>and hand-written parts"]
    CODE --> SYS["Windows: files, threads, timers"]
    CODE --> GFX["DirectDraw or Glide"]
    CODE --> SND["DirectSound, waveOut"]
    GFX --> METAL["Metal: picture and effects"]
    SND --> OUT["sound (SDL3)"]
    METAL --> SCREEN["screen"]
    MENU --> SCREEN
```

The window, the events and the settings menu run on the main thread. The game runs on its own thread.

## Parts

| Part | Where | What it does |
|---|---|---|
| Translator | `tools/recomp/` | x86 program to C (reads it with Capstone); `hooks.txt` names the functions written by hand |
| System | `engine/pc/x86/`, `engine/pc/win32/` | CPU state and memory, the Windows calls |
| Graphics | `engine/pc/host/`, `engine/pc/glide/` | window, Metal picture and effects, Glide |
| Sound | `engine/pc/host/sound.cpp`, `engine/pc/win32/dsound.c` | mixing and output |
| NFS SE picture | `games/nfs1/` | the game has no 3D card path: its rows are recorded and drawn on the GPU at 1 to 4 times the size |
| Settings menu | `overlay/`, `engine/pc/host/settings.cpp`, rows added in `games/<id>/` | |
| Installer | `installer/`, `mac/` | |

The files listed in `kit.lock` are the porting kit's and are the same in every port.

## Different from the console

The original is a PC, not a console. The port differs from it in these points, on purpose:

- A race can be drawn larger and wider. The simulation is the same.
- In NFS SE, optional 60 and 120 fps place the cars and the camera between two steps of the race. The race itself is unchanged. The
  other games draw more than 60 pictures a second by themselves.
- Enter and Esc reach NFS SE as short taps, so a menu does not skip the next screen.
