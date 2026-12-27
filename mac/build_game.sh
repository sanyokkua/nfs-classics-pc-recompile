#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
# Builds a game's program on the player's Mac from their own copy's executable (Apple's Command Line Tools only):
#   build_game.sh translate <kit> <game id> <game folder> <work>     the executable and its modules to C (<work>/gen)
#   build_game.sh compile   <kit> <game id> <work> <program>         the C with the loader and the game's own files, linked with the kit's library
# Output: `PROGRESS <0-100> <text>` lines, on failure one `ERROR <message>` line and exit 1. NFSPC_BUILD_JOBS=<n> sets the jobs.
set -euo pipefail
die() { echo "ERROR $1"; exit 1; }
[ $# -eq 5 ] || { sed -n '4,7p' "$0" >&2; exit 2; }
MODE="$1" KIT="$2" G="$2/games/$3"

lift() { /usr/bin/python3 -E -s -B "$KIT/recomp/x86lift.py" "$@" >&2; }    # -E -s -B: nothing of the player's Python, nothing written into the kit

translate() {      # <game folder> <work>
  local game="$1" work="$2" build file base table sha src hooks args=()
  rm -rf "$work/gen" && mkdir -p "$work/gen"
  # the build the player's copy holds (game.json, or one of its "variants"): its executable, hooks, modules, definitions
  build="$(/usr/bin/python3 -IB "$KIT/mac/game_variant.py" "$G/game.json" "$game")" || die "The game's program is not a build this port supports."
  field() { /usr/bin/python3 -IB -c 'import json,sys; print(json.loads(sys.argv[1]).get(sys.argv[2]) or sys.argv[3])' "$build" "$1" "$2"; }
  field define "" > "$work/gen/defines"
  hooks="$G/$(field hooks hooks.txt)"
  [ ! -f "$hooks" ] || args=(--hooks "$hooks")
  echo "PROGRESS 5 Translating the game's program to C"
  lift "$game/$(field exe "")" "$work/gen/rec.c" ${args[@]+"${args[@]}"} || die "The game's program could not be translated."
  # the game's own DLLs, each checked by its SHA-1, at their load address into gen/mod_<table>/ (win32_load_module)
  /usr/bin/python3 -IB -c 'import json,sys
for m in json.loads(sys.argv[1]).get("modules", []): print(m["base"], m["table"], m["sha1"], m["file"])' "$build" > "$work/modules"
  while read -r base table sha file; do
    echo "PROGRESS 80 Translating $file"
    src="$(/usr/bin/python3 -IB -c 'import sys; sys.path.insert(0, sys.argv[1]); import game_variant as v; print(v.find_file(sys.argv[2], sys.argv[3]) or "")' "$KIT/mac" "$game" "$file")"
    [ -n "$src" ] || die "The game's $file is missing."
    [ "$(shasum -a 1 "$src" | cut -d' ' -f1)" = "$sha" ] || die "$file is not the build this port supports."
    mkdir -p "$work/gen/mod_$table"
    lift "$src" "$work/gen/mod_$table/$table.c" --base "$base" --table "$table" || die "$file could not be translated."
  done < "$work/modules"
  echo "PROGRESS 100 Translated"
}

object() { echo "$OBJ/$(basename "$(dirname "$1")")_$(basename "${1%.c}")"; }
compile_one() {
  local to flags
  to="$(object "$1")"
  # the lifted code is large functions full of labels: -O1 keeps the build short and costs little; the hand-written files get -O2
  case "$1" in "$GEN"/*) flags=(-O1) ;; *) flags=(-O2 ${DEFINE:+"-D$DEFINE"}) ;; esac
  nice -n 10 "$CC" "${FLAGS[@]}" "${flags[@]}" -c "$1" -o "$to.part" 2>>"$OBJ/compile.log" && mv "$to.part" "$to.o"
}

compile() {        # <work> <program>
  local work="$1" out="$2" jobs sources n made pid s d
  CC="$(xcrun -f clang)" || die "No clang was found (Command Line Tools)."
  SDK="$(xcrun --sdk macosx --show-sdk-path)" || die "No macOS SDK was found (Command Line Tools)."
  GEN="$work/gen" OBJ="$work/obj"
  DEFINE="$(cat "$GEN/defines")"
  rm -rf "$OBJ" && mkdir -p "$OBJ"
  FLAGS=(-isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0 -std=gnu11 -w -DNDEBUG '-DPC_PREFIX="NFSPC"' "-I$KIT/engine/pc/x86" "-I$KIT/engine/pc" "-I$KIT/overlay" "-I$GEN")
  sources=("$GEN"/rec_*.c "$KIT/engine/pc/win32/main.c" "$G"/*.c)
  for d in "$GEN"/mod_*/; do
    [ -d "$d" ] || continue
    FLAGS+=("-I${d%/}")
    for s in "$d"*.c; do sources+=("$s"); done
  done
  jobs="${NFSPC_BUILD_JOBS:-$(/usr/sbin/sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || /usr/sbin/sysctl -n hw.ncpu)}"
  n=${#sources[@]}
  # a few loops of this shell instead of xargs: the flags stay an array, whatever the folders are called
  ( workers=()                                   # their ids: "jobs -p" forgets one that has ended, and with it that it failed
    trap 'kill ${workers[@]+"${workers[@]}"} 2>/dev/null; exit 143' TERM INT
    for ((j = 0; j < jobs; j++)); do
      ( for ((i = j; i < n; i += jobs)); do compile_one "${sources[i]}" || exit 1; done ) &
      workers+=($!)
    done
    failed=0
    for p in "${workers[@]}"; do wait "$p" || failed=1; done
    exit $failed ) &
  pid=$!
  trap 'kill $pid 2>/dev/null; exit 143' TERM INT
  while kill -0 $pid 2>/dev/null; do
    made=$(find "$OBJ" -maxdepth 1 -name '*.o' | wc -l | tr -d ' ')
    echo "PROGRESS $((95 * made / n)) Compiling: $made of $n"
    sleep 1
  done
  wait $pid || { tail -20 "$OBJ/compile.log" >&2; die "Compiling the game failed (the log has the compiler's message)."; }
  trap - TERM INT
  echo "PROGRESS 96 Linking"
  "$(xcrun -f clang++)" -isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0 -o "$out" "$OBJ"/*.o "$KIT/lib/libpc_runtime.a" \
    "$KIT/Frameworks/libSDL3.0.dylib" -Wl,-rpath,@executable_path/../Frameworks -framework Cocoa -framework Metal -framework QuartzCore -lobjc >&2 ||
    die "Linking the game failed."
  echo "PROGRESS 100 Built"
}

case "$MODE" in translate) translate "$4" "$5" ;; compile) compile "$4" "$5" ;; *) sed -n '4,7p' "$0" >&2; exit 2 ;; esac
