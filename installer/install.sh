#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Need for Speed Classics PC Installer: the bundle's executable. One installer for every game of this repo (kit/games/<id>/);
# the copy the player picks says which game is built, on the player's Mac, from their own files:
#   1. Apple's Command Line Tools (clt.sh)
#   2. the player's copy, a disc image (.iso, or the .cue/.bin of a data track) or an installed game folder: mac/import_disc.py
#      finds the game by its executable's SHA-1 and copies the files to ~/Library/Application Support/<game title>/game
#   3. the game's program translated to C and compiled with clang (mac/build_game.sh)
#   4. "<game title>.app" in /Applications (~/Applications when /Applications isn't writable), then opened
# Running it again offers Play / Rebuild for an installed game (no disc needed) or a new copy.
# The installer holds no game code or data.
# Extracted from github.com/sanyokkua/nfs-classics-ps1-recompile' installer/install.sh (GPL-3.0-or-later), the same flow as
# github.com/sanyokkua/nfsu2-xbox-port's; originally based on NFSU2Deadware's tools/dmg (MIT, LICENSES/MIT-NFSU2Deadware.txt).
# Environment: NFSPC_IMPORT_ISO=<.iso|.cue|.bin|game folder> (no file dialog), NFSPC_INSTALL_DIR=<folder> (where the app
# goes), NFSPC_REBUILD=<game id> (rebuild an installed game, no dialog), NFSPC_NO_UI=1 (no dialogs, no progress window, no
# opening: tests), NFSPC_BUILD_JOBS=<n>, NFSPC_IMPORT_CD=<disc image> (with a game folder: the data an installed game leaves
# on its CD, game.json "cd_data", taken from that disc; without it the installer asks for the disc when data is missing).
set -uo pipefail
RES="$(cd "$(dirname "$0")/../Resources" && pwd)"
KIT="$RES/kit"
VERSION="$(cat "$KIT/VERSION")"
NAME="Need for Speed Classics PC"
ROOT_DIR="$HOME/Library/Application Support"
INST="$ROOT_DIR/$NAME Installer"         # the installer's own log and build folder
WORK="$INST/build"
mkdir -p "$INST/logs" "$WORK"
LOG="$INST/logs/install.log"
PROG="$WORK/progress.txt"
exec >"$LOG" 2>&1
echo "installer $VERSION, macOS $(sw_vers -productVersion), $(date)"
: > "$PROG"

ui() { [ -z "${NFSPC_NO_UI:-}" ]; }
alert() { ui && /usr/bin/osascript -e "display alert \"$NAME\" message \"$1\" as critical" >/dev/null 2>&1; echo "alert: $1"; }
fail() { echo "100 ERROR: $1" >> "$PROG"; alert "$1

The log: ~/Library/Application Support/$NAME Installer/logs/install.log"; exit 1; }
say() { echo "$1 $2" >> "$PROG"; echo "== $2"; }
progress_window() { ui && { /usr/bin/osascript -l JavaScript "$KIT/progress.js" "$PROG" >/dev/null 2>&1 & }; }
json() { /usr/bin/python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))[sys.argv[2]])' "$1" "$2"; }

# where the app goes
if [ -n "${NFSPC_INSTALL_DIR:-}" ]; then DEST="${NFSPC_INSTALL_DIR}"
elif [ -w /Applications ]; then DEST=/Applications
else DEST="$HOME/Applications"; fi
mkdir -p "$DEST"

# the games already imported (their executable in the game folder is one the manifest lists)
imported() {   # <game id> -> 0 when its game folder holds a supported executable (game.json, or one of its "variants")
  local m="$KIT/games/$1/game.json"
  /usr/bin/python3 -I "$KIT/mac/game_variant.py" "$m" "$ROOT_DIR/$(json "$m" title)/game" > /dev/null 2>&1
}
GAME_ID="${NFSPC_REBUILD:-}"
if [ -z "$GAME_ID" ] && [ -z "${NFSPC_IMPORT_ISO:-}" ] && ui; then
  titles=()
  for d in "$KIT"/games/*/; do id="$(basename "$d")"; imported "$id" && titles+=("$(json "$d/game.json" title)"); done
  if [ ${#titles[@]} -gt 0 ]; then
    list=""; for t in "${titles[@]}"; do list="$list\"$t\", "; done
    pick=$(/usr/bin/osascript -e "choose from list {${list}\"Another copy...\"} with title \"$NAME\" with prompt \"Play or rebuild an installed game, or add a game from your copy of it:\" default items {\"${titles[0]}\"}" 2>/dev/null)
    [ -z "$pick" ] || [ "$pick" = "false" ] && exit 0
    if [ "$pick" != "Another copy..." ]; then
      for d in "$KIT"/games/*/; do [ "$(json "$d/game.json" title)" = "$pick" ] && GAME_ID="$(basename "$d")"; done
      if [ -d "$DEST/$pick.app" ]; then
        choice=$(/usr/bin/osascript -e "button returned of (display dialog \"$pick is installed in $DEST.\" buttons {\"Rebuild\", \"Quit\", \"Play\"} default button \"Play\" with title \"$NAME\")" 2>/dev/null)
        case "$choice" in
          Play) open "$DEST/$pick.app"; exit 0 ;;
          Rebuild) ;;
          *) exit 0 ;;
        esac
      fi
    fi
  fi
fi

# 1. Command Line Tools
bash "$KIT/clt.sh" "$PROG" || fail "Apple's Command Line Tools are needed to build the game. In Terminal: xcode-select --install"

# 2. the player's copy: a disc image or an installed game folder
if [ -n "$GAME_ID" ]; then
  [ -f "$KIT/games/$GAME_ID/game.json" ] || fail "No game $GAME_ID in this installer."
  imported "$GAME_ID" || fail "The game files of $(json "$KIT/games/$GAME_ID/game.json" title) are not in their folder any more. Run the installer again and choose Another copy."
  progress_window
else
  SRC="${NFSPC_IMPORT_ISO:-}"
  if [ -z "$SRC" ]; then
    ui || fail "no disc image or game folder (NFSPC_IMPORT_ISO)"
    kind=$(/usr/bin/osascript -e "button returned of (display dialog \"Which copy of the game do you have?\" buttons {\"Cancel\", \"Game folder\", \"Disc image\"} default button \"Disc image\" with title \"$NAME\")" 2>/dev/null) || exit 0
    case "$kind" in
      "Disc image") SRC=$(/usr/bin/osascript -e "POSIX path of (choose file with prompt \"Choose the disc image (.iso, or the .cue of a single data track) of a PC Need for Speed game:\" of type {\"iso\", \"public.iso-image\", \"cue\", \"bin\", \"public.data\"})" 2>/dev/null) || exit 0 ;;
      "Game folder") SRC=$(/usr/bin/osascript -e "POSIX path of (choose folder with prompt \"Choose the folder of your installed or copied game (the one with the Windows .EXE of the game in it, for example NFS_WIN.EXE or NFS2SEA.EXE):\")" 2>/dev/null) || exit 0 ;;
      *) exit 0 ;;
    esac
  fi
  [ -e "$SRC" ] || fail "No such disc image or folder: $SRC"
  progress_window
  CD="${NFSPC_IMPORT_CD:-}"
  [ -z "$CD" ] || [ -e "$CD" ] || fail "No such disc image: $CD"
  while :; do
    say 2 "Copying the game's files"
    # the copy goes to game.new; the installed game folder is replaced only after the game was built from it
    new="$(/usr/bin/python3 -I "$KIT/mac/import_disc.py" "$SRC" "$ROOT_DIR" --progress "$PROG" --stage ${CD:+--cd "$CD"})"
    case $? in
      0) out="$new" ;;
      3) fail "That is not a disc image this installer reads, and not a game folder. Choose the .iso (or the .cue of a data track), or the folder with the game's files." ;;
      4) fail "That is not one of the games this installer builds. Supported: $(for d in "$KIT"/games/*/; do printf '%s; ' "$(json "$d/game.json" title)"; done)" ;;
      5) fail "This copy of the game is not supported: this installer needs one of the builds it was made for ($(/usr/bin/python3 -I "$KIT/mac/game_variant.py" --supported "$KIT"/games/*/game.json)). See the log for what was found." ;;
      7) fail "This copy's game program has copy protection, which this port cannot recompile. Use an unpacked copy, or one updated with a patch whose game program has no copy protection." ;;
      6) [ -n "${out:-}" ] && ui || fail "That disc image is not a disc of this game: $CD"
         alert "That disc image is not a disc of $(echo "$out" | sed -n 's/^title=//p'). The game is installed from your folder without $(echo "$out" | sed -n 's/^missing=//p')." ;;
      *) fail "Copying the game's files failed." ;;
    esac
    MISSING="$(echo "$out" | sed -n 's/^missing=//p')"
    # an installed game leaves some data on its CD: the player can add the disc image for it
    if [ -n "$MISSING" ] && [ -z "$CD" ] && ui; then
      t="$(echo "$out" | sed -n 's/^title=//p')"
      choice=$(/usr/bin/osascript -e "button returned of (display dialog \"These parts of $t are not in your game folder: $MISSING. An installed game reads them from its CD.

To add them, choose the game's disc image as well (.iso, or the .cue). Without them the game still plays; only those parts are left out.\" buttons {\"Continue without\", \"Choose disc image\"} default button \"Choose disc image\" with title \"$NAME\")" 2>/dev/null)
      if [ "$choice" = "Choose disc image" ]; then
        CD=$(/usr/bin/osascript -e "POSIX path of (choose file with prompt \"Choose the disc image (.iso, or the .cue) of $t:\" of type {\"iso\", \"public.iso-image\", \"cue\", \"bin\", \"public.data\"})" 2>/dev/null)
        [ -n "$CD" ] && continue
      fi
    fi
    break
  done
  GAME_ID="$(echo "$out" | sed -n 's/^game=//p')"
  STAGED="$(echo "$out" | sed -n 's/^staged=//p')"
  MISSING="$(echo "$out" | sed -n 's/^missing=//p')"
  [ -z "$MISSING" ] || echo "installed without $MISSING (not in the game folder; they are on the game's CD)"
fi
TITLE="$(json "$KIT/games/$GAME_ID/game.json" title)"
GAME="$ROOT_DIR/$TITLE/game"
echo "game: $GAME_ID ($TITLE)"

# 3. the game's program translated and compiled (from the new copy when there is one)
if ! bash "$KIT/mac/build_game.sh" "$KIT" "$GAME_ID" "${STAGED:-$GAME}" "$WORK/game" "$WORK/$GAME_ID" "$PROG"; then
  [ -n "${STAGED:-}" ] && rm -rf "$STAGED"   # the installed game and its app stay as they were
  fail "Building $TITLE failed."
fi
if [ -n "${STAGED:-}" ]; then                # the new copy replaces the installed one (another build of the game included)
  rm -rf "$GAME.old"
  { [ ! -e "$GAME" ] || mv "$GAME" "$GAME.old"; } && mv "$STAGED" "$GAME" || fail "Replacing $GAME failed."
  rm -rf "$GAME.old"
fi

# 4. the app
say 96 "Putting $TITLE in $DEST"
# The icon is the game's own, read from the player's copy (none ships in the DMG); no icon if it fails.
ICON=-
if /usr/bin/python3 -I "$KIT/tools/ico_icon.py" "$GAME/$(json "$KIT/games/$GAME_ID/game.json" icon)" "$WORK/app.iconset" 2>/dev/null \
    && iconutil -c icns "$WORK/app.iconset" -o "$WORK/app.icns" 2>/dev/null; then
  ICON="$WORK/app.icns"
fi
bash "$KIT/mac/assemble_app.sh" "$WORK/$GAME_ID" "$KIT" "$GAME_ID" "$TITLE" "$DEST/$TITLE.app" "$VERSION" "$ICON" \
  || fail "Putting the app in $DEST failed."
rm -rf "$WORK/game" "$WORK/$GAME_ID" "$WORK/app.iconset" "$WORK/app.icns"   # the build's copy of the game's code goes; the game's files stay
say 100 "Done: $TITLE is in $DEST${MISSING:+ (without $MISSING: run the installer again with your game folder and its disc image to add them)}"
echo "installed: $DEST/$TITLE.app"
ui && { sleep 1; open "$DEST/$TITLE.app"; }
exit 0
