#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
# The players' DMG: the porting kit's installer with its kit (tools/kit.py: the lifter, the runtime as a static library, the
# app's libraries for macOS 15+). No game code and no game data: the installer builds the game on the player's Mac from their own copy.
# tests/dmg_no_game_code.py checks the result.
#   tools/build_deps.sh --sdl3-only && tools/make_dmg.sh [game folder ...]   -> build/dmg/nfs-classics-pc-recompile-<version>.dmg (+ .sha256)
# [game folder ...]: imported games, for the no-game-code check (default: those installed on this Mac).
# NFSPC_DEV_DMG=1: allow uncommitted sources and libraries that need a newer macOS (a DMG for this Mac's own tests).
# NFSPC_BUILD_DIR=<folder>: where the deps (<folder>/deps), the build and the DMG (<folder>/dmg) are (default build/).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
export PATH="/opt/homebrew/bin:$PATH"
json() { /usr/bin/python3 -IB -c 'import json,sys; print(json.load(open("installer/installer.json"))[sys.argv[1]])' "$1"; }
VERSION="$(cat VERSION)" NAME="$(json title)" SLUG=nfs-classics-pc-recompile
[ "$(json version)" = "$VERSION" ] || { echo "installer/installer.json and VERSION differ: make them the same"; exit 1; }
/usr/bin/python3 -IB tools/kit_check.py || exit 1           # the shared code is the porting kit's (kit.lock)
BUILD="${NFSPC_BUILD_DIR:-$ROOT/build}"; mkdir -p "$BUILD"; BUILD="$(cd "$BUILD" && pwd)"
OUT="$BUILD/dmg" STAGE="$BUILD/dmg/stage" KIT="$BUILD/dmg/kit" DEPS="$BUILD/deps" DEV="${NFSPC_DEV_DMG:-0}"
DMG="$OUT/$SLUG-$VERSION.dmg"
if [ "$DEV" != 1 ]; then
  [ -z "$(git status --porcelain -- engine games mac installer tools overlay README.md docs/player-guide.md LICENSE NOTICE THIRD_PARTY_NOTICES.md LICENSES CMakeLists.txt VERSION CHANGELOG.md)" ] ||
    { echo "uncommitted changes in the kit's sources: commit them first"; exit 1; }
fi
SDL="$DEPS/lib/libSDL3.0.dylib"
[ -f "$SDL" ] || { echo "missing $SDL: run tools/build_deps.sh --sdl3-only $DEPS first"; exit 1; }
m="$(otool -l "$SDL" | awk '/LC_BUILD_VERSION/{f=1} f&&/minos/{print $2; exit}')"
if ! awk -v m="$m" 'BEGIN { exit !(m + 0 <= 15) }'; then
  [ "$DEV" = 1 ] || { echo "SDL3 needs macOS $m (> 15.0): build it with tools/build_deps.sh"; exit 1; }
  echo "note: SDL3 needs macOS $m: this DMG is for this Mac only"
fi

# the runtime, game-free, with the player's compiler (Apple's clang), for macOS 15, no paths of this Mac
MAP="-ffile-prefix-map=$ROOT=. -ffile-prefix-map=$BUILD/kit=build -ffile-prefix-map=$DEPS=deps"
cmake -S . -B "$BUILD/kit" -G Ninja -DCMAKE_BUILD_TYPE=Release -DNFSPC_GEN= -DNFSPC_DEPS="$DEPS" \
  -DCMAKE_C_COMPILER="$(xcrun -f clang)" -DCMAKE_CXX_COMPILER="$(xcrun -f clang++)" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  "-DCMAKE_C_FLAGS=$MAP" "-DCMAKE_CXX_FLAGS=$MAP" "-DCMAKE_OBJCXX_FLAGS=$MAP" >/dev/null
cmake --build "$BUILD/kit" --target pc_runtime

rm -rf "$OUT" && mkdir -p "$STAGE"
python3 -IB tools/kit.py "$BUILD/kit" "$DEPS" "$KIT"
mkdir -p "$KIT/licenses"
cp -R LICENSES/. "$KIT/licenses/"
[ ! -d "$DEPS/share/licenses" ] || cp -R "$DEPS/share/licenses/." "$KIT/licenses/"
cp LICENSE NOTICE THIRD_PARTY_NOTICES.md "$KIT/"
echo "$NAME for Mac $VERSION ($(git rev-parse --short HEAD)): the source of everything in this kit is $(json source)/tree/v$VERSION plus the projects listed in NOTICE." > "$KIT/SOURCE.txt"
installer/build_installer.sh "$STAGE" --config "$ROOT/installer/installer.json" --changelog "$ROOT/CHANGELOG.md" --kit "$KIT"
installer/dmg/pack_dmg.sh "$STAGE" "$DMG"               # the papers, the DMG and its .sha256
python3 -IB tests/dmg_no_game_code.py "$DMG" "$@"
rm -rf "$STAGE" "$KIT"
echo "dmg: $DMG ($(du -h "$DMG" | cut -f1))"
