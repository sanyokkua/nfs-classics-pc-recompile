# mac/

The scripts the installer runs on the player's Mac (`installer/install_steps.sh` calls them; `tools/kit.py` copies them into
the kit). Only Apple's Command Line Tools are there: `/usr/bin/python3` (3.9, no pip packages), `clang`.

| Script | Called as | Does |
|---|---|---|
| `import_disc.py` | `python3 -IB import_disc.py <.iso/.cue/.bin or game folder> <player root> [--data <folder>] [--expect <id>] [--steps] [--cd <disc image>]` | finds the game by its executable's SHA-1 (`games/<id>/game.json`) in the folder or up to two folder levels down, copies every file to `<folder>.new`, checks the executable and puts the folder in place. Exit codes and `--steps` (the installer's PROGRESS, LOG and ERROR lines): the top of the file. What a folder lacks of the data an installed game leaves on its CD (`cd_data`) comes from `--cd`, or from a disc image of the game in the chosen folder; only those files are taken. |
| `game_variant.py` | `<game.json> <game folder>` | which supported build of the game a folder holds |
| `build_game.sh` | `translate <kit> <game id> <game folder> <work>`, then `compile <kit> <game id> <work> <program>` | the translator on the player's executable; clang on its output with `engine/pc/win32/main.c` and `games/<id>/*.c`; linked with `lib/libpc_runtime.a` and SDL3 |
| `assemble_app.sh` | see the top of the file (porting kit) | the `.app` (program, Frameworks, licences, Info.plist), signed ad hoc |

The icon is made by `tools/ico_icon.py` from the game's own icon file in the imported folder, the one `games/<id>/game.json` names under `icon` (`NFSICONN.ICO`, `NFS2SEA.ICO`, `NFS3.ICO`, `NFSHS.ICO`, `NFS5.ico`; nothing of it ships in the DMG).
Adding a game: `games/<id>/game.json`, the game's `.c` files, and an entry in `installer/installer.json`.
