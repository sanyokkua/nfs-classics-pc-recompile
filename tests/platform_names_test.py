# SPDX-License-Identifier: GPL-3.0-or-later
"""Game names carry their platform: the PC and PS1 ports of the same game must not share an app name, a player folder
(~/Library/Application Support/<title>/) or a bundle id. Checks this repo's titles (games/*/game.json and the title the
program uses), and, when the PS1 repo is found (NFS_OTHER_REPO, or ../nfs-classics-ps1-recompile next to this repo), that no
PC title equals a PS1 title and no two bundle ids are equal. Run: python3 tests/platform_names_test.py"""
import glob
import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def names(repo):
    """{"platform", "titles": {id: [titles]}, "bundle": {id: bundle id}} of a PC or PS1 repo"""
    pc = os.path.exists(os.path.join(repo, "games", "nfs1", "game.json"))
    plist = open(os.path.join(repo, "mac", "assemble_app.sh")).read()
    prefix = re.search(r"<key>CFBundleIdentifier</key><string>([^$<]+)\$ID</string>", plist).group(1)
    titles, bundle = {}, {}
    for d in sorted(glob.glob(os.path.join(repo, "games", "*", "game.json" if pc else "disc.json"))):
        gid = os.path.basename(os.path.dirname(d))
        m = json.load(open(d))
        titles[gid] = [m["title"]] + ([m["full_title"]] if m.get("full_title") else [])
        bundle[gid] = prefix + gid
    return {"platform": "PC" if pc else "PS1", "titles": titles, "bundle": bundle}


def program_title(gid):
    """the title the game's program passes to the host (the player folder's name): game_title[] in its own C files,
    else the runtime's default (NFS SE)"""
    for f in sorted(glob.glob(os.path.join(ROOT, "games", gid, "*.c"))) + [os.path.join(ROOT, "runtime", "win32", "main.c")]:
        m = re.search(r'const char game_title\[\] = "([^"]*)";', open(f).read())
        if m:
            return m.group(1)
    return None


def main():
    me = names(ROOT)
    fails = []
    suffix = " (%s)" % me["platform"]
    seen = {}
    for gid, ts in me["titles"].items():
        for t in ts:
            if not t.endswith(suffix):
                fails.append("%s: %r does not end in %r" % (gid, t, suffix))
        if ts[0] in seen:
            fails.append("%s and %s share the title %r" % (seen[ts[0]], gid, ts[0]))
        seen[ts[0]] = gid
        if program_title(gid) != ts[0]:
            fails.append("%s: the program's title %r is not game.json's %r" % (gid, program_title(gid), ts[0]))
    if len(set(me["bundle"].values())) != len(me["bundle"]):
        fails.append("two games share a bundle id: %s" % me["bundle"])

    other = os.environ.get("NFS_OTHER_REPO") or os.path.join(ROOT, "..", "nfs-classics-ps1-recompile")
    if os.path.exists(os.path.join(other, "mac", "assemble_app.sh")):
        them = names(other)
        mine = {t for ts in me["titles"].values() for t in ts}
        theirs = {t for ts in them["titles"].values() for t in ts}
        for t in sorted(mine & theirs):
            fails.append("%s and %s share the title %r" % (me["platform"], them["platform"], t))
        ids = list(me["bundle"].values()) + list(them["bundle"].values())
        if len(set(ids)) != len(ids):
            fails.append("a bundle id is used twice: %s" % sorted(ids))
        print("checked against the %s repo (%s)" % (them["platform"], os.path.normpath(other)))
    else:
        print("skipped: the other platform's repo is not there (set NFS_OTHER_REPO)")

    for f in fails:
        print("FAIL:", f)
    print("%d games, %s" % (len(me["titles"]), "FAILED" if fails else "ok"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
