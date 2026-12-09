# SPDX-License-Identifier: GPL-3.0-or-later
"""The build of a game a player's copy holds: game.json describes the build the port was made on ("exe", "exe_sha1",
"hooks", "modules", ...) and may list other builds of the same game under "variants", each giving the fields that differ
(its own "exe" and "exe_sha1", "hooks", "define", "modules"). A copy is the build whose executable is there with one of
its SHA-1s. "protected_exes" ({name: [SHA-1, ...]}) names copy-protected executables of the game, only so that the
importer can say why such a copy is refused (mac/import_disc.py).

    game_variant.py <game.json> <game folder>     -> the build's fields as JSON (exit 1: none of the builds is there)
    game_variant.py --supported <game.json> ...  -> each game's title and the executables of its builds, for messages
"""
import hashlib
import json
import os
import sys

BASE_ONLY = ("variants", "define", "variant")


def builds(manifest):
    """Every build of a game: the base one, then each variant (base fields with the variant's on top)."""
    yield dict(manifest, variant="")
    for v in manifest.get("variants", []):
        b = {k: x for k, x in manifest.items() if k not in BASE_ONLY}
        b.update(v)
        b["variant"] = v.get("name", v["exe"])
        yield b


def find_file(folder, rel):
    """A file of the game folder by its relative path (slashes or backslashes), each part matched without case; "a|b":
    the first of these that is there."""
    if "|" in rel:
        return next((p for p in (find_file(folder, r) for r in rel.split("|")) if p), None)
    p = folder
    for part in rel.replace("\\", "/").split("/"):
        try:
            names = os.listdir(p)
        except OSError:
            return None
        hit = next((n for n in names if n.lower() == part.lower()), None)
        if hit is None:
            return None
        p = os.path.join(p, hit)
    return p


def sha1_of(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def resolve(manifest, folder):
    for b in builds(manifest):
        exe = find_file(folder, b["exe"])
        if exe and sha1_of(exe) in b["exe_sha1"]:
            return b
    return None


def supported(manifest):
    """'Title: EXE or exe (variant name)': the executables a player's copy may have."""
    exes = [b["exe"] + (" (%s)" % b["variant"] if b["variant"] else "") for b in builds(manifest)]
    return "%s: %s" % (manifest["title"], " or ".join(exes))


def main(argv):
    if len(argv) >= 3 and argv[1] == "--supported":
        print("; ".join(supported(json.load(open(p))) for p in argv[2:]))
        return 0
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    b = resolve(json.load(open(argv[1])), argv[2])
    if b is None:
        return 1
    print(json.dumps(b))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
