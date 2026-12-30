# Development

Build, run, test and release. How the parts fit together: [Architecture](architecture.md). Rules: [AGENTS.md](../AGENTS.md).

## What you need

- A Mac with Apple Silicon, macOS 15 or newer, Apple's Command Line Tools and [Homebrew](https://brew.sh).
- Your own disc images or game folders of supported versions ([game notes](README.md#for-developers-and-ai-agents)).

## Build and run

From the root of the repository, here with The Need for Speed SE. Keep the game's files and the translator's
output outside the repository, or in an ignored folder.

```sh
brew install cmake ninja sdl3
python3 -m venv .venv && .venv/bin/pip install capstone==5.0.9
.venv/bin/python tools/recomp/x86lift.py <game folder>/NFS_WIN.EXE <gen folder>/rec.c --hooks games/nfs1/hooks.txt
cmake -S . -B build -DNFSPC_GAME=nfs1 -DNFSPC_GEN=<gen folder> && cmake --build build
HOME=<throwaway folder> NFSPC_GAME_DIR=<game folder> NFSPC_SAVE_DIR=<throwaway folder>/save build/nfs1
```

The other games have more to translate: the DLLs named under `modules` in `games/<id>/game.json`, each with its load address, and for the Modern Patch of
III its own hooks file. `mac/build_game.sh` holds the commands; the installer runs them.

`tools/build_deps.sh` builds SDL3 for macOS 15, as a release needs it; Homebrew's SDL3 is enough for your own Mac.

## Tests

```sh
python3 tests/sim_compare.py --self-test                       # compares simulation logs of two runs
/usr/bin/python3 -IB -m unittest discover -s tests -p 'test_*.py'
python3 engine/pc/tests/x87_difftest.py                        # needs capstone and unicorn
installer/test.sh
python3 -IB tests/dmg_no_game_code.py <dmg> [game folder ...]
python3 tools/kit_check.py .
tools/publish_check.sh                                         # before every push; needs a LICENSE file
```

`tools/build_deps.sh --sdl3-only && tools/make_dmg.sh` makes the players' DMG (`build/dmg/`) from committed sources and runs the no-game-code check on it.
How a game's race was compared step by step: its `PORTING-<id>.md`.

## Diagnostics

The full comments are at the top of `engine/pc/host/window.mm`.

| Variable | What it does |
|---|---|
| `NFSPC_GAME_DIR`, `NFSPC_SAVE_DIR`, `NFSPC_EXE` | game files, save folder, program name |
| `NFSPC_HEADLESS=1` | no window, no GPU |
| `NFSPC_SECONDS=n` | quit after n seconds (`F<n>`: after n pictures) |
| `NFSPC_SHOT`, `NFSPC_SHOT_AT`, `NFSPC_SHOT_RANGE` | save pictures of the game |
| `NFSPC_KEYS`, `NFSPC_PAD` | scripted keys and a virtual controller |
| `NFSPC_CONTROLS` | controller and key layout for one run |
| `NFSPC_TEST_SET` | change settings during a run |
| `NFSPC_TEST_CLOCK` | a fixed clock |
| `NFSPC_WAV`, `NFSPC_WAV_OUT`, `NFSPC_AUDIO_LOG` | record and log the sound |
| `NFSPC_FPS_LOG`, `NFSPC_INPUT_LOG`, `NFSPC_KEYS_LOG`, `NFSPC_LOG_STDERR` | logs |
| `NFSPC_WINDOW_SIZE=WxH` | window size in points |
| `NFSPC_TRACE_API`, `NFSPC_TIMER_TRACE` | trace Windows calls and timers |
| `NFSPC_OVERLAY_SCRIPT`, `NFSPC_OVERLAY_SHOT` | drive the settings menu and save pictures of it |
| `NFSPC_SCALE`, `NFSPC_WIDE` | picture size and shape for one run |
| `NFSPC_FPS60`, `NFSPC_NFS1_FAR`, `NFSPC_NFS1_CPU` | nfs1: frame rate, view distance, CPU drawing |
| `NFSPC_FPS60_SIMLOG=1`, `NFSPC_FPS60_SIMLOG_EVERY=n` | nfs1: log the cars at each step |
| `NFSPC_NFS1_NEAR_FINISH=step[:past]` | nfs1: from that step on moves the player's car over the finish line of an open road (step 250: a race's end in 25 s) |
| `NFSPC_ROWS_CHECK`, `NFSPC_ROWS_STATS`, `NFSPC_QUAD_CHECK`, `NFSPC_SPAN_CHECK` | nfs1: compare the port's drawing with the game's |
| `NFSPC_NO_TAP` | nfs1: Enter and Esc keep their real length |

## Make the installer

```sh
tools/build_deps.sh --sdl3-only
tools/make_dmg.sh <game folder>
```

The DMG is in `build/dmg/`. The script needs committed sources, and checks that the DMG holds nothing of the game in
`<game folder>`. `NFSPC_DEV_DMG=1` allows uncommitted sources, for tests on your own Mac. `installer/installer.json` names
the games. The DMG's papers are made from the README, the player guide and the changelog.

## Release

1. Change `VERSION`, `installer/installer.json` and `CHANGELOG.md`.
2. `python3 tools/kit_check.py .` and `tools/publish_check.sh`.
3. In the porting kit: `/usr/bin/python3 -IB tools/docs_check.py --release <this repo>`.
4. Make the installer, install from it with a throwaway `HOME` and `NFSPC_INSTALL_DIR`, play.
5. Push, tag and release only after explicit approval.

The full list: the porting kit's [release-and-installer.md](https://github.com/sanyokkua/porting-kit/blob/main/docs/release-and-installer.md).
