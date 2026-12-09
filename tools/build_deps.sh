#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The app's libraries for the minimum macOS (15.0), into <deps dir>/lib (default build/deps):
#   SDL3     built from its source release with MACOSX_DEPLOYMENT_TARGET=15.0 (Homebrew's targets the build Mac's macOS)
#   MoltenVK Homebrew's (its own build targets macOS 12: checked with otool below)
#   Capstone the pinned arm64 wheel (the lifter's decoder: Python module + libcapstone.dylib, minos 11.0), unpacked to
#            <deps dir>/python/capstone; pip fetches it into <deps dir>/src when missing, its SHA-256 is checked
#   tools/build_deps.sh [deps dir]
# The SDL3 source archive must be in <deps dir>/src (fetched once by hand; its SHA-256 is checked here):
#   https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz
# NFSPC_DEPS_FROM_HOMEBREW=1 copies Homebrew's SDL3 instead (a dev DMG for this Mac only; make_dmg.sh refuses it for a release).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$(mkdir -p "${1:-$ROOT/build/deps}" && cd "${1:-$ROOT/build/deps}" && pwd)"
SDL_VER=3.4.20
CAPSTONE_VER=5.0.9
CAPSTONE_WHEEL_SHA256=fc269c5082e17d7f9f265cd6980e2fdc6ab572df913951d76db0357e06b8001d
SDL_SHA256="${NFSPC_SDL3_SHA256:-f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f}"   # of SDL3-3.4.20.tar.gz
MIN=15.0
mkdir -p "$DEPS/lib" "$DEPS/src" "$DEPS/share/licenses"
minos() { otool -l "$1" | awk '/LC_BUILD_VERSION/{f=1} f&&/minos/{print $2; exit}'; }
older_or_equal() { [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -1)" = "$1" ]; }

if [ "${NFSPC_DEPS_FROM_HOMEBREW:-0}" = 1 ]; then
  cp -f "$(realpath /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib)" "$DEPS/lib/libSDL3.0.dylib"
  echo "note: Homebrew's SDL3 (minos $(minos "$DEPS/lib/libSDL3.0.dylib")): runs on this Mac's macOS only"
else
  TGZ="$DEPS/src/SDL3-$SDL_VER.tar.gz"
  [ -f "$TGZ" ] || { echo "missing $TGZ (see the header)"; exit 1; }
  sha="$(shasum -a 256 "$TGZ" | cut -d' ' -f1)"
  [ -n "$SDL_SHA256" ] && [ "$sha" != "$SDL_SHA256" ] && { echo "SDL3 archive SHA-256 $sha, expected $SDL_SHA256"; exit 1; }
  echo "SDL3 $SDL_VER source SHA-256 $sha"
  rm -rf "$DEPS/src/SDL3-$SDL_VER" && tar -xzf "$TGZ" -C "$DEPS/src"
  MACOSX_DEPLOYMENT_TARGET=$MIN cmake -S "$DEPS/src/SDL3-$SDL_VER" -B "$DEPS/src/sdl-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN \
    -DCMAKE_C_COMPILER="$(xcrun -f clang)" -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    -DCMAKE_INSTALL_PREFIX="$DEPS" >/dev/null
  cmake --build "$DEPS/src/sdl-build" >/dev/null && cmake --install "$DEPS/src/sdl-build" >/dev/null
  cp "$DEPS/src/SDL3-$SDL_VER/LICENSE.txt" "$DEPS/share/licenses/SDL3-LICENSE.txt"
  printf 'SDL3 %s, source %s, SHA-256 %s, built for macOS %s\n' "$SDL_VER" "SDL3-$SDL_VER.tar.gz" "$sha" "$MIN" \
    > "$DEPS/share/licenses/README-deps.txt"
fi
cp -f "$(realpath /opt/homebrew/lib/libMoltenVK.dylib)" "$DEPS/lib/libMoltenVK.dylib"
mvk="$(brew list --versions molten-vk 2>/dev/null | awk '{print $2}')"
cp -f "$(brew --prefix molten-vk)/LICENSE" "$DEPS/share/licenses/MoltenVK-LICENSE.txt" 2>/dev/null || true
printf 'MoltenVK %s (Homebrew bottle), minos %s\n' "$mvk" "$(minos "$DEPS/lib/libMoltenVK.dylib")" >> "$DEPS/share/licenses/README-deps.txt"
for f in "$DEPS/lib/libSDL3.0.dylib" "$DEPS/lib/libMoltenVK.dylib"; do
  m="$(minos "$f")"; echo "$(basename "$f"): minos $m"
  older_or_equal "$m" "$MIN" || echo "WARNING: $(basename "$f") needs macOS $m (> $MIN)"
done

# Capstone: the wheel as published (py3-none, arm64), nothing compiled; its module runs on Apple's /usr/bin/python3 (3.9)
WHL="$DEPS/src/capstone-$CAPSTONE_VER-py3-none-macosx_11_0_arm64.whl"
if [ ! -f "$WHL" ]; then
  python3 -m pip download "capstone==$CAPSTONE_VER" --only-binary=:all: --platform macosx_11_0_arm64 --no-deps -d "$DEPS/src" >/dev/null
fi
echo "$CAPSTONE_WHEEL_SHA256  $WHL" | shasum -a 256 -c - >/dev/null || { echo "$WHL is not the pinned Capstone wheel"; exit 1; }
rm -rf "$DEPS/python" "$DEPS/src/capstone-wheel" && mkdir -p "$DEPS/python" "$DEPS/src/capstone-wheel"
unzip -q "$WHL" -d "$DEPS/src/capstone-wheel"
cp -R "$DEPS/src/capstone-wheel/capstone" "$DEPS/python/capstone"
rm -rf "$DEPS/python/capstone/include" "$DEPS/python/capstone/__pycache__"
cp "$DEPS/src/capstone-wheel/capstone-$CAPSTONE_VER.dist-info/LICENSE.TXT" "$DEPS/share/licenses/Capstone-LICENSE.txt"
printf 'Capstone %s, wheel %s, SHA-256 %s, minos %s\n' "$CAPSTONE_VER" "$(basename "$WHL")" "$CAPSTONE_WHEEL_SHA256" \
  "$(minos "$DEPS/python/capstone/lib/libcapstone.dylib")" >> "$DEPS/share/licenses/README-deps.txt"
echo "capstone: minos $(minos "$DEPS/python/capstone/lib/libcapstone.dylib")"
