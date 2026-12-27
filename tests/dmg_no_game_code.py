#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Is a players' DMG free of game code and game data, and of this Mac's paths?   dmg_no_game_code.py <dmg> [imported game folder ...]

Each file of the DMG is looked at in five ways: its name (a type game.json "data_files" lists, a disc image, lifted code), its size, the number of lifted
functions it names (f_00XXXXXX: the port's own files name a few dozen, lifted code thousands), its bytes against the imported games (the same file, or two
or more pieces of a game's program), and this Mac's home folder. Without folders, the games installed on this Mac are used; what is not there is said."""
import fnmatch
import glob
import hashlib
import json
import os
import pwd
import re
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.realpath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "installer", "dmg"))
import own_icon  # noqa: E402
MAX_BYTES, MAX_NAMES, PIECE = 64 << 20, 50, 64
IMAGES = ["*.iso", "*.cue", "*.bin", "*.img", "*.mdf", "*.icns", "rec_[0-9]*.o", "rec_table.c", "rec_funcs.h"]


def files(top):
    for folder, dirs, names in os.walk(top):
        dirs[:] = [d for d in dirs if not os.path.islink(os.path.join(folder, d))]
        for name in names:
            path = os.path.join(folder, name)
            if os.path.isfile(path) and not os.path.islink(path):
                yield path


def data(path):
    with open(path, "rb") as f:
        return f.read()


def pieces(program):
    """64 pieces spread over a program, none of them padding (a run of few different bytes is in every file)."""
    out = []
    for i in range(64):
        at = 1024 + i * max(PIECE, (len(program) - 1024) // 64)
        piece = next((p for p in (program[k:k + PIECE] for k in range(at, at + 4096, 16)) if len(set(p)) >= 24), None)
        if piece:
            out.append(piece)
    return out


def check(top, folders, games, port=ROOT):
    problems, icon = [], own_icon.find(top, port)      # the installer's own icon is the only .icns that may be there
    names = IMAGES + sorted({p.lower() for g in games for p in g["data_files"]})
    programs = {b["exe"].lower() for g in games for b in [g] + g.get("variants", [])}
    modules = {os.path.basename(m["file"]).lower() for g in games for b in [g] + g.get("variants", []) for m in b.get("modules", [])}
    known, code = {}, []
    for folder in folders:
        for path in files(folder):
            content = data(path)
            if len(content) >= PIECE:
                known[hashlib.sha256(content).digest()] = os.path.basename(path)
            if os.path.basename(path).lower() in programs | modules:
                code.append((os.path.basename(path), pieces(content)))
    homes = {os.path.expanduser("~").encode(), pwd.getpwuid(os.getuid()).pw_dir.encode()}
    count = 0
    for path in files(top):
        count += 1
        shown, content = os.path.relpath(path, top), data(path)
        bad = lambda why: problems.append("%s: %s" % (shown, why))
        if shown != icon and any(fnmatch.fnmatch(os.path.basename(path).lower(), n) for n in names):
            bad("a game file, disc image or lifted code by its name")
        if len(content) > MAX_BYTES:
            bad("larger than %d MB" % (MAX_BYTES >> 20))
        lifted = len(set(re.findall(rb"f_00[0-9a-f]{6}", content)))
        if lifted > MAX_NAMES:
            bad("names %d lifted functions" % lifted)
        if len(content) >= PIECE and hashlib.sha256(content).digest() in known:
            bad("is the game's " + known[hashlib.sha256(content).digest()])
        for name, parts in code:
            if sum(p in content for p in parts) >= 2:
                bad("holds pieces of " + name)
        if any(h in content for h in homes):
            bad("holds this Mac's home folder")
    print("%d files looked at, against %d files and %d programs of %d imported games" % (count, len(known), len(code), len(folders)))
    return problems


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    games = [json.load(open(p)) for p in sorted(glob.glob(os.path.join(ROOT, "games", "*", "game.json")))]
    support = os.path.expanduser("~/Library/Application Support")
    folders = argv[2:] or [os.path.join(support, g["title"], "game") for g in games]
    for f in [f for f in folders if not os.path.isdir(f)]:
        print("note: %s is not there: nothing is compared with it" % f)
    folders = [f for f in folders if os.path.isdir(f)]
    with tempfile.TemporaryDirectory() as mount:
        subprocess.run(["hdiutil", "attach", "-quiet", "-nobrowse", "-readonly", "-mountpoint", mount, argv[1]], check=True)
        try:
            problems = check(mount, folders, games)
        finally:
            subprocess.run(["hdiutil", "detach", "-quiet", mount], check=True)
    for p in problems:
        print("FAIL: " + p)
    print("dmg_no_game_code: " + ("FAILED" if problems else "PASS"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
