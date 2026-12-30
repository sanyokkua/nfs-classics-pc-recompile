# AGENTS.md: Need for Speed Classics PC (Windows PC) for Mac

Instructions for AI agents and developers. Players: see [README.md](README.md).

## This port

| | |
|---|---|
| Game ids | the folders in `games/`: nfs1 (The Need for Speed SE), nfs2 (II SE), nfs3 (III Hot Pursuit), nfs4 (High Stakes), nfs5 (Porsche Unleashed) |
| Platform, engine | Windows PC (1996 to 2000), each game's own engine; nfs2 to nfs5 draw with 3Dfx Glide |
| Version, state | see `VERSION`; what players have: [Releases](https://github.com/sanyokkua/nfs-classics-pc-recompile/releases) |
| Default branch | `main` |
| Variables | `NFSPC_*`; the list is in [docs/development.md](docs/development.md#diagnostics) |
| Sibling ports | the PlayStation versions: https://github.com/sanyokkua/nfs-classics-ps1-recompile |
| GitHub description | Need for Speed PC games (SE, II SE, III, High Stakes, Porsche Unleashed) as native Apple Silicon macOS apps: static recompilation, built on your Mac from your own copy. No game files. |
| GitHub topics | `macos` `apple-silicon` `static-recompilation` `recompilation` `game-port` `windows` `glide` `need-for-speed` |

The port is built on the porting kit's shared code: its PC layer, Metal, its settings menu and installer.

| Game | Status in 0.2.0 |
|---|---|
| nfs1 | partly tested; simulation and race picture equal to 0.1.2 in the compared races ([details](docs/PORTING-nfs1.md)); stops responding at the finish of an open road, fixed after 0.2.0 ([details](docs/PORTING-nfs1.md#stop-at-the-finish-of-an-open-road)) |
| nfs2, nfs3, nfs4 | partly tested; simulation equal to 0.1.2 in the compared races |
| nfs5 | partly tested; simulation equal to 0.1.2 in the compared races ([details](docs/PORTING-nfs5.md)); tracks locked in a new career were not driven |

Only nfs1 has a Frame Rate row: 60 and 120 fps are experimental there, Original (33 pictures a second) is the tested mode. The others draw more by themselves: nfs2 65, nfs3 64, nfs4 64 or more, nfs5 is not capped. App names end in " (PC)".
The installer lists all five games (`installer/installer.json`).

## Read before you work

1. [docs/README.md](docs/README.md): all documents. Always read the notes of the game you work on (`docs/games/<id>.md`).
2. [docs/troubleshooting.md](docs/troubleshooting.md): what is known to be broken.
3. [docs/development.md](docs/development.md): build, test, diagnostics. [docs/architecture.md](docs/architecture.md): how it works.
4. For the cause and evidence of a fix: `docs/PORTING-<id>.md`. For a setting: `docs/settings-audit-<id>.md`.
5. The porting kit (https://github.com/sanyokkua/porting-kit): `docs/shared-code.md`, `docs/documentation-standard.md`,
   `docs/platforms/pc.md`, the files for the game in `docs/engines/` and `docs/games/`; when something fails,
   `docs/top-issues.md` and `docs/pitfalls.md`.

## Rules

- No game code or data in any commit or release (discs, executables, `.dll`, game files, recompiler output).
- The installer accepts only the versions in `games/<id>/game.json` and refuses others.
- No physics or gameplay change in the default. A setting may only make the game better; what cannot be proven is off by
  default and marked experimental. Choices rise from left to right, the original first.
- The simulation stays bit-identical: `tests/sim_compare.py` (nfs1), `games/<id>/simtest.c` (nfs2 to nfs5), also against the last release.
- Throwaway `HOME` for every run of a built game or the installer. Never touch real saves. Never run Windows
  executables. Stop only your own processes, by id, never by name pattern.
- Own code only: no code from other ports; ideas and facts may be used. Draw with Metal directly.
- Small commits on a feature branch. No push, tag, release or repository change without explicit approval, each time. No
  attribution lines in commits.
- Licence: see LICENSE, NOTICE and THIRD_PARTY_NOTICES.md; keep every licence and credit.

## Shared code

- The files listed in `kit.lock` are the porting kit's and are **never edited here**: the PC layer (`engine/pc/`), the
  translator (`tools/recomp/`), the menu (`overlay/`), most of `installer/`.
- A shared fix goes into the kit first, with its test, then to all ports (`tools/kit_sync.py pull <port> --layers common,pc`).
  `tools/kit_check.py` reports a shared file that differs.
- This repo owns: `games/<id>/`, `docs/`, README, CHANGELOG, VERSION, licences and notices, `CMakeLists.txt`, and its own files in `mac/`,
  `tools/` and `tests/`.

## Commands

From the repo root; disc files and the translator's output go to an ignored folder or outside the repo. More: [docs/development.md](docs/development.md).

```sh
python3 tools/recomp/x86lift.py <NFS_WIN.EXE> <gen>/rec.c --hooks games/nfs1/hooks.txt      # needs capstone
cmake -S . -B build -DNFSPC_GAME=nfs1 -DNFSPC_GEN=<gen> && cmake --build build
HOME=<scratch> NFSPC_GAME_DIR=<game files> NFSPC_SAVE_DIR=<scratch>/save build/nfs1
python3 tests/sim_compare.py --self-test
/usr/bin/python3 -IB -m unittest discover -s tests -p 'test_*.py'
python3 engine/pc/tests/x87_difftest.py                              # needs capstone and unicorn
python3 -IB tests/dmg_no_game_code.py <dmg> [game folder ...]
python3 tools/kit_check.py .
tools/publish_check.sh                                       # before every push
```

## Traps

- A scripted key at a fixed time misses the screen on a busy Mac. `NFSPC_KEYS` can wait for a colour in the picture (`U<key>:<x>:<y>:<rrggbb>`).
- Two runs are only equal with a fixed clock: nfs1 seeds its random numbers with the time of day (`NFSPC_TEST_CLOCK`).
- Runs without a window draw nfs1 on the CPU: look at the Metal picture in a window.
- A replay counts as progress only while it is identical to its recording.

## Done means

Go through this list before you say that a piece of work is done:

- [ ] **Proven:** reproduced before the fix and gone after it, at the reported place, in several runs. The evidence is in `docs/PORTING-<id>.md`.
- [ ] **Checked:** tests, `tools/kit_check.py` and `tools/publish_check.sh` pass.
- [ ] **This repo's docs are right:** changelog, player guide, troubleshooting, game notes, settings audit, `.recomp*.json`; the
      README only when a player notices the change.
- [ ] **The porting kit has what you learned:** `docs/games/`, `docs/engines/`, `docs/platforms/`, `docs/top-issues.md`.
- [ ] **Cleaned up:** your build folders, logs, captures, copies of game files, worktrees and merged branches are gone, `git status` is empty.
- [ ] **Reported:** what was not checked, and which branches are not pushed.
