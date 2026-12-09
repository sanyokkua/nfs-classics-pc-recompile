# mac/

The scripts the installer runs on the player's Mac (`installer/install.sh` calls them; `tools/make_dmg.sh` copies them into
the kit). Only Apple's Command Line Tools are there: `/usr/bin/python3` (3.9, no pip packages), `clang`.

| Script | Called as | Does |
|---|---|---|
| `import_disc.py` | `python3 -I import_disc.py <.iso/.cue/.bin or game folder> <player root> [--expect <id>] [--progress <file>] [--stage] [--cd <disc image>]` | finds the game by its executable's SHA-1 (`games/<id>/game.json`) in the folder or up to two folder levels down, copies every file to `<player root>/<title>/game/`, checks the executable after the copy, prints `game=<id>`; with `--stage` the copy stays in `<title>/game.new` (printed as `staged=`) and the installer swaps it in only after a good build. Exit 0 ok, 3 not a disc image or game folder, 4 not one of the games, 5 a build that is not supported (another executable, an unknown SHA-1), 6 the `--cd` image is not a disc of that game. What a folder lacks of the data an installed game leaves on its CD (`game.json` `cd_data`) is printed as `missing=<what>, ...`; `--cd` copies it from the disc image (only those files, into the folder's own spelling). Standard library only. |
| `build_game.sh` | `<kit> <game id> <game dir> <work dir> <program out> [progress file]` | the lifter on the player's executable, clang on its output with `runtime/win32/main.c` and `games/<id>/*.c` (one job per performance core), link with `lib/libpc_runtime.a` and SDL3 |
| `assemble_app.sh` | `<program> <kit> <game id> <title> <app out> <version> [icon.icns or -]` | the `.app` (program, Frameworks, licences, Info.plist), signed ad hoc |

The icon is made by `tools/ico_icon.py` from the game's own icon file in the imported folder, the one `games/<id>/game.json` names under `icon` (`NFSICONN.ICO`, `NFS2SEA.ICO`, `NFS3.ICO`, `NFSHS.ICO`, `NFS5.ico`; nothing of it ships in the DMG).
Adding a game: `games/<id>/game.json` (title, `exe`, `exe_sha1` list, `other_exes`, `icon`) and the game's `.c` files.
