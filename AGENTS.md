# AGENTS.md: Need for Speed Classics PC for Mac

Five Windows PC Need for Speed games (1996-2000) as native Apple Silicon macOS apps, by static recompilation: the port's own
x86 lifter turns the game's executable into C, a Win32 + 3Dfx Glide runtime replaces Windows and the PC (Metal/Vulkan via
MoltenVK, SDL3). The player supplies their own disc image or installed folder; the DMG holds no game code. Read
[README.md](README.md) first, then the porting log of the game you touch (`docs/PORTING-nfsN.md`).

## Games and status (0.1.2, 2026-12-10)

| id | Game | Status |
|---|---|---|
| nfs1 | The Need for Speed SE | playable; hung once in a play-test (cause not found); streaks after a camera switch once (not reproduced) |
| nfs2 | Need for Speed II SE | fine |
| nfs3 | Need for Speed III Hot Pursuit | fine |
| nfs4 | Need for Speed: High Stakes | fine |
| nfs5 | Need for Speed Porsche Unleashed | playable; play-tested fine 2026-12-10; a few steps a second not shown (measured) |

60 and 120 fps are experimental in every game; Original is the tested mode. App names end in " (PC)".

## Layout

- `recomp/` x86 lifter (Python, Capstone), PE/LE loaders. Copy-protected executables are not supported (the
  importer recognises the known ones only to refuse them: `game.json` "protected_exes").
- `runtime/`: `x86/` CPU state and memory, `win32/` Windows calls and `main.c`, `glide/` 3Dfx Glide, `host/` window,
  Vulkan picture and effects, SDL3 input and sound.
- `games/<id>/`: `game.json` (title, executable SHA-1s, variants), `hooks*.txt`, and the game's own C (`fps60.c`,
  `render.c`, `nfsN.c`, `simtest.c`).
- `overlay/` settings menu (Dear ImGui). `installer/`, `mac/` the installer app and its import/build/app scripts.
- `tools/` kit, DMG, publish check. `tests/` tests. `docs/` porting logs, research, settings audits.

## Build, test, DMG

- Dependencies: `tools/build_deps.sh` (SDL3, MoltenVK, Capstone into `build/deps`).
- Test through a dev DMG and the installer. There is no ctest: the tests are plain scripts in `tests/`.
- Release DMG: `tools/make_dmg.sh` (needs committed sources and deps built for macOS 15).
- Dev DMG for this Mac: `NFSPC_DEV_DMG=1 NFSPC_BUILD_DIR=build-dmg tools/make_dmg.sh`.
- The DMG holds no game code: `tests/dmg_no_game_code.sh <dmg> [game folder ...]` (`make_dmg.sh` runs it).
- Unit tests: `python3 tests/import_disc_test.py`,
  `tests/platform_names_test.py`, `tests/x87_difftest.py` (needs capstone and unicorn).
- Before a push: `tools/publish_check.sh`.
- Installer environment: `NFSPC_IMPORT_ISO`, `NFSPC_INSTALL_DIR`, `NFSPC_REBUILD`, `NFSPC_NO_UI`, `NFSPC_BUILD_JOBS`.

## Working rules

- Never commit game data, disc images, executables (`.exe`, `.icd`, `.dll`) or generated lifter output (`gen/`, `rec_*.c`).
- Test in a throwaway `HOME`. Never write to the player's real saves or `~/Library/Application Support/<game>/`.
- Never run the Windows executables natively; they are only read, lifted and compared (Unicorn in tests).
- No physics or simulation changes: the car simulation must stay bit-identical (`games/nfs2..nfs5/simtest.c` check it).
- Games sharing the runtime: a fix in `runtime/` is checked in every game it affects.
- Measure before claiming; say what you did not verify. A fix that removes a feature is not a fix.
- Small commits on a feature branch. Push and release only after the owner's explicit OK, per action.
- Keep the README, CHANGELOG and docs current; facts, absolute dates, no local paths or personal notes.

## Links

- Porting kit (method, platform and engine notes): https://github.com/sanyokkua/porting-kit. Per-game notes there:
  `docs/games/nfs1-pc.md`, `nfs2-se-pc.md`, `nfs3-pc.md`, `nfs4-pc.md`, `nfs5-pc.md`.
- PlayStation versions of the same games: https://github.com/sanyokkua/nfs-classics-ps1-recompile
- Releases: https://github.com/sanyokkua/nfs-classics-pc-recompile/releases
