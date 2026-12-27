# SPDX-License-Identifier: MIT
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
    """{"platform", "titles": {id: [titles]}, "bundle": {id: bundle id}} of the PC or the PS1 repo"""
    titles, bundle = {}, {}
    for d in sorted(glob.glob(os.path.join(repo, "games", "*", "game.json"))):
        gid = os.path.basename(os.path.dirname(d))
        m = json.load(open(d))
        titles[gid] = [m["title"]] + ([m["full_title"]] if m.get("full_title") else [])
        bundle[gid] = m.get("bundle_id")
    return {"platform": "PS1" if any(b and "-ps1." in b for b in bundle.values()) else "PC", "titles": titles, "bundle": bundle}


def program_title(gid):
    """the title the game's program passes to the host (the player folder's name): game_title[] in its own C files"""
    for f in sorted(glob.glob(os.path.join(ROOT, "games", gid, "*.c"))):
        m = re.search(r'const char game_title\[\] = "([^"]*)"[;,]', open(f).read())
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
    for gid, b in me["bundle"].items():          # the id of the released apps: macOS keeps a game's permissions under it
        if b != "io.github.sanyokkua.nfs-classics-pc." + gid:
            fails.append("%s: the bundle id is %r, not the released app's" % (gid, b))
    if len(set(me["bundle"].values())) != len(me["bundle"]):
        fails.append("two games share a bundle id: %s" % me["bundle"])

    other = os.environ.get("NFS_OTHER_REPO") or os.path.join(ROOT, "..", "nfs-classics-ps1-recompile")
    if glob.glob(os.path.join(other, "games", "*", "game.json")):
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
