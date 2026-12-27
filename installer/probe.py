#!/usr/bin/python3 -IB
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The installer's probe: `probe <disc image or game folder>` prints one JSON object that says which game it is (porting kit,
docs/release-and-installer.md section 2.3). It writes nothing. It ships as kit/bin/probe. Exit 0 whatever the answer."""
import json
import os
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "mac"))      # the same place in the kit (kit/bin/probe) and the repo (installer/probe.py)
import import_disc as disc  # noqa: E402

VERDICTS = {3: "unreadable", 4: "wrong_game", 5: "wrong_edition", 7: "wrong_edition"}


def answer(path):
    out = {"verdict": "ok", "game_id": "", "game": "", "platform": "PC", "region": "", "edition": "", "kind": "image",
           "size_bytes": 0, "hash": None, "message": "", "expected": [], "missing": []}
    known = disc.manifests()

    def refused(code, message):
        return dict(out, verdict=VERDICTS[code], message=message[:1].upper() + message[1:] + ("" if message.endswith(".") else "."))

    if os.path.isdir(path):
        out["kind"] = "folder"
        folder = disc.game_folder(path, known)
        files = {}
        for name in os.listdir(folder):
            full = os.path.join(folder, name)
            if os.path.isfile(full):
                files[name.upper()] = lambda full=full: disc.sha1_of(full)
        out["size_bytes"] = sum(os.path.getsize(os.path.join(d, n)) for d, _, names in os.walk(folder) for n in names
                                if not os.path.islink(os.path.join(d, n)))
    else:
        try:
            _, files, _ = disc.disc_files(path)
        except Exception:
            return refused(3, "This file could not be read as a disc image. Choose the .iso, or the .cue of the disc, or the game's folder")
        out["size_bytes"] = os.path.getsize(disc.track_file(path))
    game, err = disc.identify(files, known)
    if game:
        out.update(game_id=game["id"], game=game["title"])
    if err:
        return refused(*err)
    out.update(edition=game["variant"] or game["exe"], hash={"file": game["exe"], "algo": "sha1", "value": files[game["exe"].upper()]()})
    if out["kind"] == "folder":
        lacking = disc.missing_cd_data(game, folder)
        if lacking and not disc.image_inside(path, game, known)[0]:
            out["edition"] += ", without %s (put the game's disc image into the folder to add them)" % " and ".join(lacking)
    return out


def main(argv):
    try:
        out = answer(argv[1] if len(argv) == 2 else "")
    except OSError:
        out = {"verdict": "unreadable", "message": "This could not be read. Check that you may open it."}
    print(json.dumps(out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
