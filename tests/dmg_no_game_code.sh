#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The players' DMG holds no game code and no game data. Fails on:
#   - the disc's files by name (executables, DLLs, the game's archives, movies, sound banks, disc images) or the lifted code
#     by name (rec_NN.c, rec_table.c, rec_funcs.h) or the game's program, or an icon (*.icns, *.ico: the game's icon is made
#     from the player's copy at install time; the DMG has none)
#   - any file larger than MAX_MB (a disc asset: the kit's libraries are far smaller)
#   - a file with more than MAX_SUBS distinct lifted function names (f_00XXXXXX): the runtime and the game's files refer to
#     the game's functions by address, so their files name a handful at most; a lifted source names thousands, so this catches
#     lifted code under another name
#   - any file with the SHA-256 of a file of an imported game folder on this Mac (each folder given, when it is there)
#   - two or more of 64 64-byte windows of the game's executable (the "exe" of games/*/game.json and its "variants", when an imported
#     folder has it) in one file
#   - this Mac's home folder path (the builder's)
# Extracted from github.com/sanyokkua/nfs-classics-ps1-recompile' tests/dmg_no_game_code.sh (GPL-3.0-or-later; themselves from the
# PS2 and Xbox ports' and NFSU2Deadware's, MIT).
#   tests/dmg_no_game_code.sh <dmg> [imported game folder ...]
# A game folder holds the game's files (what mac/import_disc.py writes); by default every game's folder in
# ~/Library/Application Support (games/*/game.json titles, or the
# title without its platform for a build before 2026-12-09). A check that is skipped says so.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DMG="$1"; shift; MNT="$(mktemp -d "${TMPDIR:-/tmp}/nfspcdmg.XXXXXX")"
DIRS=("$@")
if [ ${#DIRS[@]} -eq 0 ]; then
  for m in "$ROOT"/games/*/game.json; do
    t="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["title"])' "$m")"
    DIRS+=("$HOME/Library/Application Support/$t/game")
    # a build before 2026-12-09 imported into the title without " (PC)"
    [ -d "$HOME/Library/Application Support/$t/game" ] || DIRS+=("$HOME/Library/Application Support/${t% (PC)}/game")
  done
fi
# the "exe" of each game and of its "variants"
EXES="$(python3 -I -c 'import json,sys
ms = [json.load(open(p)) for p in sys.argv[1:]]
print(" ".join(n for m in ms for b in [m] + m.get("variants", []) for n in [b.get("exe")] if n))' "$ROOT"/games/*/game.json)"
MAX_MB="${MAX_MB:-64}"
MAX_SUBS="${MAX_SUBS:-50}"
hdiutil attach -quiet -nobrowse -readonly -mountpoint "$MNT" "$DMG"
trap 'hdiutil detach -quiet "$MNT"; rmdir "$MNT"' EXIT
fail=0
bad() { echo "FAIL: $1"; fail=1; }
# by name: disc images, the disc's programs, the game's archives, movies, sound banks, the lifted code, the game's program
while IFS= read -r f; do bad "a game file by name: ${f#$MNT/}"; done < <(find "$MNT" \( -iname '*.iso' -o -iname '*.bin' \
  -o -iname '*.cue' -o -iname '*.img' -o -iname '*.exe' -o -iname '*.dll' -o -iname '*.vxd' -o -iname '*.drv' -o -iname '*.ico' \
  -o -iname '*.icns' -o -iname '*.qfs' -o -iname '*.eas' -o -iname '*.fsh' -o -iname '*.fam' -o -iname '*.bnk' -o -iname '*.tgv' \
  -o -iname '*.tri' -o -iname '*.fmm' -o -iname '*.cfm' -o -iname '*.pdn' -o -iname '*.inv' -o -iname '*.rpl' -o -iname '*.fsb' \
  -o -name 'rec_[0-9]*.c' -o -name 'rec_[0-9]*.o' -o -name rec_table.c -o -name rec_funcs.h \
  -o -path '*.app/Contents/MacOS/nfs*' -not -name installer \) -not -path '*/Applications/*')
python3 -I - "$MNT" "$MAX_MB" "$MAX_SUBS" "$EXES" "${DIRS[@]}" <<'PY' || fail=1
import hashlib, os, pwd, re, sys
mnt, max_mb, max_subs, exes, discs = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4].upper().split(), sys.argv[5:]
def files(top):
    for d, dirs, names in os.walk(top):
        if d.startswith(os.path.join(mnt, 'Applications')): continue
        for n in names:
            p = os.path.join(d, n)
            if os.path.isfile(p) and not os.path.islink(p): yield p
bad = 0
sub = re.compile(rb'f_00[0-9a-f]{6}')
most = (0, '')
for p in files(mnt):
    if os.path.getsize(p) > max_mb * 1024 * 1024:
        print('FAIL: larger than %d MB: %s' % (max_mb, p[len(mnt):])); bad = 1
    n = len(set(sub.findall(open(p, 'rb').read())))
    most = max(most, (n, p[len(mnt):]))
    if n > max_subs:
        print('FAIL: %d lifted function names in %s' % (n, p[len(mnt):])); bad = 1
print('most lifted function names in one file: %d (%s)' % most)
# the game's files, by SHA-256, and windows of its executable
known = {}
codes = []
for disc in discs:
    if not os.path.isdir(disc):
        print('note: no %s: its file-hash and code-window checks were skipped' % disc)
        continue
    for p in files(disc):
        data = open(p, 'rb').read()
        if len(data) >= 64:                       # tiny files (empty ones) say nothing
            known[hashlib.sha256(data).hexdigest()] = "the game's " + os.path.relpath(p, disc)
        if os.path.basename(p).upper() in exes:
            codes.append(data[0x400:])            # after the headers: code and data as loaded
# windows of each executable's bytes (two from the same executable in one DMG file fail it)
windows = []
for d in codes:
    ws = []
    step = max(64, len(d) // 64)
    for start in range(0, len(d) - 64, step):
        for i in range(start, min(start + step, len(d) - 64), 16):
            if len(set(d[i:i + 64])) >= 24:       # a window of padding matches any binary and says nothing
                ws.append(d[i:i + 64]); break
    windows.append(ws[:64])
homes = {os.path.expanduser('~').encode(), pwd.getpwuid(os.getuid()).pw_dir.encode()} - {b'/'}
count = 0
for p in files(mnt):
    data = open(p, 'rb').read()
    count += 1
    what = known.get(hashlib.sha256(data).hexdigest())
    if what and len(data) >= 64:
        print('FAIL: %s: %s' % (what, p[len(mnt):])); bad = 1
    hits = max([sum(1 for w in ws if w in data) for ws in windows] or [0])
    if hits >= 2:
        print("FAIL: %d windows of the game's executable in %s" % (hits, p[len(mnt):])); bad = 1
    if any(h in data for h in homes):
        print("FAIL: this Mac's home path in", p[len(mnt):]); bad = 1
print('checked: %d files; %d known hashes; %d code windows from %d executables' %
      (count, len(known), sum(len(ws) for ws in windows), len(windows)))
sys.exit(bad)
PY
[ $fail -eq 0 ] && echo "dmg_no_game_code: PASS ($DMG)" || { echo "dmg_no_game_code: FAILED"; exit 1; }
