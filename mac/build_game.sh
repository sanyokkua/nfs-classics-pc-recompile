#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds one game's program on the player's Mac from their own copy's executable:
#   build_game.sh <kit> <game id> <game dir> <work dir> <program out> [progress file]
# 1. recomp/x86lift.py (Apple's /usr/bin/python3 and the kit's Capstone) turns <game dir>/<exe> into C (<work dir>/gen),
#    and the DLLs game.json lists under "modules" into gen/mod_<table>/,
# 2. Apple's clang compiles it with the loader (runtime/win32/main.c) and the game's own files (games/<id>/*.c), one job
#    per performance core,
# 3. the result is linked with the kit's runtime library and SDL3 (from the app's Frameworks).
# Progress lines "N text" (N 31..94) go to the progress file. Nothing the build makes is kept but the program.
set -euo pipefail
KIT="$1"; GAME_ID="$2"; GAME="$3"; WORK="$4"; OUT="$5"; PROG="${6:-/dev/null}"
G="$KIT/games/$GAME_ID"
[ -f "$G/game.json" ] || { echo "no game $GAME_ID in the kit"; exit 1; }
say() { echo "$1 $2" >> "$PROG"; echo "== $2"; }
# the build the player's copy holds (game.json, or one of its "variants"): its executable, hooks, modules, definitions
BUILD="$(/usr/bin/python3 -I "$KIT/mac/game_variant.py" "$G/game.json" "$GAME")" || { echo "the game's executable is not a build this kit supports"; exit 1; }
field() { /usr/bin/python3 -I -c 'import json,sys; v=json.loads(sys.argv[1]).get(sys.argv[2], ""); print(v)' "$BUILD" "$1"; }
EXE="$(field exe)"
JOBS="${NFSPC_BUILD_JOBS:-$(sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || sysctl -n hw.ncpu)}"
SDK="$(xcrun --show-sdk-path)"
CC=(xcrun clang -isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0)

rm -rf "$WORK" && mkdir -p "$WORK/gen" "$WORK/obj"
say 31 "Translating the game's program to C"
# -E -s -B: nothing from the player's Python environment, no .pyc written into the kit (the script's own folder, with the
# kit's capstone/, is on the path)
# games/<id>/hooks.txt: functions the game's own files replace (orig_f_X kept) and constant patches
# (a variant names its own, game.json "hooks"); a variant's "define" goes to the game's own files
HOOKS_FILE="$(field hooks)"; HOOKS_FILE="${HOOKS_FILE:-hooks.txt}"
HOOKS=(); [ -f "$G/$HOOKS_FILE" ] && HOOKS=(--hooks "$G/$HOOKS_FILE")
DEFS=(); DEFINE="$(field define)"; [ -n "$DEFINE" ] && DEFS=(-D"$DEFINE")
/usr/bin/python3 -E -s -B "$KIT/recomp/x86lift.py" "$GAME/$EXE" "$WORK/gen/rec.c" "${HOOKS[@]}"
# game.json "modules": the game's own DLLs, lifted at their load address into gen/mod_<table>/ (the game's files load
# them with win32_load_module); each is checked by its SHA-1 first
# (a module's "file" may be a path inside the game folder, any case)
/usr/bin/python3 -I -c 'import json,sys
for m in json.loads(sys.argv[1]).get("modules", []): print(m["file"], m["base"], m["table"], m["sha1"])' "$BUILD" |
while read -r file base table sha; do
  src="$(/usr/bin/python3 -I -c 'import sys; sys.path.insert(0, sys.argv[1]); import game_variant as v; print(v.find_file(sys.argv[2], sys.argv[3]) or "")' "$KIT/mac" "$GAME" "$file")"
  [ -n "$src" ] || { echo "the game's $file is missing"; exit 1; }
  [ "$(shasum -a 1 "$src" | cut -d' ' -f1)" = "$sha" ] || { echo "$file is not the build this installer supports"; exit 1; }
  mkdir -p "$WORK/gen/mod_$table"
  /usr/bin/python3 -E -s -B "$KIT/recomp/x86lift.py" "$src" "$WORK/gen/mod_$table/$table.c" --base "$base" --table "$table"
done

say 40 "Compiling the game (this takes a minute)"
# Generated code: large functions, labels everywhere; -O1 keeps the compile short with little runtime cost. The loader and
# the game's own files are small and hand-written: -O2.
INC=(-I"$KIT/runtime/x86" -I"$KIT/overlay")
srcs=("$WORK"/gen/rec_*.c "$KIT/runtime/win32/main.c" "$G"/*.c)
for s in "$WORK"/gen/mod_*/*.c; do [ -e "$s" ] && srcs+=("$s"); done
total=${#srcs[@]}
GAME_DEFS="${DEFS[*]:-}"
export OBJ="$WORK/obj" GEN="$WORK/gen" GAME_DEFS   # (bash exports no arrays)
: > "$OBJ/done"
printf '%s\0' "${srcs[@]}" | xargs -0 -P "$JOBS" -I{} bash -c '
  s="$1"; shift; o="$OBJ/$(basename "$(dirname "$s")")_$(basename "${s%.c}").o"
  case "$s" in "$GEN"/*) opt=-O1 ;; *) opt=-O2 ;; esac
  case "$s" in "$GEN"/*) defs= ;; *) defs="$GAME_DEFS" ;; esac
  "$@" -std=gnu11 $opt -w -DNDEBUG $defs -I"$GEN" -c "$s" -o "$o" || exit 255
  echo x >> "$OBJ/done"' _ {} "${CC[@]}" "${INC[@]}" \
  &
pid=$!
while kill -0 $pid 2>/dev/null; do
  n=$(wc -l < "$OBJ/done" | tr -d " ")
  say $((40 + 50 * n / total)) "Compiling the game ($n of $total files)"
  sleep 2
done
wait $pid || { echo "compile failed"; exit 1; }

say 92 "Linking"
xcrun clang++ -isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0 -o "$OUT" "$OBJ"/*.o \
  "$KIT/lib/libpc_runtime.a" "$KIT/Frameworks/libSDL3.0.dylib" \
  -Wl,-rpath,@executable_path/../Frameworks -lobjc -framework Foundation
say 94 "Built"
